#!/usr/bin/env python3
import argparse
import ctypes
import glob
import hashlib
import json
import os
import re
import shlex
import subprocess
import sys
from pathlib import Path
from typing import Dict, List, Optional, Tuple


GCC_ONLY_FLAGS = {
    "-fexpensive-optimizations",
    "-fno-gnu-unique",
    "-fno-delete-null-pointer-checks",
    "-mfpmath=387",
    "-gdwarf-2",
    "-g2",
    "-g",
    "-w",
    "-O0",
    "-O1",
    "-O2",
    "-O3",
    "-Os",
}

MSVC_VALUE_PREFIXES = (
    "/I",
    "-I",
    "/D",
    "-D",
    "/U",
    "-U",
    "/FI",
    "-FI",
)

EXPECTED_CC_BY_ABI = {
    "win32_msvc": "X86ThisCall",
    "linux_gcc_x86": "C",
}


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def sha256_file(path: Path) -> str:
    return sha256_bytes(path.read_bytes())


def normalize_rel_path(path: Path, source_root: Path) -> str:
    try:
        return path.resolve().relative_to(source_root.resolve()).as_posix()
    except ValueError:
        return path.as_posix()


def normalize_canonical_type(raw: str) -> str:
    s = raw.strip()
    s = re.sub(r"\b(struct|class|enum)\s+", "", s)
    s = re.sub(r"\s+", " ", s)
    s = re.sub(r"\s*\*\s*", " *", s)
    s = re.sub(r"\s*&\s*", " &", s)
    s = re.sub(r"\s*,\s*", ", ", s)
    return s.strip()


def get_clang_version_string(cindex) -> str:
    try:
        fn = cindex.conf.lib.clang_getClangVersion
        fn.restype = cindex._CXString
        fn.argtypes = []
        cx_str = fn()
        return str(cindex._CXString.from_result(cx_str, fn, ()))
    except Exception:
        try:
            import clang

            return f"libclang {getattr(clang, '__version__', '18.1.1')}"
        except Exception:
            return "libclang 18"
def load_libclang(explicit_lib: Optional[str]):
    from clang import cindex

    if explicit_lib:
        cindex.Config.set_library_file(explicit_lib)
        return cindex

    if os.name == "nt":
        try:
            import clang as clang_pkg

            pkg_dir = Path(clang_pkg.__file__).resolve().parent
            matches = list(pkg_dir.rglob("libclang.dll"))
            if matches:
                cindex.Config.set_library_file(str(matches[0]))
                return cindex
        except Exception:
            pass
    else:
        candidates = sorted(glob.glob("/usr/lib/llvm-18/lib/libclang*.so*"))
        candidates += sorted(glob.glob("/usr/lib/x86_64-linux-gnu/libclang-18.so*"))
        for cand in candidates:
            if os.path.isfile(cand):
                cindex.Config.set_library_file(cand)
                return cindex

    return cindex


def discover_msvc_system_includes() -> List[str]:
    env_inc = os.environ.get("INCLUDE", "")
    if env_inc.strip():
        return [p for p in env_inc.split(";") if p.strip() and os.path.isdir(p)]

    includes: List[str] = []
    vswhere = Path(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)")) / "Microsoft Visual Studio" / "Installer" / "vswhere.exe"
    if vswhere.is_file():
        res = subprocess.run(
            [
                str(vswhere),
                "-latest",
                "-products",
                "*",
                "-requires",
                "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
                "-property",
                "installationPath",
            ],
            capture_output=True,
            text=True,
            check=False,
        )
        vs_path = res.stdout.strip()
        if vs_path:
            msvc_dirs = sorted(Path(vs_path, "VC", "Tools", "MSVC").glob("*"))
            if msvc_dirs:
                inc = msvc_dirs[-1] / "include"
                if inc.is_dir():
                    includes.append(str(inc))

    kits_inc = Path(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)")) / "Windows Kits" / "10" / "Include"
    if kits_inc.is_dir():
        versions = sorted([p for p in kits_inc.iterdir() if p.is_dir() and p.name.startswith("10.")])
        if versions:
            ver = versions[-1]
            for sub in ("ucrt", "shared", "um", "winrt", "cppwinrt"):
                sub_p = ver / sub
                if sub_p.is_dir():
                    includes.append(str(sub_p))
    return includes


