import re
from typing import Dict, List, Tuple

from .ast_scanner import ClassInfo, FieldInfo, MethodInfo, ScanResult


def _order_classes(classes: Dict[str, ClassInfo], preferred_order: List[str]) -> List[ClassInfo]:
    ordered: List[ClassInfo] = []
    seen = set()
    for name in preferred_order:
        if name in classes and name not in seen:
            ordered.append(classes[name])
            seen.add(name)

    remaining = [c for name, c in sorted(classes.items()) if name not in seen]

    def depth(c: ClassInfo) -> int:
        d = 0
        cur = c.base_class
        visited = set()
        while cur and cur in classes and cur not in visited:
            visited.add(cur)
            d += 1
            cur = classes[cur].base_class
        return d

    remaining.sort(key=lambda c: (depth(c), c.name))
    ordered.extend(remaining)
    return ordered


def emit_angelscript(
    scan: ScanResult,
    types_config: Dict,
    all_fields: List[FieldInfo],
    field_ids: Dict[str, int],
    constants_text: str = "",
) -> Tuple[str, str]:
    ordered = _order_classes(scan.classes, types_config.get("class_id_order", []))
    class_id_map = {c.name: i for i, c in enumerate(ordered)}
    abstract_classes = set(types_config.get("abstract_classes", []))
    base_bindings = types_config.get("base_method_bindings", {})
    dispatch_overrides = types_config.get("dispatch_overrides", {})
    root_cls = types_config.get("root_base_class", "")

    fields_by_class: Dict[str, List[FieldInfo]] = {}
    for f in all_fields:
        fields_by_class.setdefault(f.class_name, []).append(f)

    base_lines: List[str] = []
    extern_lines: List[str] = []

    const_lines: List[str] = []
    seen_consts = set()
    for ename in sorted(scan.enums.keys()):
        einfo = scan.enums[ename]
        for cname_val, val in einfo.values:
            if cname_val in seen_consts:
                continue
            seen_consts.add(cname_val)
            const_lines.append(f"const int {cname_val} = {val};")
    if constants_text.strip():
        const_decl_re = re.compile(r"^\s*const\s+int\s+([A-Za-z_][A-Za-z0-9_]*)\s*=")
        for line in constants_text.replace("\r\n", "\n").splitlines():
            m = const_decl_re.match(line)
            if m:
                cname_val = m.group(1)
                if cname_val in seen_consts:
                    raise SystemExit(f"ERROR: Duplicate constant '{cname_val}' in constants_file collides with AST enum")
                seen_consts.add(cname_val)
            const_lines.append(line)
    if const_lines:
        base_lines.extend(const_lines)
        base_lines.append("")
        extern_lines.extend(const_lines)
        extern_lines.append("")

    for cinfo in ordered:
        cname = cinfo.name
        base_name = cinfo.base_class if (cinfo.base_class in scan.classes) else None
        base_id = class_id_map[cname]
        is_abs = cname in abstract_classes
        kw = "abstract class" if is_abs else "class"
        inherit = f" : {base_name}" if base_name else ""

        extern_lines.append(f"external shared {kw} {cname};")
        base_lines.append(f"shared {kw} {cname}{inherit} {{")

        if cname == root_cls or base_name is None:
            base_lines.extend(
                [
                    "    private EHANDLE m_edict;",
                    "",
                    "    void __SetEdict(const EHANDLE &in h) {",
                    "        m_edict = h;",
                    "    }",
                    "",
                    "    EHANDLE opImplConv() const {",
                    "        return m_edict;",
                    "    }",
                    "",
                    "    EHANDLE get_edict() const property {",
                    "        return m_edict;",
                    "    }",
                    "",
                    "    entvars_t@ get_pev() const property {",
                    "        return __hl_native::GetEntVars(m_edict);",
                    "    }",
                    "",
                    "    bool IsValid() const {",
                    "        return __hl_native::IsValid(m_edict);",
                    "    }",
                    "",
                    "    string GetClassname() const {",
                    "        return __hl_native::GetClassname(m_edict);",
                    "    }",
                    "",
                ]
            )

        if cname == "CBasePlayerItem":
            base_lines.append("    private CBasePlayer@ m_cachedPlayer;")
            base_lines.append("")

        emitted_methods = set()
        emitted_props = set()
        for m in base_bindings.get(cname, []):
            mname = m["name"]
            emitted_methods.add(mname)
            if m.get("property", False):
                if mname.startswith("get_"):
                    emitted_props.add(mname[4:])
                elif mname.startswith("set_"):
                    emitted_props.add(mname[4:])
            ret = m["return_type"]
            params = ", ".join(m["params"])
            const_q = " const" if m.get("const", False) else ""
            prop_q = " property" if m.get("property", False) else ""
            base_lines.append(f"    {ret} {mname}({params}){const_q}{prop_q} {{")
            body = m.get("body", "").replace("{base_id}", str(base_id))
            if body:
                base_lines.append(f"        {body}")
            base_lines.append("    }")
            base_lines.append("")

        for hm in sorted(cinfo.hook_methods, key=lambda x: x.name):
            if hm.name in emitted_methods:
                continue
            ov = dispatch_overrides.get(hm.qualified_name)
            if ov and ov.get("as_body"):
                emitted_methods.add(hm.name)
                params = ", ".join(f"{p.mapped.as_type} {p.name}" for p in hm.params)
                const_q = " const" if hm.is_const else ""
                base_lines.append(f"    {hm.return_type.as_type} {hm.name}({params}){const_q} {{")
                base_lines.append(f"        {ov['as_body']}")
                base_lines.append("    }")
                base_lines.append("")

        for f in fields_by_class.get(cname, []):
            if f.name in emitted_props:
                continue
            atype = f.mapped.as_type
            fid = str(field_ids[f.field_id])
            get_fn, set_fn = _field_native_expr(f.mapped.cpp_kind, fid)
            param_sig = f"const {atype} &in v" if atype in ("string", "Vector", "EHANDLE") else f"{atype} v"
            base_lines.append(f"    {atype} get_{f.name}() const property {{ return {get_fn}; }}")
            if not f.is_const:
                base_lines.append(f"    void set_{f.name}({param_sig}) property {{ {set_fn}; }}")

        base_lines.append("}")
        base_lines.append("")

    if "CBaseEntity" in scan.classes:
        helper_defs = [
            ("shared void SET_MODEL(CBaseEntity@ pEnt, const string &in model)", "SET_MODEL(pEnt !is null ? pEnt.edict : EHANDLE(), model);"),
            ("shared void UTIL_SetSize(CBaseEntity@ pEnt, const Vector &in mins, const Vector &in maxs)", "UTIL_SetSize(pEnt !is null ? pEnt.edict : EHANDLE(), mins, maxs);"),
            ("shared void UTIL_SetOrigin(CBaseEntity@ pEnt, const Vector &in origin)", "UTIL_SetOrigin(pEnt !is null ? pEnt.edict : EHANDLE(), origin);"),
            ("shared void UTIL_Remove(CBaseEntity@ pEnt)", "UTIL_Remove(pEnt !is null ? pEnt.edict : EHANDLE());"),
            ("shared int DROP_TO_FLOOR(CBaseEntity@ pEnt)", "return DROP_TO_FLOOR(pEnt !is null ? pEnt.edict : EHANDLE());"),
            ("shared void EMIT_SOUND(CBaseEntity@ pEnt, int channel, const string &in sample, float vol, float attn, int flags = 0, int pitch = 100)", "EMIT_SOUND(pEnt !is null ? pEnt.edict : EHANDLE(), channel, sample, vol, attn, flags, pitch);"),
            ("shared void EMIT_SOUND_DYN(CBaseEntity@ pEnt, int channel, const string &in sample, float vol, float attn, int flags, int pitch)", "EMIT_SOUND_DYN(pEnt !is null ? pEnt.edict : EHANDLE(), channel, sample, vol, attn, flags, pitch);"),
            ("shared void STOP_SOUND(CBaseEntity@ pEnt, int channel, const string &in sample)", "STOP_SOUND(pEnt !is null ? pEnt.edict : EHANDLE(), channel, sample);"),
            ("shared void PLAY_SENTENCE(CBaseEntity@ pEnt, const string &in group, float vol, float attn, int flags = 0, int pitch = 100)", "PLAY_SENTENCE(pEnt !is null ? pEnt.edict : EHANDLE(), group, vol, attn, flags, pitch);"),
            ("shared void PLAYBACK_EVENT_FULL(int flags, CBaseEntity@ pInvoker, uint eventindex, float delay, const Vector &in origin, const Vector &in angles, float fparam1, float fparam2, int iparam1, int iparam2, int bparam1, int bparam2)", "PLAYBACK_EVENT_FULL(flags, pInvoker !is null ? pInvoker.edict : EHANDLE(), eventindex, delay, origin, angles, fparam1, fparam2, iparam1, iparam2, bparam1, bparam2);"),
            ("shared void MESSAGE_BEGIN(int msg_dest, int msg_type, const Vector &in origin, CBaseEntity@ pEnt)", "MESSAGE_BEGIN(msg_dest, msg_type, origin, pEnt !is null ? pEnt.edict : EHANDLE());"),
            ("shared void UTIL_TraceLine(const Vector &in vecStart, const Vector &in vecEnd, int igmon, CBaseEntity@ pIgnore, TraceResult &out ptr)", "UTIL_TraceLine(vecStart, vecEnd, igmon, pIgnore !is null ? pIgnore.edict : EHANDLE(), ptr);"),
            ("shared void UTIL_TraceHull(const Vector &in vecStart, const Vector &in vecEnd, int igmon, int hullNumber, CBaseEntity@ pIgnore, TraceResult &out ptr)", "UTIL_TraceHull(vecStart, vecEnd, igmon, hullNumber, pIgnore !is null ? pIgnore.edict : EHANDLE(), ptr);"),
        ]
        for sig, body in helper_defs:
            base_lines.append(f"{sig} {{")
            base_lines.append(f"    {body}")
            base_lines.append("}")
            base_lines.append("")
            extern_sig = sig.replace("shared ", "external shared ", 1)
            extern_lines.append(f"{extern_sig};")
        extern_lines.append("")

    return "\n".join(base_lines), "\n".join(extern_lines) + "\n"


