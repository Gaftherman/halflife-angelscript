import re
from typing import Dict, List

from .ast_scanner import ClassInfo, MethodInfo


def _line_of_offset(raw_bytes: bytes, offset: int) -> int:
    return raw_bytes[:offset].count(b"\n") + 1


def _param_decl(method: MethodInfo) -> str:
    return ", ".join(f"{p.raw_type} {p.name}" for p in method.params)


def _param_names(method: MethodInfo) -> str:
    return ", ".join(p.name for p in method.params)


def instrument_tu_source(
    raw_bytes: bytes,
    rel_source: str,
    tu_classes: List[ClassInfo],
    hook_id_map: Dict[str, int],
    types_config: Dict,
    tu_field_footer: str,
) -> str:
    norm_bytes = raw_bytes.replace(b"\r\n", b"\n")
    dispatch_overrides = types_config.get("dispatch_overrides", {})

    def map_off(off: int) -> int:
        return off - raw_bytes[:off].count(b"\r\n")

    edits: List[tuple] = []
    footer_blocks: List[str] = []

    for cinfo in tu_classes:
        cname = cinfo.name
        decl_lines: List[str] = []
        custom_hooks: List[MethodInfo] = []

        for hm in sorted(cinfo.hook_methods, key=lambda m: m.hook_id):
            if hm.source_file != rel_source:
                continue
            ov = dispatch_overrides.get(hm.qualified_name)
            if not ov:
                continue
            custom_hooks.append(hm)
            orig_name = ov["original_symbol_suffix"]
            ret_raw = hm.return_type.cpp_type if hm.return_type.cpp_kind != "Enum" else hm.canonical_return
            const_q = " const" if hm.is_const else ""
            decl_lines.append(f"\t{ret_raw} {orig_name}({_param_decl(hm)}){const_q};\n")

            ns = map_off(hm.name_start_offset)
            ne = map_off(hm.name_end_offset)
            edits.append((ns, ne, orig_name.encode("ascii")))

            hid = hook_id_map[hm.hook_id]
            bridge_fn = ov["bridge_function"]
            arg_list = _param_names(hm)
            p_decl = _param_decl(hm)
            ret_stmt = "" if ret_raw == "void" else "return "
            orig_sig_params = f"void *self, {p_decl}" if p_decl else "void *self"
            bridge_args = f"edictIdx, {arg_list}, " if arg_list else "edictIdx, "
            footer_blocks.append(
                f"""
extern "C" {ret_raw} {bridge_fn}(
    int edictIndex,
    {p_decl + "," if p_decl else ""}
    {ret_raw} (*origFn)({orig_sig_params}),
    void *self);

static {ret_raw} __hl_as_tramp_{hm.hook_id}(
    {orig_sig_params})
{{
    {ret_stmt}static_cast<{cname} *>(self)->{orig_name}({arg_list});
}}

{ret_raw} {cname}::{hm.name}({p_decl}){const_q}
{{
    if (!HL_AS_LIKELY(HL_Script_IsHookActive({hid}) == 0)) {{
        int edictIdx = (pev != NULL) ? ENTINDEX(ENT(pev)) : -1;
        {ret_stmt}{bridge_fn}(
            {bridge_args}__hl_as_tramp_{hm.hook_id},
            this);
    }}
    {ret_stmt}{orig_name}({arg_list});
}}
"""
            )

        if decl_lines:
            c_off = map_off(cinfo.class_close_offset)
            insert_txt = (
                "".join(decl_lines) + f"#line {cinfo.class_close_line} \"{rel_source}\"\n"
            ).encode("utf-8")
            edits.append((c_off, c_off, insert_txt))

        if (
            cinfo.annotation.replaceable
            and cinfo.factory_match is not None
            and (cinfo.factory_source is None or cinfo.factory_source == rel_source)
        ):
            fm_start, fm_end, _ = cinfo.factory_match
            fs = map_off(fm_start)
            fe = map_off(fm_end)
            map_name = cinfo.annotation.entity_name
            f_line = _line_of_offset(raw_bytes, fm_start)
            replacement = (
                f"#ifdef HL_ENABLE_SCRIPTING\n"
                f"extern \"C\" int HL_Script_TrySpawnEntity(const char *mapClassname, struct entvars_s *pev);\n"
                f"extern \"C\" UTIL_DLLEXPORT void {map_name}(entvars_t *pev);\n"
                f"void {map_name}(entvars_t *pev) {{\n"
                f"    if (HL_Script_TrySpawnEntity(\"{map_name}\", pev)) return;\n"
                f"    GetClassPtr(({cname} *)pev);\n"
                f"}}\n"
                f"#else\n"
                f"LINK_ENTITY_TO_CLASS({map_name}, {cname});\n"
                f"#endif\n"
                f"#line {f_line} \"{rel_source}\""
            ).encode("utf-8")
            edits.append((fs, fe, replacement))

    # Apply edits strictly right-to-left without overlapping offsets.
    edits.sort(key=lambda e: (e[0], e[1]), reverse=True)
    buf = bytearray(norm_bytes)
    for start, end, repl in edits:
        buf[start:end] = repl

    header_prelude = (
        f"#line 1 \"{rel_source}\"\n"
        f"#if defined(__GNUC__) || defined(__clang__)\n"
        f"#define HL_AS_LIKELY(x) __builtin_expect(!!(x), 1)\n"
        f"#else\n"
        f"#define HL_AS_LIKELY(x) (x)\n"
        f"#endif\n"
        f"#ifdef HL_ENABLE_SCRIPTING\n"
        f"extern \"C\" int HL_Script_IsHookActive(int hookId);\n"
        f"extern \"C\" int HL_Script_TrySpawnEntity(const char *mapClassname, struct entvars_s *pev);\n"
        f"#else\n"
        f"static inline int HL_Script_IsHookActive(int) {{ return 0; }}\n"
        f"static inline int HL_Script_TrySpawnEntity(const char *, struct entvars_s *) {{ return 0; }}\n"
        f"#endif\n"
    )
    if re.search(rb"#include", norm_bytes):
        # Put declarations after Valve's includes so entvars_s/UTIL_DLLEXPORT are ready.
        header_prelude = f"#line 1 \"{rel_source}\"\n"
        extra_decls = (
            "\n#if defined(__GNUC__) || defined(__clang__)\n"
            "#define HL_AS_LIKELY(x) __builtin_expect(!!(x), 1)\n"
            "#else\n"
            "#define HL_AS_LIKELY(x) (x)\n"
            "#endif\n"
            "#ifdef HL_ENABLE_SCRIPTING\n"
            "extern \"C\" int HL_Script_IsHookActive(int hookId);\n"
            "extern \"C\" int HL_Script_TrySpawnEntity(const char *mapClassname, struct entvars_s *pev);\n"
            "#endif\n"
        )
        # Re-build cleanly with extra_decls before footer blocks.
        footer_parts: List[str] = [extra_decls, "#ifdef HL_ENABLE_SCRIPTING"]
        footer_parts.extend(footer_blocks)
        if tu_field_footer.strip():
            footer_parts.append(tu_field_footer)
        footer_parts.append("#else")
        for cinfo in tu_classes:
            for hm in sorted(cinfo.hook_methods, key=lambda m: m.hook_id):
                ov = dispatch_overrides.get(hm.qualified_name)
                if not ov:
                    continue
                orig_name = ov["original_symbol_suffix"]
                ret_raw = hm.return_type.cpp_type if hm.return_type.cpp_kind != "Enum" else hm.canonical_return
                const_q = " const" if hm.is_const else ""
                ret_stmt = "" if ret_raw == "void" else "return "
                arg_list = _param_names(hm)
                footer_parts.append(
                    f"{ret_raw} {cinfo.name}::{hm.name}({_param_decl(hm)}){const_q} {{ {ret_stmt}{orig_name}({arg_list}); }}"
                )
        footer_parts.append("#endif\n")
        return header_prelude + buf.decode("utf-8", errors="surrogateescape") + "\n".join(footer_parts)

    return header_prelude + buf.decode("utf-8", errors="surrogateescape")