def split_windows_command(cmd: str) -> List[str]:
    tokens: List[str] = []
    cur: List[str] = []
    in_quote = False
    for ch in cmd:
        if ch == '"':
            in_quote = not in_quote
        elif ch.isspace() and not in_quote:
            if cur:
                tokens.append("".join(cur))
                cur = []
        else:
            cur.append(ch)
    if cur:
        tokens.append("".join(cur))
    return tokens


def split_compile_command(entry: Dict, is_win32: bool) -> List[str]:
    if "arguments" in entry and isinstance(entry["arguments"], list):
        return [str(a) for a in entry["arguments"]]
    cmd = str(entry.get("command", ""))
    if is_win32:
        return split_windows_command(cmd)
    return shlex.split(cmd, posix=True)


def find_compile_entry(entries: List[Dict], rel_source: str, source_root: Path) -> Tuple[Dict, Path]:
    target_norm = rel_source.replace("\\", "/").lower()
    expected_abs = (source_root / rel_source).resolve()

    for entry in entries:
        file_str = str(entry.get("file", ""))
        directory = Path(str(entry.get("directory", source_root)))
        candidate = Path(file_str)
        if not candidate.is_absolute():
            candidate = directory / candidate
        try:
            cand_resolved = candidate.resolve()
        except OSError:
            cand_resolved = candidate
        if cand_resolved == expected_abs:
            return entry, cand_resolved
        if cand_resolved.as_posix().lower().endswith("/" + target_norm):
            if "/generated/" not in cand_resolved.as_posix().lower():
                return entry, cand_resolved

    raise SystemExit(
        f"ERROR: Could not find original compile_commands.json entry for '{rel_source}' "
        f"(expected {expected_abs.as_posix()})"
    )


def translate_flags(raw_tokens: List[str], work_dir: Path, target_abi: str) -> List[str]:
    is_win32 = target_abi == "win32_msvc"
    args: List[str] = []

    if len(raw_tokens) > 1:
        raw_tokens = raw_tokens[1:]

    i = 0
    while i < len(raw_tokens):
        tok = raw_tokens[i].strip()
        i += 1
        if not tok:
            continue

        if is_win32:
            if tok in ("/c", "-c", "/nologo", "/W0", "/W1", "/W2", "/W3", "/W4", "/Zi", "/ZI", "/Z7", "/O1", "/O2", "/Od", "/Ox", "/Oi", "/Oy-", "/Gy", "/GL", "/GR", "/GR-", "/MD", "/MDd", "/MT", "/MTd"):
                continue
            if tok.startswith(("/Fo", "/Fd", "/Fp", "/Fe", "/external:", "/FS", "/EH", "/std:", "/Zc:", "/GS", "/Gm", "/RTC", "/MP", "/TP", "/TC", "/arch:", "/Q")):
                continue
            if tok in ("/I", "-I", "/D", "-D", "/U", "-U", "/FI", "-FI") and i < len(raw_tokens):
                val = raw_tokens[i].strip()
                i += 1
                if tok in ("/I", "-I"):
                    p = Path(val)
                    if not p.is_absolute():
                        p = work_dir / p
                    args.extend(["-I", p.as_posix()])
                elif tok in ("/D", "-D"):
                    args.append("-D" + val)
                elif tok in ("/U", "-U"):
                    args.append("-U" + val)
                elif tok in ("/FI", "-FI"):
                    args.extend(["-include", val])
                continue
            if tok.startswith(("/I", "-I")) and len(tok) > 2:
                val = tok[2:].strip('"')
                p = Path(val)
                if not p.is_absolute():
                    p = work_dir / p
                args.extend(["-I", p.as_posix()])
                continue
            if tok.startswith(("/D", "-D")) and len(tok) > 2:
                args.append("-D" + tok[2:].strip('"'))
                continue
            if tok.startswith(("/U", "-U")) and len(tok) > 2:
                args.append("-U" + tok[2:].strip('"'))
                continue
            if tok.startswith(("/FI", "-FI")) and len(tok) > 3:
                args.extend(["-include", tok[3:].strip('"')])
                continue
            continue

        if tok in ("-c", "-o") or tok == "-MF" or tok == "-MT" or tok == "-MQ":
            if tok in ("-o", "-MF", "-MT", "-MQ") and i < len(raw_tokens):
                i += 1
            continue
        if tok in ("-MD", "-MMD", "-MP", "-fPIC", "-fpic", "-fvisibility=hidden"):
            continue
        if tok in GCC_ONLY_FLAGS or tok.startswith(("-march=", "-mtune=", "-Werror=", "-std=")):
            continue
        if tok in ("-I", "-isystem", "-D", "-U", "-include") and i < len(raw_tokens):
            val = raw_tokens[i].strip()
            i += 1
            if tok in ("-I", "-isystem"):
                p = Path(val)
                if not p.is_absolute():
                    p = work_dir / p
                args.extend([tok, p.as_posix()])
            else:
                args.extend([tok, val])
            continue
        if tok.startswith(("-I", "-D", "-U")):
            prefix = tok[:2]
            val = tok[2:]
            if prefix == "-I":
                p = Path(val)
                if not p.is_absolute():
                    p = work_dir / p
                args.extend(["-I", p.as_posix()])
            else:
                args.append(prefix + val)
            continue
        if tok.startswith("-f"):
            if tok in ("-fno-strict-aliasing", "-fpermissive"):
                args.append(tok)
            continue

    if is_win32:
        clang_args = [
            "-x",
            "c++",
            "--target=i686-pc-windows-msvc",
            "-m32",
            "-std=c++14",
            "-fms-extensions",
            "-fms-compatibility",
            "-fms-compatibility-version=19.44",
            "-fdelayed-template-parsing",
            "-Wno-everything",
        ]
        for inc in discover_msvc_system_includes():
            clang_args.extend(["-isystem", Path(inc).as_posix()])
        clang_args.extend(args)
        return clang_args

    return [
        "-x",
        "c++",
        "--target=i686-pc-linux-gnu",
        "-m32",
        "-std=gnu++11",
        "-fpermissive",
        "-Wno-everything",
    ] + args