def _field_native_expr(cpp_kind: str, field_enum_id: str) -> Tuple[str, str]:
    if cpp_kind in ("Int", "Enum"):
        return (
            f"__hl_native::GetFieldInt(this.edict, {field_enum_id})",
            f"__hl_native::SetFieldInt(this.edict, {field_enum_id}, v)",
        )
    if cpp_kind == "Float":
        return (
            f"__hl_native::GetFieldFloat(this.edict, {field_enum_id})",
            f"__hl_native::SetFieldFloat(this.edict, {field_enum_id}, v)",
        )
    if cpp_kind == "Bool":
        return (
            f"__hl_native::GetFieldBool(this.edict, {field_enum_id})",
            f"__hl_native::SetFieldBool(this.edict, {field_enum_id}, v)",
        )
    if cpp_kind == "Vec":
        return (
            f"__hl_native::GetFieldVec(this.edict, {field_enum_id})",
            f"__hl_native::SetFieldVec(this.edict, {field_enum_id}, v)",
        )
    if cpp_kind == "String":
        return (
            f"__hl_native::GetFieldString(this.edict, {field_enum_id})",
            f"__hl_native::SetFieldString(this.edict, {field_enum_id}, v)",
        )
    if cpp_kind == "Edict":
        return (
            f"__hl_native::GetFieldEdict(this.edict, {field_enum_id})",
            f"__hl_native::SetFieldEdict(this.edict, {field_enum_id}, v)",
        )
    raise ValueError(f"Unsupported cpp_kind: {cpp_kind}")