def check_fatal_diagnostics(tu, label: str) -> List[str]:
    diags = []
    fatal = False
    for d in tu.diagnostics:
        if d.severity >= 3:
            loc = f"{d.location.file.name}:{d.location.line}:{d.location.column}" if d.location.file else "<unknown>"
            diags.append(f"[{d.severity}] {loc}: {d.spelling}")
        if d.severity >= 4:
            fatal = True
    if fatal:
        raise SystemExit(f"ERROR: Fatal Clang AST diagnostics while parsing {label}:\n" + "\n".join(diags[:20]))
    return diags


CX_CALLING_CONV_NAMES = {
    0: "Default",
    1: "C",
    2: "X86StdCall",
    3: "X86FastCall",
    4: "X86ThisCall",
    5: "X86Pascal",
    6: "AAPCS",
    7: "AAPCS_VFP",
    8: "X86RegCall",
    9: "IntelOclBicc",
    10: "Win64",
    11: "X86_64SysV",
    100: "Invalid",
}


def cursor_calling_convention(cindex, cursor) -> str:
    ft = cursor.type
    if ft is None:
        return "Unknown"
    try:
        fn = cindex.conf.lib.clang_getFunctionTypeCallingConv
        fn.argtypes = [cindex.Type]
        fn.restype = ctypes.c_int
        raw_cc = int(fn(ft))
        return CX_CALLING_CONV_NAMES.get(raw_cc, f"CallingConv({raw_cc})")
    except Exception as exc:
        return f"Unknown({exc})"


def format_method_sig(cursor) -> str:
    ret = normalize_canonical_type(cursor.result_type.get_canonical().spelling)
    params = [normalize_canonical_type(a.type.get_canonical().spelling) for a in cursor.get_arguments()]
    return f"{ret} ({', '.join(params)})"


def find_class_and_methods(tu, class_name: str, method_name: str, target_file: Optional[Path] = None):
    cindex_cls_cursor = None
    definitions = []
    declarations = []

    target_resolved = target_file.resolve() if target_file else None

    def walk(node, in_target: bool):
        nonlocal cindex_cls_cursor
        if node.location.file is not None and target_resolved is not None:
            try:
                node_file = Path(node.location.file.name).resolve()
                same_file = node_file == target_resolved
            except OSError:
                same_file = False
        else:
            same_file = target_resolved is None

        if node.kind.name == "CLASS_DECL" and node.spelling == class_name and node.is_definition():
            if target_resolved is None or same_file:
                cindex_cls_cursor = node

        if node.kind.name == "CXX_METHOD" and node.spelling == method_name:
            sem_parent = node.semantic_parent
            if sem_parent is not None and sem_parent.spelling == class_name:
                if node.is_definition():
                    if target_resolved is None or same_file:
                        definitions.append(node)
                else:
                    if target_resolved is None or same_file:
                        declarations.append(node)

        for ch in node.get_children():
            if node.kind.name == "TRANSLATION_UNIT" and target_resolved is not None:
                if ch.location.file is None:
                    continue
                try:
                    if Path(ch.location.file.name).resolve() != target_resolved:
                        continue
                except OSError:
                    continue
            walk(ch, same_file)

    walk(tu.cursor, False)
    return cindex_cls_cursor, declarations, definitions


def find_method_name_offset(raw_bytes: bytes, cursor, method_name: str) -> Tuple[int, int]:
    start = cursor.extent.start.offset
    end = cursor.extent.end.offset
    header_end = raw_bytes.find(b"{", start, end)
    if header_end == -1:
        header_end = min(end, start + 256)
    snippet = raw_bytes[start:header_end]
    pattern = re.compile(rb"\b" + re.escape(method_name.encode("ascii")) + rb"\b(?=\s*\()")
    matches = list(pattern.finditer(snippet))
    if not matches:
        raise SystemExit(
            f"ERROR: Could not locate identifier '{method_name}' inside definition extent [{start}, {end}]"
        )
    m = matches[-1]
    return start + m.start(), start + m.end()


def find_class_closing_offset(raw_bytes: bytes, class_cursor) -> Tuple[int, int]:
    end = class_cursor.extent.end.offset
    start = class_cursor.extent.start.offset
    close_idx = raw_bytes.rfind(b"}", start, end)
    if close_idx == -1:
        raise SystemExit(f"ERROR: Could not locate closing brace for class {class_cursor.spelling}")
    line_num = raw_bytes[:close_idx].count(b"\n") + 1
    return close_idx, line_num


def collect_transitive_includes(tu, source_root: Path) -> List[str]:
    found = set()
    root_resolved = source_root.resolve()
    for inc in tu.get_includes():
        try:
            inc_path = Path(inc.include.name).resolve()
            rel = inc_path.relative_to(root_resolved).as_posix()
            found.add(rel)
        except Exception:
            continue
    return sorted(found)


def write_if_changed(path: Path, content: str) -> bool:
    data = content.replace("\r\n", "\n").encode("utf-8")
    if path.is_file() and path.read_bytes() == data:
        return False
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    return True


def generate_as_base(manifest: Dict) -> str:
    lines: List[str] = [
        "namespace hl_gen {",
        "}",
        "",
    ]

    for cls in manifest["base_classes"]:
        name = cls["script_class"]
        adapter = cls["adapter_type"]
        lines.append(f"shared class {name} {{")
        lines.append(f"    protected {adapter}@ m_adapter;")
        lines.append("")
        lines.append(f"    {name}() {{")
        lines.append("    }")
        lines.append("")
        lines.append(f"    void AttachAdapter({adapter}@ adapter) {{")
        lines.append("        @m_adapter = @adapter;")
        lines.append("    }")
        lines.append("")
        lines.append(f"    {adapter}@ GetAdapter() const {{")
        lines.append("        return @m_adapter;")
        lines.append("    }")
        lines.append("")
        lines.append("    bool IsValid() const {")
        lines.append("        return @m_adapter !is null && m_adapter.IsValid();")
        lines.append("    }")
        lines.append("")
        lines.append("    EntityHandle GetHandle() const {")
        lines.append("        if (@m_adapter is null) {")
        lines.append("            return EntityHandle();")
        lines.append("        }")
        lines.append("        return m_adapter.GetHandle();")
        lines.append("    }")
        lines.append("")
        lines.append("    string GetClassname() const {")
        lines.append("        if (@m_adapter is null) {")
        lines.append("            return \"\";")
        lines.append("        }")
        lines.append("        return m_adapter.GetClassname();")
        lines.append("    }")
        lines.append("")

        for m in cls["methods"]:
            mname = m["name"]
            ret = m["return_type"]
            params = ", ".join(m["params"])
            param_names = [p.split()[-1] for p in m["params"]]
            if mname == "Classify":
                lines.append(f"    {ret} {mname}({params}) {{")
                lines.append("        return @m_adapter !is null ? m_adapter.Classify() : 0;")
                lines.append("    }")
            elif mname == "IsAlive":
                lines.append(f"    {ret} {mname}({params}) {{")
                lines.append("        return @m_adapter !is null && m_adapter.IsAlive();")
                lines.append("    }")
            elif mname == "PrimaryAmmoIndex":
                lines.append(f"    {ret} {mname}({params}) {{")
                lines.append("        return @m_adapter !is null ? m_adapter.PrimaryAmmoIndex() : -1;")
                lines.append("    }")
            elif mname == "iItemSlot":
                lines.append(f"    {ret} {mname}({params}) {{")
                lines.append("        return @m_adapter !is null ? m_adapter.GetItemSlot() : 0;")
                lines.append("    }")
            elif mname == "CanDeploy":
                lines.append(f"    {ret} {mname}({params}) {{")
                lines.append("        return @m_adapter !is null && m_adapter.CanDeploy();")
                lines.append("    }")
            elif mname == "IsUseable":
                lines.append(f"    {ret} {mname}({params}) {{")
                lines.append("        return @m_adapter !is null && m_adapter.IsUseable();")
                lines.append("    }")
            elif mname == "OnTakeDamage":
                lines.append(f"    {ret} {mname}({params}) {{")
                lines.append("        if (@m_adapter is null) {")
                lines.append("            return 0;")
                lines.append("        }")
                lines.append(f"        return m_adapter.ApplyTakeDamage({', '.join(param_names)});")
                lines.append("    }")
            else:
                lines.append(f"    {ret} {mname}({params}) {{")
                lines.append("    }")
            lines.append("")

        lines.append("}")
        lines.append("")

        variant = cls.get("generated_variant")
        if variant:
            vname = variant["script_class"]
            vbase = variant["base_class"]
            lines.append(f"shared class {vname} : {vbase} {{")
            lines.append("    int m_variantDamageScalePct = 100;")
            lines.append("")
            lines.append(f"    {vname}() {{")
            lines.append("    }")
            lines.append("")
            lines.append("    int OnTakeDamage(float damage, int bitsDamageType) override {")
            lines.append("        float scaled = damage * (float(m_variantDamageScalePct) / 100.0f);")
            lines.append("        return CBaseMonster::OnTakeDamage(scaled, bitsDamageType);")
            lines.append("    }")
            lines.append("}")
            lines.append("")

    return "\n".join(lines)


def generate_cpp_glue(manifest: Dict, manifest_sha: str, target_abi: str) -> Tuple[str, str]:
    hook = manifest["dispatch_hooks"][0]
    hdr = "\n".join(
        [
            "#pragma once",
            "",
            "struct entvars_s;",
            "",
            "namespace hl::scripting::generated {",
            f"inline constexpr const char* kManifestSha256 = \"{manifest_sha}\";",
            f"inline constexpr const char* kTargetAbi = \"{target_abi}\";",
            f"inline constexpr const char* kPilotHookId = \"{hook['id']}\";",
            f"inline constexpr int kSchemaVersion = {manifest['schema_version']};",
            "}",
            "",
            "extern \"C\" int HL_Script_Dispatch_CZombie_TakeDamage(",
            "    int edictIndex,",
            "    struct entvars_s* pevInflictor,",
            "    struct entvars_s* pevAttacker,",
            "    float flDamage,",
            "    int bitsDamageType,",
            "    int (*origFn)(void* self, struct entvars_s* pevInflictor, struct entvars_s* pevAttacker, float flDamage, int bitsDamageType),",
            "    void* self);",
            "",
        ]
    )
    src = "\n".join(
        [
            "#include \"stage3_dispatch_gen.h\"",
            "",
            "namespace hl::scripting::generated {",
            "const char* GetManifestSha256() noexcept { return kManifestSha256; }",
            "const char* GetTargetAbi() noexcept { return kTargetAbi; }",
            "const char* GetPilotHookId() noexcept { return kPilotHookId; }",
            "}",
            "",
        ]
    )
    return hdr, src


def instrument_zombie_cpp(raw_bytes: bytes, rel_source: str, class_close_offset: int, class_close_line: int, name_start: int, name_end: int, hook: Dict) -> str:
    norm_bytes = raw_bytes.replace(b"\r\n", b"\n")

    def map_offset(orig_off: int) -> int:
        return orig_off - raw_bytes[:orig_off].count(b"\r\n")

    c_off = map_offset(class_close_offset)
    n_start = map_offset(name_start)
    n_end = map_offset(name_end)
    orig_name = hook["original_symbol_suffix"].encode("ascii")

    decl_insert = (
        f"\tint {hook['original_symbol_suffix']}(entvars_t *pevInflictor, entvars_t *pevAttacker, float flDamage, int bitsDamageType);\n"
        f"#line {class_close_line} \"{rel_source}\"\n"
    ).encode("utf-8")

    pieces = []
    header = f"#line 1 \"{rel_source}\"\n".encode("utf-8")
    pieces.append(header)

    if c_off < n_start:
        pieces.append(norm_bytes[:c_off])
        pieces.append(decl_insert)
        pieces.append(norm_bytes[c_off:n_start])
        pieces.append(orig_name)
        pieces.append(norm_bytes[n_end:])
    else:
        pieces.append(norm_bytes[:n_start])
        pieces.append(orig_name)
        pieces.append(norm_bytes[n_end:c_off])
        pieces.append(decl_insert)
        pieces.append(norm_bytes[c_off:])

    bridge_fn = hook["bridge_function"]
    orig_fn = hook["original_symbol_suffix"]
    footer = f"""

#ifdef HL_ENABLE_SCRIPTING
extern "C" int {bridge_fn}(
    int edictIndex,
    entvars_t *pevInflictor,
    entvars_t *pevAttacker,
    float flDamage,
    int bitsDamageType,
    int (*origFn)(void *self, entvars_t *pevInflictor, entvars_t *pevAttacker, float flDamage, int bitsDamageType),
    void *self);

static int __hl_as_tramp_CZombie_TakeDamage(
    void *self,
    entvars_t *pevInflictor,
    entvars_t *pevAttacker,
    float flDamage,
    int bitsDamageType)
{{
    return static_cast<CZombie *>(self)->{orig_fn}(pevInflictor, pevAttacker, flDamage, bitsDamageType);
}}

int CZombie::TakeDamage(entvars_t *pevInflictor, entvars_t *pevAttacker, float flDamage, int bitsDamageType)
{{
    int edictIdx = (pev != NULL) ? ENTINDEX(ENT(pev)) : -1;
    return {bridge_fn}(
        edictIdx,
        pevInflictor,
        pevAttacker,
        flDamage,
        bitsDamageType,
        __hl_as_tramp_CZombie_TakeDamage,
        this);
}}
#else
int CZombie::TakeDamage(entvars_t *pevInflictor, entvars_t *pevAttacker, float flDamage, int bitsDamageType)
{{
    return {orig_fn}(pevInflictor, pevAttacker, flDamage, bitsDamageType);
}}
#endif
"""
    pieces.append(footer.encode("utf-8"))
    return b"".join(pieces).decode("utf-8", errors="surrogateescape")


def main() -> int:
    parser = argparse.ArgumentParser(description="Stage 3 Clang 18 AST code generator")
    parser.add_argument("--manifest", required=True)
    parser.add_argument("--compile-commands", required=True)
    parser.add_argument("--source-root", required=True)
    parser.add_argument("--output-dir", default="")
    parser.add_argument("--target-abi", required=True, choices=["win32_msvc", "linux_gcc_x86"])
    parser.add_argument("--depfile", default="")
    parser.add_argument("--clang-library", default="")
    parser.add_argument("--report", default="")
    parser.add_argument("--check-only", action="store_true")
    parser.add_argument("--override-source", action="append", default=[], help="rel_path=abs_override_path")
    args = parser.parse_args()

    source_root = Path(args.source_root).resolve()
    manifest_path = Path(args.manifest).resolve()
    cc_path = Path(args.compile_commands).resolve()

    manifest_bytes = manifest_path.read_bytes()
    manifest_sha = sha256_bytes(manifest_bytes)
    manifest = json.loads(manifest_bytes.decode("utf-8"))

    overrides: Dict[str, Path] = {}
    for item in args.override_source:
        rel, abs_p = item.split("=", 1)
        overrides[rel.replace("\\", "/")] = Path(abs_p).resolve()

    cc_entries = json.loads(cc_path.read_text(encoding="utf-8"))
    cindex = load_libclang(args.clang_library or None)
    clang_version = get_clang_version_string(cindex)

    idx = cindex.Index.create()
    hook = manifest["dispatch_hooks"][0]
    rel_zombie = hook["source_file"]
    entry, zombie_path = find_compile_entry(cc_entries, rel_zombie, source_root)
    if rel_zombie in overrides:
        zombie_path = overrides[rel_zombie]

    work_dir = Path(str(entry.get("directory", source_root)))
    tokens = split_compile_command(entry, args.target_abi == "win32_msvc")
    clang_flags = translate_flags(tokens, work_dir, args.target_abi)

    parse_opts = cindex.TranslationUnit.PARSE_DETAILED_PROCESSING_RECORD
    tu = idx.parse(str(zombie_path), args=clang_flags, options=parse_opts)
    diags = check_fatal_diagnostics(tu, rel_zombie)

    cls_cursor, decls, defs = find_class_and_methods(tu, hook["class_name"], hook["method_name"], zombie_path)
    expected_ret = normalize_canonical_type(hook["canonical_return"])
    expected_params = [normalize_canonical_type(p) for p in hook["canonical_params"]]
    expected_sig = f"{expected_ret} ({', '.join(expected_params)})"
    expected_cc_name = EXPECTED_CC_BY_ABI[args.target_abi]

    if cls_cursor is None:
        raise SystemExit(
            f"ERROR: Class '{hook['class_name']}' definition not found in '{rel_zombie}'."
        )

    candidates = []
    for d in defs:
        sig = format_method_sig(d)
        cc = cursor_calling_convention(cindex, d)
        candidates.append((d, sig, cc))

    if len(candidates) != 1:
        cand_desc = "\n".join(
            f"  - {rel_zombie}:{d.location.line}:{d.location.column} -> {sig} [cc={cc}]"
            for d, sig, cc in candidates
        ) or "  (none)"
        raise SystemExit(
            f"ERROR: Expected exactly 1 definition for '{hook['qualified_name']}' in '{rel_zombie}', "
            f"found {len(candidates)}.\nExpected: {expected_sig} [cc={expected_cc_name}]\nCandidates:\n{cand_desc}"
        )

    matched_def, observed_sig, observed_cc = candidates[0]
    if observed_sig != expected_sig:
        raise SystemExit(
            f"ERROR: Signature mismatch for '{hook['qualified_name']}' in '{rel_zombie}:{matched_def.location.line}:{matched_def.location.column}'.\n"
            f"Expected: {expected_sig}\nObserved: {observed_sig}"
        )
    if observed_cc != expected_cc_name:
        raise SystemExit(
            f"ERROR: Calling convention mismatch for '{hook['qualified_name']}' under target ABI '{args.target_abi}'.\n"
            f"Expected: {expected_cc_name}\nObserved: {observed_cc}"
        )

    base_reports = []
    transitive_deps = set(collect_transitive_includes(tu, source_root))
    transitive_deps.add(rel_zombie)
    transitive_deps.add(normalize_rel_path(manifest_path, source_root))

    for base_cls in manifest["base_classes"]:
        inc_lines = "\n".join(f"#include \"{h}\"" for h in base_cls["probe_includes"])
        probe_name = f"__hl_probe_{base_cls['name']}.cpp"
        probe_tu = idx.parse(
            probe_name,
            args=clang_flags,
            unsaved_files=[(probe_name, inc_lines + "\n")],
            options=parse_opts,
        )
        check_fatal_diagnostics(probe_tu, probe_name)
        b_cursor, _, _ = find_class_and_methods(probe_tu, base_cls["qualified_name"], "", None)
        if b_cursor is None:
            raise SystemExit(
                f"ERROR: Base class '{base_cls['qualified_name']}' not found via header '{base_cls['header_file']}'."
            )
        hdr_norm = normalize_rel_path(Path(b_cursor.location.file.name), source_root)
        transitive_deps.update(collect_transitive_includes(probe_tu, source_root))
        base_reports.append(
            {
                "name": base_cls["name"],
                "header": hdr_norm,
                "line": b_cursor.location.line,
                "column": b_cursor.location.column,
            }
        )

    raw_zombie = zombie_path.read_bytes()
    class_close_off, class_close_line = find_class_closing_offset(raw_zombie, cls_cursor)
    name_start, name_end = find_method_name_offset(raw_zombie, matched_def, hook["method_name"])

    report = {
        "schema_version": manifest["schema_version"],
        "target_abi": args.target_abi,
        "clang_version": clang_version,
        "manifest_sha256": manifest_sha,
        "hook": {
            "id": hook["id"],
            "source_file": rel_zombie,
            "qualified_name": hook["qualified_name"],
            "expected_signature": expected_sig,
            "observed_signature": observed_sig,
            "expected_calling_convention": expected_cc_name,
            "observed_calling_convention": observed_cc,
            "definition_line": matched_def.location.line,
            "definition_column": matched_def.location.column,
            "class_close_line": class_close_line,
            "extent_start_offset": matched_def.extent.start.offset,
            "extent_end_offset": matched_def.extent.end.offset,
        },
        "base_classes": base_reports,
        "transitive_dependency_count": len(transitive_deps),
        "non_fatal_diagnostic_count": len(diags),
    }

    if args.check_only:
        if args.report:
            write_if_changed(Path(args.report), json.dumps(report, indent=2, sort_keys=True) + "\n")
        print(json.dumps(report, indent=2, sort_keys=True))
        return 0

    if not args.output_dir:
        raise SystemExit("ERROR: --output-dir is required unless --check-only is set")

    out_dir = Path(args.output_dir).resolve()
    gen_zombie = instrument_zombie_cpp(raw_zombie, rel_zombie, class_close_off, class_close_line, name_start, name_end, hook)
    gen_hdr, gen_src = generate_cpp_glue(manifest, manifest_sha, args.target_abi)
    gen_as = generate_as_base(manifest)

    outputs = {
        "dlls/zombie.cpp": gen_zombie,
        "cpp/stage3_dispatch_gen.h": gen_hdr,
        "cpp/stage3_dispatch_gen.cpp": gen_src,
        "scripts/hl_generated_base.as": gen_as,
    }

    output_hashes = {}
    for rel_out, content in outputs.items():
        out_path = out_dir / rel_out
        write_if_changed(out_path, content)
        output_hashes[rel_out] = sha256_file(out_path)

    metadata = dict(report)
    metadata["outputs"] = output_hashes
    metadata["transitive_dependencies"] = sorted(transitive_deps)
    meta_path = out_dir / "metadata.json"
    write_if_changed(meta_path, json.dumps(metadata, indent=2, sort_keys=True) + "\n")

    if args.depfile:
        dep_path = Path(args.depfile).resolve()
        target_file = (out_dir / "dlls/zombie.cpp").as_posix()
        dep_list = " ".join((source_root / d).as_posix().replace(" ", "\\ ") for d in sorted(transitive_deps) if (source_root / d).is_file())
        write_if_changed(dep_path, f"{target_file.replace(' ', '\\ ')}: {dep_list}\n")

    if args.report:
        write_if_changed(Path(args.report), json.dumps(metadata, indent=2, sort_keys=True) + "\n")

    print(f"[hl_codegen] OK target_abi={args.target_abi} hook={hook['id']} cc={observed_cc} outputs={len(outputs)}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
