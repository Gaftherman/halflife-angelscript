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

EXPECTED_CC_BY_ABI = {
    "win32_msvc": "X86ThisCall",
    "linux_gcc_x86": "C",
}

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

        if tok in ("-c", "-o") or tok in ("-MF", "-MT", "-MQ"):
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
        if tok in ("-fno-strict-aliasing", "-fpermissive"):
            args.append(tok)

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
    cls_cursor = None
    definitions = []
    declarations = []
    target_resolved = target_file.resolve() if target_file else None

    def walk(node):
        nonlocal cls_cursor
        same_file = target_resolved is None
        if target_resolved is not None and node.location.file is not None:
            try:
                same_file = Path(node.location.file.name).resolve() == target_resolved
            except OSError:
                same_file = False

        if node.kind.name == "CLASS_DECL" and node.spelling == class_name and node.is_definition():
            if same_file:
                cls_cursor = node

        if method_name and node.kind.name == "CXX_METHOD" and node.spelling == method_name:
            sem_parent = node.semantic_parent
            if sem_parent is not None and sem_parent.spelling == class_name and same_file:
                if node.is_definition():
                    definitions.append(node)
                else:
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
            walk(ch)

    walk(tu.cursor)
    return cls_cursor, declarations, definitions


def map_field_type(cindex, field_cursor) -> Optional[Dict]:
    if field_cursor.is_bitfield():
        return None
    raw_type = field_cursor.type.spelling.strip()
    canon_type = field_cursor.type.get_canonical()
    canon_spelling = normalize_canonical_type(canon_type.spelling)
    kind_name = canon_type.kind.name

    if raw_type == "string_t" or raw_type.endswith(" string_t"):
        return {"as_type": "string", "cpp_kind": "String", "cpp_type": raw_type, "raw_type": raw_type}
    if raw_type == "BOOL":
        return {"as_type": "bool", "cpp_kind": "Bool", "cpp_type": raw_type, "raw_type": raw_type}
    if raw_type == "EHANDLE" or canon_spelling == "EHANDLE":
        return {"as_type": "EHANDLE", "cpp_kind": "Edict", "cpp_type": "EHANDLE", "raw_type": raw_type}
    if raw_type == "Vector" or canon_spelling == "Vector":
        return {"as_type": "Vector", "cpp_kind": "Vec", "cpp_type": "Vector", "raw_type": raw_type}
    if kind_name == "BOOL":
        return {"as_type": "bool", "cpp_kind": "Bool", "cpp_type": "bool", "raw_type": raw_type}
    if kind_name == "FLOAT":
        return {"as_type": "float", "cpp_kind": "Float", "cpp_type": "float", "raw_type": raw_type}
    if kind_name == "INT":
        return {"as_type": "int", "cpp_kind": "Int", "cpp_type": canon_spelling, "raw_type": raw_type}
    if kind_name == "ENUM":
        return {"as_type": "int", "cpp_kind": "Enum", "cpp_type": canon_spelling, "raw_type": raw_type}
    return None


def extract_class_fields(cindex, cls_cursor, cls_name: str, exclude_names: set, source_kind: str) -> List[Dict]:
    fields: List[Dict] = []
    seen = set()
    for child in cls_cursor.get_children():
        if child.kind.name != "FIELD_DECL":
            continue
        fname = child.spelling.strip()
        if not fname or fname in seen or fname in exclude_names:
            continue
        if fname.startswith("m_pfn"):
            continue
        mapped = map_field_type(cindex, child)
        if mapped is None:
            continue
        seen.add(fname)
        access = child.access_specifier.name.lower() if child.access_specifier else "public"
        fields.append(
            {
                "id": f"{cls_name}_{fname}",
                "class_name": cls_name,
                "name": fname,
                "access": access,
                "as_type": mapped["as_type"],
                "cpp_kind": mapped["cpp_kind"],
                "cpp_type": mapped["cpp_type"],
                "raw_type": mapped["raw_type"],
                "source_kind": source_kind,
            }
        )
    fields.sort(key=lambda item: item["name"])
    return fields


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


def as_getter_setter_expr(field: Dict, field_enum_id: str) -> Tuple[str, str]:
    kind = field["cpp_kind"]
    if kind in ("Int", "Enum"):
        return (
            f"__hl_native::GetFieldInt(this.edict, {field_enum_id})",
            f"__hl_native::SetFieldInt(this.edict, {field_enum_id}, v)",
        )
    if kind == "Float":
        return (
            f"__hl_native::GetFieldFloat(this.edict, {field_enum_id})",
            f"__hl_native::SetFieldFloat(this.edict, {field_enum_id}, v)",
        )
    if kind == "Bool":
        return (
            f"__hl_native::GetFieldBool(this.edict, {field_enum_id})",
            f"__hl_native::SetFieldBool(this.edict, {field_enum_id}, v)",
        )
    if kind == "Vec":
        return (
            f"__hl_native::GetFieldVec(this.edict, {field_enum_id})",
            f"__hl_native::SetFieldVec(this.edict, {field_enum_id}, v)",
        )
    if kind == "String":
        return (
            f"__hl_native::GetFieldString(this.edict, {field_enum_id})",
            f"__hl_native::SetFieldString(this.edict, {field_enum_id}, v)",
        )
    if kind == "Edict":
        return (
            f"__hl_native::GetFieldEdict(this.edict, {field_enum_id})",
            f"__hl_native::SetFieldEdict(this.edict, {field_enum_id}, v)",
        )
    raise ValueError(f"Unsupported cpp_kind: {kind}")


def generate_as_base(manifest: Dict, fields_by_class: Dict[str, List[Dict]], field_ids: Dict[str, int]) -> Tuple[str, str]:
    base_lines: List[str] = []
    extern_lines: List[str] = []

    for cls in manifest["class_hierarchy"]:
        cname = cls["name"]
        base_name = cls["base_class"]
        base_id = cls["base_class_id"]
        is_abs = bool(cls.get("abstract", False))
        kw = "abstract class" if is_abs else "class"
        inherit = f" : {base_name}" if base_name else ""

        extern_lines.append(f"external shared {kw} {cname};")
        base_lines.append(f"shared {kw} {cname}{inherit} {{")

        if base_name is None:
            base_lines.append("    private EHANDLE m_edict;")
            base_lines.append("")
            base_lines.append("    EHANDLE get_edict() const property {")
            base_lines.append("        return m_edict;")
            base_lines.append("    }")
            base_lines.append("")
            base_lines.append("    entvars_t@ get_pev() const property {")
            base_lines.append("        return __hl_native::GetEntVars(m_edict);")
            base_lines.append("    }")
            base_lines.append("")
            base_lines.append("    bool IsValid() const {")
            base_lines.append("        return __hl_native::IsValid(m_edict);")
            base_lines.append("    }")
            base_lines.append("")
            base_lines.append("    string GetClassname() const {")
            base_lines.append("        return __hl_native::GetClassname(m_edict);")
            base_lines.append("    }")
            base_lines.append("")

        for m in cls.get("methods", []):
            mname = m["name"]
            ret = m["return_type"]
            params = ", ".join(m["params"])
            const_q = " const" if m.get("const", False) else ""
            base_lines.append(f"    {ret} {mname}({params}){const_q} {{")
            if mname == "Classify":
                base_lines.append("        return __hl_native::CallBase_Classify(this.edict);")
            elif mname == "IsAlive":
                base_lines.append("        return __hl_native::CallBase_IsAlive(this.edict);")
            elif mname == "Spawn":
                base_lines.append(f"        __hl_native::CallBase_Spawn(this.edict, {base_id});")
            elif mname == "Precache":
                base_lines.append(f"        __hl_native::CallBase_Precache(this.edict, {base_id});")
            elif mname == "TakeDamage":
                if cname == "CZombie":
                    base_lines.append("        return __hl_native::CallOriginal_CZombie_TakeDamage(this.edict, pevInflictor, pevAttacker, flDamage, bitsDamageType);")
                else:
                    base_lines.append(f"        return __hl_native::CallBase_TakeDamage(this.edict, {base_id}, pevInflictor, pevAttacker, flDamage, bitsDamageType);")
            elif mname == "PrimaryAmmoIndex":
                base_lines.append("        return __hl_native::CallWeapon_PrimaryAmmoIndex(this.edict);")
            elif mname == "iItemSlot":
                base_lines.append("        return __hl_native::CallWeapon_ItemSlot(this.edict);")
            elif mname == "CanDeploy":
                base_lines.append("        return __hl_native::CallWeapon_CanDeploy(this.edict);")
            elif mname == "IsUseable":
                base_lines.append("        return __hl_native::CallWeapon_IsUseable(this.edict);")
            base_lines.append("    }")
            base_lines.append("")

        for f in fields_by_class.get(cname, []):
            fname = f["name"]
            atype = f["as_type"]
            fid = str(field_ids[f["id"]])
            get_expr, set_expr = as_getter_setter_expr(f, fid)
            param_sig = f"const {atype} &in v" if atype in ("string", "Vector", "EHANDLE") else f"{atype} v"
            base_lines.append(f"    {atype} get_{fname}() const property {{ return {get_expr}; }}")
            base_lines.append(f"    void set_{fname}({param_sig}) property {{ {set_expr}; }}")

        base_lines.append("}")
        base_lines.append("")

    return "\n".join(base_lines), "\n".join(extern_lines) + "\n"


def generate_field_cpp(all_fields: List[Dict], field_ids: Dict[str, int]) -> Tuple[str, str, str]:
    header_fields = [f for f in all_fields if f["source_kind"] == "header"]
    zombie_fields = [f for f in all_fields if f["source_kind"] == "zombie_cpp"]

    h_lines = [
        "#pragma once",
        "",
        "#include <string>",
        "#include \"scripting/runtime/IGoldSrcHost.h\"",
        "",
        "namespace hl::scripting::generated {",
        "",
        "enum class EntityFieldId : int {",
    ]
    for f in all_fields:
        h_lines.append(f"    {f['id']} = {field_ids[f['id']]},")
    h_lines.extend(
        [
            "    Count = " + str(len(all_fields)),
            "};",
            "",
            "int HL_GetEntityFieldInt(int edictIndex, int fieldId) noexcept;",
            "bool HL_SetEntityFieldInt(int edictIndex, int fieldId, int value) noexcept;",
            "float HL_GetEntityFieldFloat(int edictIndex, int fieldId) noexcept;",
            "bool HL_SetEntityFieldFloat(int edictIndex, int fieldId, float value) noexcept;",
            "bool HL_GetEntityFieldBool(int edictIndex, int fieldId) noexcept;",
            "bool HL_SetEntityFieldBool(int edictIndex, int fieldId, bool value) noexcept;",
            "Vec3Value HL_GetEntityFieldVec(int edictIndex, int fieldId) noexcept;",
            "bool HL_SetEntityFieldVec(int edictIndex, int fieldId, const Vec3Value& value) noexcept;",
            "std::string HL_GetEntityFieldString(int edictIndex, int fieldId);",
            "bool HL_SetEntityFieldString(int edictIndex, int fieldId, const std::string& value);",
            "int HL_GetEntityFieldEdict(int edictIndex, int fieldId) noexcept;",
            "bool HL_SetEntityFieldEdict(int edictIndex, int fieldId, int targetEdictIndex) noexcept;",
            "",
            "int HL_CallBaseTakeDamage(int edictIndex, BaseClassId baseClass, int inflictorIndex, int attackerIndex, float damage, int bitsDamageType);",
            "void HL_CallBaseSpawn(int edictIndex, BaseClassId baseClass);",
            "void HL_CallBasePrecache(int edictIndex, BaseClassId baseClass);",
            "bool HL_IsEntityOfClass(int edictIndex, BaseClassId cls) noexcept;",
            "",
            "}",
            "",
        ]
    )

    c_lines = [
        "#include \"extdll.h\"",
        "#include \"util.h\"",
        "#include \"cbase.h\"",
        "#include \"weapons.h\"",
        "#include \"stage5_fields_gen.h\"",
        "",
        "extern \"C\" {",
        "int HL_Script_Zombie_GetFieldInt(void* self, int fieldId);",
        "int HL_Script_Zombie_SetFieldInt(void* self, int fieldId, int value);",
        "float HL_Script_Zombie_GetFieldFloat(void* self, int fieldId);",
        "int HL_Script_Zombie_SetFieldFloat(void* self, int fieldId, float value);",
        "int HL_Script_Zombie_GetFieldBool(void* self, int fieldId);",
        "int HL_Script_Zombie_SetFieldBool(void* self, int fieldId, int value);",
        "void HL_Script_Zombie_GetFieldVec(void* self, int fieldId, float* outX, float* outY, float* outZ);",
        "int HL_Script_Zombie_SetFieldVec(void* self, int fieldId, float x, float y, float z);",
        "const char* HL_Script_Zombie_GetFieldString(void* self, int fieldId);",
        "int HL_Script_Zombie_SetFieldString(void* self, int fieldId, const char* value);",
        "int HL_Script_Zombie_GetFieldEdict(void* self, int fieldId);",
        "int HL_Script_Zombie_SetFieldEdict(void* self, int fieldId, int targetEdictIndex);",
        "int HL_Script_IsZombie(void* self);",
        "}",
        "",
        "namespace hl_gen_access {",
        "template <typename Tag, typename MemPtr, MemPtr Ptr>",
        "struct FieldAccess {",
        "    friend MemPtr GetFieldPtr(Tag) noexcept { return Ptr; }",
        "};",
    ]

    for f in header_fields:
        tag = f"Tag_{f['id']}"
        mtype = f"{f['cpp_type']} {f['class_name']}::*"
        c_lines.append(f"struct {tag} {{}};")
        c_lines.append(f"{mtype} GetFieldPtr({tag}) noexcept;")
        c_lines.append(f"template struct FieldAccess<{tag}, {mtype}, &{f['class_name']}::{f['name']}>;")

    c_lines.extend(
        [
            "}",
            "",
            "namespace hl::scripting::generated {",
            "namespace {",
            "CBaseEntity* ResolveEntity(int edictIndex) noexcept {",
            "    if (edictIndex < 0 || gpGlobals == nullptr || edictIndex >= gpGlobals->maxEntities || g_engfuncs.pfnPEntityOfEntIndex == nullptr) {",
            "        return nullptr;",
            "    }",
            "    edict_t* ent = g_engfuncs.pfnPEntityOfEntIndex(edictIndex);",
            "    if (ent == nullptr || ent->free) {",
            "        return nullptr;",
            "    }",
            "    return static_cast<CBaseEntity*>(GET_PRIVATE(ent));",
            "}",
            "}",
            "",
            "int HL_GetEntityFieldInt(int edictIndex, int fieldId) noexcept {",
            "    CBaseEntity* base = ResolveEntity(edictIndex);",
            "    if (base == nullptr) return 0;",
            "    switch (static_cast<EntityFieldId>(fieldId)) {",
        ]
    )
    for f in header_fields:
        if f["cpp_kind"] in ("Int", "Enum"):
            c_lines.append(f"    case EntityFieldId::{f['id']}:")
            c_lines.append(f"        if (auto* obj = dynamic_cast<{f['class_name']}*>(base)) return static_cast<int>(obj->*hl_gen_access::GetFieldPtr(hl_gen_access::Tag_{f['id']}{{}}));")
            c_lines.append("        return 0;")
    for f in zombie_fields:
        if f["cpp_kind"] in ("Int", "Enum"):
            c_lines.append(f"    case EntityFieldId::{f['id']}: return HL_Script_Zombie_GetFieldInt(base, fieldId);")
    c_lines.extend(["    default: return 0;", "    }", "}", ""])

    c_lines.extend([
        "bool HL_SetEntityFieldInt(int edictIndex, int fieldId, int value) noexcept {",
        "    CBaseEntity* base = ResolveEntity(edictIndex);",
        "    if (base == nullptr) return false;",
        "    switch (static_cast<EntityFieldId>(fieldId)) {",
    ])
    for f in header_fields:
        if f["cpp_kind"] in ("Int", "Enum"):
            c_lines.append(f"    case EntityFieldId::{f['id']}:")
            c_lines.append(f"        if (auto* obj = dynamic_cast<{f['class_name']}*>(base)) {{ obj->*hl_gen_access::GetFieldPtr(hl_gen_access::Tag_{f['id']}{{}}) = static_cast<{f['cpp_type']}>(value); return true; }}")
            c_lines.append("        return false;")
    for f in zombie_fields:
        if f["cpp_kind"] in ("Int", "Enum"):
            c_lines.append(f"    case EntityFieldId::{f['id']}: return HL_Script_Zombie_SetFieldInt(base, fieldId, value) != 0;")
    c_lines.extend(["    default: return false;", "    }", "}", ""])

    c_lines.extend([
        "float HL_GetEntityFieldFloat(int edictIndex, int fieldId) noexcept {",
        "    CBaseEntity* base = ResolveEntity(edictIndex);",
        "    if (base == nullptr) return 0.0f;",
        "    switch (static_cast<EntityFieldId>(fieldId)) {",
    ])
    for f in header_fields:
        if f["cpp_kind"] == "Float":
            c_lines.append(f"    case EntityFieldId::{f['id']}:")
            c_lines.append(f"        if (auto* obj = dynamic_cast<{f['class_name']}*>(base)) return obj->*hl_gen_access::GetFieldPtr(hl_gen_access::Tag_{f['id']}{{}});")
            c_lines.append("        return 0.0f;")
    for f in zombie_fields:
        if f["cpp_kind"] == "Float":
            c_lines.append(f"    case EntityFieldId::{f['id']}: return HL_Script_Zombie_GetFieldFloat(base, fieldId);")
    c_lines.extend(["    default: return 0.0f;", "    }", "}", ""])

    c_lines.extend([
        "bool HL_SetEntityFieldFloat(int edictIndex, int fieldId, float value) noexcept {",
        "    CBaseEntity* base = ResolveEntity(edictIndex);",
        "    if (base == nullptr) return false;",
        "    switch (static_cast<EntityFieldId>(fieldId)) {",
    ])
    for f in header_fields:
        if f["cpp_kind"] == "Float":
            c_lines.append(f"    case EntityFieldId::{f['id']}:")
            c_lines.append(f"        if (auto* obj = dynamic_cast<{f['class_name']}*>(base)) {{ obj->*hl_gen_access::GetFieldPtr(hl_gen_access::Tag_{f['id']}{{}}) = value; return true; }}")
            c_lines.append("        return false;")
    for f in zombie_fields:
        if f["cpp_kind"] == "Float":
            c_lines.append(f"    case EntityFieldId::{f['id']}: return HL_Script_Zombie_SetFieldFloat(base, fieldId, value) != 0;")
    c_lines.extend(["    default: return false;", "    }", "}", ""])

    c_lines.extend([
        "bool HL_GetEntityFieldBool(int edictIndex, int fieldId) noexcept {",
        "    CBaseEntity* base = ResolveEntity(edictIndex);",
        "    if (base == nullptr) return false;",
        "    switch (static_cast<EntityFieldId>(fieldId)) {",
    ])
    for f in header_fields:
        if f["cpp_kind"] == "Bool":
            c_lines.append(f"    case EntityFieldId::{f['id']}:")
            c_lines.append(f"        if (auto* obj = dynamic_cast<{f['class_name']}*>(base)) return (obj->*hl_gen_access::GetFieldPtr(hl_gen_access::Tag_{f['id']}{{}})) != 0;")
            c_lines.append("        return false;")
    for f in zombie_fields:
        if f["cpp_kind"] == "Bool":
            c_lines.append(f"    case EntityFieldId::{f['id']}: return HL_Script_Zombie_GetFieldBool(base, fieldId) != 0;")
    c_lines.extend(["    default: return false;", "    }", "}", ""])

    c_lines.extend([
        "bool HL_SetEntityFieldBool(int edictIndex, int fieldId, bool value) noexcept {",
        "    CBaseEntity* base = ResolveEntity(edictIndex);",
        "    if (base == nullptr) return false;",
        "    switch (static_cast<EntityFieldId>(fieldId)) {",
    ])
    for f in header_fields:
        if f["cpp_kind"] == "Bool":
            c_lines.append(f"    case EntityFieldId::{f['id']}:")
            c_lines.append(f"        if (auto* obj = dynamic_cast<{f['class_name']}*>(base)) {{ obj->*hl_gen_access::GetFieldPtr(hl_gen_access::Tag_{f['id']}{{}}) = static_cast<{f['cpp_type']}>(value ? 1 : 0); return true; }}")
            c_lines.append("        return false;")
    for f in zombie_fields:
        if f["cpp_kind"] == "Bool":
            c_lines.append(f"    case EntityFieldId::{f['id']}: return HL_Script_Zombie_SetFieldBool(base, fieldId, value ? 1 : 0) != 0;")
    c_lines.extend(["    default: return false;", "    }", "}", ""])

    c_lines.extend([
        "Vec3Value HL_GetEntityFieldVec(int edictIndex, int fieldId) noexcept {",
        "    Vec3Value out{};",
        "    CBaseEntity* base = ResolveEntity(edictIndex);",
        "    if (base == nullptr) return out;",
        "    switch (static_cast<EntityFieldId>(fieldId)) {",
    ])
    for f in header_fields:
        if f["cpp_kind"] == "Vec":
            c_lines.append(f"    case EntityFieldId::{f['id']}:")
            c_lines.append(f"        if (auto* obj = dynamic_cast<{f['class_name']}*>(base)) {{ const Vector& v = obj->*hl_gen_access::GetFieldPtr(hl_gen_access::Tag_{f['id']}{{}}); out = {{v.x, v.y, v.z}}; }}")
            c_lines.append("        return out;")
    for f in zombie_fields:
        if f["cpp_kind"] == "Vec":
            c_lines.append(f"    case EntityFieldId::{f['id']}: HL_Script_Zombie_GetFieldVec(base, fieldId, &out.x, &out.y, &out.z); return out;")
    c_lines.extend(["    default: return out;", "    }", "}", ""])

    c_lines.extend([
        "bool HL_SetEntityFieldVec(int edictIndex, int fieldId, const Vec3Value& value) noexcept {",
        "    CBaseEntity* base = ResolveEntity(edictIndex);",
        "    if (base == nullptr) return false;",
        "    switch (static_cast<EntityFieldId>(fieldId)) {",
    ])
    for f in header_fields:
        if f["cpp_kind"] == "Vec":
            c_lines.append(f"    case EntityFieldId::{f['id']}:")
            c_lines.append(f"        if (auto* obj = dynamic_cast<{f['class_name']}*>(base)) {{ obj->*hl_gen_access::GetFieldPtr(hl_gen_access::Tag_{f['id']}{{}}) = Vector(value.x, value.y, value.z); return true; }}")
            c_lines.append("        return false;")
    for f in zombie_fields:
        if f["cpp_kind"] == "Vec":
            c_lines.append(f"    case EntityFieldId::{f['id']}: return HL_Script_Zombie_SetFieldVec(base, fieldId, value.x, value.y, value.z) != 0;")
    c_lines.extend(["    default: return false;", "    }", "}", ""])

    c_lines.extend([
        "std::string HL_GetEntityFieldString(int edictIndex, int fieldId) {",
        "    CBaseEntity* base = ResolveEntity(edictIndex);",
        "    if (base == nullptr) return \"\";",
        "    switch (static_cast<EntityFieldId>(fieldId)) {",
    ])
    for f in header_fields:
        if f["cpp_kind"] == "String":
            c_lines.append(f"    case EntityFieldId::{f['id']}:")
            c_lines.append(f"        if (auto* obj = dynamic_cast<{f['class_name']}*>(base)) {{ string_t st = obj->*hl_gen_access::GetFieldPtr(hl_gen_access::Tag_{f['id']}{{}}); return st ? std::string(STRING(st)) : std::string(); }}")
            c_lines.append("        return \"\";")
    for f in zombie_fields:
        if f["cpp_kind"] == "String":
            c_lines.append(f"    case EntityFieldId::{f['id']}: {{ const char* s = HL_Script_Zombie_GetFieldString(base, fieldId); return s ? std::string(s) : std::string(); }}")
    c_lines.extend(["    default: return \"\";", "    }", "}", ""])

    c_lines.extend([
        "bool HL_SetEntityFieldString(int edictIndex, int fieldId, const std::string& value) {",
        "    CBaseEntity* base = ResolveEntity(edictIndex);",
        "    if (base == nullptr) return false;",
        "    switch (static_cast<EntityFieldId>(fieldId)) {",
    ])
    for f in header_fields:
        if f["cpp_kind"] == "String":
            c_lines.append(f"    case EntityFieldId::{f['id']}:")
            c_lines.append(f"        if (auto* obj = dynamic_cast<{f['class_name']}*>(base)) {{ obj->*hl_gen_access::GetFieldPtr(hl_gen_access::Tag_{f['id']}{{}}) = ALLOC_STRING(value.c_str()); return true; }}")
            c_lines.append("        return false;")
    for f in zombie_fields:
        if f["cpp_kind"] == "String":
            c_lines.append(f"    case EntityFieldId::{f['id']}: return HL_Script_Zombie_SetFieldString(base, fieldId, value.c_str()) != 0;")
    c_lines.extend(["    default: return false;", "    }", "}", ""])

    c_lines.extend([
        "int HL_GetEntityFieldEdict(int edictIndex, int fieldId) noexcept {",
        "    CBaseEntity* base = ResolveEntity(edictIndex);",
        "    if (base == nullptr) return -1;",
        "    switch (static_cast<EntityFieldId>(fieldId)) {",
    ])
    for f in header_fields:
        if f["cpp_kind"] == "Edict":
            c_lines.append(f"    case EntityFieldId::{f['id']}:")
            c_lines.append(f"        if (auto* obj = dynamic_cast<{f['class_name']}*>(base)) {{ edict_t* e = (obj->*hl_gen_access::GetFieldPtr(hl_gen_access::Tag_{f['id']}{{}})).Get(); return (e != nullptr && !e->free) ? g_engfuncs.pfnIndexOfEdict(e) : -1; }}")
            c_lines.append("        return -1;")
    for f in zombie_fields:
        if f["cpp_kind"] == "Edict":
            c_lines.append(f"    case EntityFieldId::{f['id']}: return HL_Script_Zombie_GetFieldEdict(base, fieldId);")
    c_lines.extend(["    default: return -1;", "    }", "}", ""])

    c_lines.extend([
        "bool HL_SetEntityFieldEdict(int edictIndex, int fieldId, int targetEdictIndex) noexcept {",
        "    CBaseEntity* base = ResolveEntity(edictIndex);",
        "    if (base == nullptr) return false;",
        "    edict_t* target = nullptr;",
        "    if (targetEdictIndex >= 0 && gpGlobals != nullptr && targetEdictIndex < gpGlobals->maxEntities && g_engfuncs.pfnPEntityOfEntIndex != nullptr) {",
        "        target = g_engfuncs.pfnPEntityOfEntIndex(targetEdictIndex);",
        "        if (target != nullptr && target->free) target = nullptr;",
        "    }",
        "    switch (static_cast<EntityFieldId>(fieldId)) {",
    ])
    for f in header_fields:
        if f["cpp_kind"] == "Edict":
            c_lines.append(f"    case EntityFieldId::{f['id']}:")
            c_lines.append(f"        if (auto* obj = dynamic_cast<{f['class_name']}*>(base)) {{ (obj->*hl_gen_access::GetFieldPtr(hl_gen_access::Tag_{f['id']}{{}})).Set(target); return true; }}")
            c_lines.append("        return false;")
    for f in zombie_fields:
        if f["cpp_kind"] == "Edict":
            c_lines.append(f"    case EntityFieldId::{f['id']}: return HL_Script_Zombie_SetFieldEdict(base, fieldId, targetEdictIndex) != 0;")
    c_lines.extend(["    default: return false;", "    }", "}", ""])

    c_lines.extend(
        [
            "int HL_CallBaseTakeDamage(int edictIndex, BaseClassId baseClass, int inflictorIndex, int attackerIndex, float damage, int bitsDamageType) {",
            "    CBaseEntity* base = ResolveEntity(edictIndex);",
            "    if (base == nullptr || base->pev == nullptr) return 0;",
            "    edict_t* world = g_engfuncs.pfnPEntityOfEntIndex(0);",
            "    edict_t* infEnt = (inflictorIndex >= 0) ? g_engfuncs.pfnPEntityOfEntIndex(inflictorIndex) : world;",
            "    edict_t* atkEnt = (attackerIndex >= 0) ? g_engfuncs.pfnPEntityOfEntIndex(attackerIndex) : world;",
            "    entvars_t* infVars = (infEnt != nullptr && !infEnt->free) ? &infEnt->v : base->pev;",
            "    entvars_t* atkVars = (atkEnt != nullptr && !atkEnt->free) ? &atkEnt->v : base->pev;",
            "    if (baseClass == BaseClassId::CBaseMonster) {",
            "        if (auto* m = dynamic_cast<CBaseMonster*>(base)) return m->CBaseMonster::TakeDamage(infVars, atkVars, damage, bitsDamageType);",
            "        return 0;",
            "    }",
            "    if (baseClass == BaseClassId::CBaseEntity || baseClass == BaseClassId::CBaseDelay || baseClass == BaseClassId::CBaseAnimating || baseClass == BaseClassId::CBaseToggle) {",
            "        return base->CBaseEntity::TakeDamage(infVars, atkVars, damage, bitsDamageType);",
            "    }",
            "    return base->TakeDamage(infVars, atkVars, damage, bitsDamageType);",
            "}",
            "",
            "void HL_CallBaseSpawn(int edictIndex, BaseClassId baseClass) {",
            "    CBaseEntity* base = ResolveEntity(edictIndex);",
            "    if (base == nullptr) return;",
            "    if (baseClass == BaseClassId::CBaseMonster) {",
            "        if (auto* m = dynamic_cast<CBaseMonster*>(base)) m->CBaseMonster::Spawn();",
            "        return;",
            "    }",
            "    base->CBaseEntity::Spawn();",
            "}",
            "",
            "void HL_CallBasePrecache(int edictIndex, BaseClassId baseClass) {",
            "    CBaseEntity* base = ResolveEntity(edictIndex);",
            "    if (base == nullptr) return;",
            "    if (baseClass == BaseClassId::CBaseMonster) {",
            "        if (auto* m = dynamic_cast<CBaseMonster*>(base)) m->CBaseMonster::Precache();",
            "        return;",
            "    }",
            "    base->CBaseEntity::Precache();",
            "}",
            "",
            "bool HL_IsEntityOfClass(int edictIndex, BaseClassId cls) noexcept {",
            "    CBaseEntity* base = ResolveEntity(edictIndex);",
            "    if (base == nullptr) return false;",
            "    switch (cls) {",
            "    case BaseClassId::CBaseEntity: return true;",
            "    case BaseClassId::CBaseDelay: return dynamic_cast<CBaseDelay*>(base) != nullptr;",
            "    case BaseClassId::CBaseAnimating: return dynamic_cast<CBaseAnimating*>(base) != nullptr;",
            "    case BaseClassId::CBaseToggle: return dynamic_cast<CBaseToggle*>(base) != nullptr;",
            "    case BaseClassId::CBaseMonster: return dynamic_cast<CBaseMonster*>(base) != nullptr;",
            "    case BaseClassId::CBasePlayerItem: return dynamic_cast<CBasePlayerItem*>(base) != nullptr;",
            "    case BaseClassId::CBasePlayerWeapon: return dynamic_cast<CBasePlayerWeapon*>(base) != nullptr;",
            "    case BaseClassId::CZombie: return HL_Script_IsZombie(base) != 0;",
            "    default: return false;",
            "    }",
            "}",
            "",
            "}",
            "",
        ]
    )

    z_lines = [
        "",
        "namespace hl_zombie_access {",
        "template <typename Tag, typename MemPtr, MemPtr Ptr>",
        "struct FieldAccess {",
        "    friend MemPtr GetFieldPtr(Tag) noexcept { return Ptr; }",
        "};",
    ]
    for f in zombie_fields:
        tag = f"Tag_{f['id']}"
        mtype = f"{f['cpp_type']} CZombie::*"
        z_lines.append(f"struct {tag} {{}};")
        z_lines.append(f"{mtype} GetFieldPtr({tag}) noexcept;")
        z_lines.append(f"template struct FieldAccess<{tag}, {mtype}, &CZombie::{f['name']}>;")
    z_lines.append("}")
    z_lines.append("")
    z_lines.append("extern \"C\" {")
    z_lines.append("static CZombie* AsZombie(void* self) {")
    z_lines.append("    return self != NULL ? dynamic_cast<CZombie*>(static_cast<CBaseEntity*>(self)) : NULL;")
    z_lines.append("}")
    z_lines.append("int HL_Script_IsZombie(void* self) {")
    z_lines.append("    return AsZombie(self) != NULL ? 1 : 0;")
    z_lines.append("}")
    z_lines.append("int HL_Script_Zombie_GetFieldInt(void* self, int fieldId) {")
    z_lines.append("    CZombie* obj = AsZombie(self);")
    z_lines.append("    if (obj == NULL) return 0;")
    z_lines.append("    switch (fieldId) {")
    for f in zombie_fields:
        if f["cpp_kind"] in ("Int", "Enum"):
            z_lines.append(f"    case {field_ids[f['id']]}: return static_cast<int>(obj->*hl_zombie_access::GetFieldPtr(hl_zombie_access::Tag_{f['id']}()));")
    z_lines.append("    default: return 0;")
    z_lines.append("    }")
    z_lines.append("}")
    z_lines.append("int HL_Script_Zombie_SetFieldInt(void* self, int fieldId, int value) {")
    z_lines.append("    CZombie* obj = AsZombie(self);")
    z_lines.append("    if (obj == NULL) return 0;")
    z_lines.append("    switch (fieldId) {")
    for f in zombie_fields:
        if f["cpp_kind"] in ("Int", "Enum"):
            z_lines.append(f"    case {field_ids[f['id']]}: obj->*hl_zombie_access::GetFieldPtr(hl_zombie_access::Tag_{f['id']}()) = static_cast<{f['cpp_type']}>(value); return 1;")
    z_lines.append("    default: return 0;")
    z_lines.append("    }")
    z_lines.append("}")
    z_lines.append("float HL_Script_Zombie_GetFieldFloat(void* self, int fieldId) {")
    z_lines.append("    CZombie* obj = AsZombie(self);")
    z_lines.append("    if (obj == NULL) return 0.0f;")
    z_lines.append("    switch (fieldId) {")
    for f in zombie_fields:
        if f["cpp_kind"] == "Float":
            z_lines.append(f"    case {field_ids[f['id']]}: return obj->*hl_zombie_access::GetFieldPtr(hl_zombie_access::Tag_{f['id']}());")
    z_lines.append("    default: return 0.0f;")
    z_lines.append("    }")
    z_lines.append("}")
    z_lines.append("int HL_Script_Zombie_SetFieldFloat(void* self, int fieldId, float value) {")
    z_lines.append("    CZombie* obj = AsZombie(self);")
    z_lines.append("    if (obj == NULL) return 0;")
    z_lines.append("    switch (fieldId) {")
    for f in zombie_fields:
        if f["cpp_kind"] == "Float":
            z_lines.append(f"    case {field_ids[f['id']]}: obj->*hl_zombie_access::GetFieldPtr(hl_zombie_access::Tag_{f['id']}()) = value; return 1;")
    z_lines.append("    default: return 0;")
    z_lines.append("    }")
    z_lines.append("}")
    z_lines.append("int HL_Script_Zombie_GetFieldBool(void* self, int fieldId) {")
    z_lines.append("    CZombie* obj = AsZombie(self);")
    z_lines.append("    if (obj == NULL) return 0;")
    z_lines.append("    switch (fieldId) {")
    for f in zombie_fields:
        if f["cpp_kind"] == "Bool":
            z_lines.append(f"    case {field_ids[f['id']]}: return (obj->*hl_zombie_access::GetFieldPtr(hl_zombie_access::Tag_{f['id']}())) != 0 ? 1 : 0;")
    z_lines.append("    default: return 0;")
    z_lines.append("    }")
    z_lines.append("}")
    z_lines.append("int HL_Script_Zombie_SetFieldBool(void* self, int fieldId, int value) {")
    z_lines.append("    CZombie* obj = AsZombie(self);")
    z_lines.append("    if (obj == NULL) return 0;")
    z_lines.append("    switch (fieldId) {")
    for f in zombie_fields:
        if f["cpp_kind"] == "Bool":
            z_lines.append(f"    case {field_ids[f['id']]}: obj->*hl_zombie_access::GetFieldPtr(hl_zombie_access::Tag_{f['id']}()) = static_cast<{f['cpp_type']}>(value ? 1 : 0); return 1;")
    z_lines.append("    default: return 0;")
    z_lines.append("    }")
    z_lines.append("}")
    z_lines.append("void HL_Script_Zombie_GetFieldVec(void* self, int fieldId, float* outX, float* outY, float* outZ) {")
    z_lines.append("    CZombie* obj = AsZombie(self);")
    z_lines.append("    if (obj == NULL) { *outX = 0.0f; *outY = 0.0f; *outZ = 0.0f; return; }")
    z_lines.append("    switch (fieldId) {")
    for f in zombie_fields:
        if f["cpp_kind"] == "Vec":
            z_lines.append(f"    case {field_ids[f['id']]}: {{ const Vector& v = obj->*hl_zombie_access::GetFieldPtr(hl_zombie_access::Tag_{f['id']}()); *outX = v.x; *outY = v.y; *outZ = v.z; return; }}")
    z_lines.append("    default: *outX = 0.0f; *outY = 0.0f; *outZ = 0.0f; return;")
    z_lines.append("    }")
    z_lines.append("}")
    z_lines.append("int HL_Script_Zombie_SetFieldVec(void* self, int fieldId, float x, float y, float z) {")
    z_lines.append("    CZombie* obj = AsZombie(self);")
    z_lines.append("    if (obj == NULL) return 0;")
    z_lines.append("    switch (fieldId) {")
    for f in zombie_fields:
        if f["cpp_kind"] == "Vec":
            z_lines.append(f"    case {field_ids[f['id']]}: obj->*hl_zombie_access::GetFieldPtr(hl_zombie_access::Tag_{f['id']}()) = Vector(x, y, z); return 1;")
    z_lines.append("    default: return 0;")
    z_lines.append("    }")
    z_lines.append("}")
    z_lines.append("const char* HL_Script_Zombie_GetFieldString(void* self, int fieldId) {")
    z_lines.append("    CZombie* obj = AsZombie(self);")
    z_lines.append("    if (obj == NULL) return \"\";")
    z_lines.append("    switch (fieldId) {")
    for f in zombie_fields:
        if f["cpp_kind"] == "String":
            z_lines.append(f"    case {field_ids[f['id']]}: {{ string_t st = obj->*hl_zombie_access::GetFieldPtr(hl_zombie_access::Tag_{f['id']}()); return st ? STRING(st) : \"\"; }}")
    z_lines.append("    default: return \"\";")
    z_lines.append("    }")
    z_lines.append("}")
    z_lines.append("int HL_Script_Zombie_SetFieldString(void* self, int fieldId, const char* value) {")
    z_lines.append("    CZombie* obj = AsZombie(self);")
    z_lines.append("    if (obj == NULL || value == NULL) return 0;")
    z_lines.append("    switch (fieldId) {")
    for f in zombie_fields:
        if f["cpp_kind"] == "String":
            z_lines.append(f"    case {field_ids[f['id']]}: obj->*hl_zombie_access::GetFieldPtr(hl_zombie_access::Tag_{f['id']}()) = ALLOC_STRING(value); return 1;")
    z_lines.append("    default: return 0;")
    z_lines.append("    }")
    z_lines.append("}")
    z_lines.append("int HL_Script_Zombie_GetFieldEdict(void* self, int fieldId) {")
    z_lines.append("    CZombie* obj = AsZombie(self);")
    z_lines.append("    if (obj == NULL) return -1;")
    z_lines.append("    switch (fieldId) {")
    for f in zombie_fields:
        if f["cpp_kind"] == "Edict":
            z_lines.append(f"    case {field_ids[f['id']]}: {{ edict_t* e = (obj->*hl_zombie_access::GetFieldPtr(hl_zombie_access::Tag_{f['id']}())).Get(); return (e != NULL && !e->free) ? g_engfuncs.pfnIndexOfEdict(e) : -1; }}")
    z_lines.append("    default: return -1;")
    z_lines.append("    }")
    z_lines.append("}")
    z_lines.append("int HL_Script_Zombie_SetFieldEdict(void* self, int fieldId, int targetEdictIndex) {")
    z_lines.append("    CZombie* obj = AsZombie(self);")
    z_lines.append("    if (obj == NULL) return 0;")
    z_lines.append("    edict_t* target = NULL;")
    z_lines.append("    if (targetEdictIndex >= 0 && gpGlobals != NULL && targetEdictIndex < gpGlobals->maxEntities && g_engfuncs.pfnPEntityOfEntIndex != NULL) {")
    z_lines.append("        target = g_engfuncs.pfnPEntityOfEntIndex(targetEdictIndex);")
    z_lines.append("        if (target != NULL && target->free) target = NULL;")
    z_lines.append("    }")
    z_lines.append("    switch (fieldId) {")
    for f in zombie_fields:
        if f["cpp_kind"] == "Edict":
            z_lines.append(f"    case {field_ids[f['id']]}: (obj->*hl_zombie_access::GetFieldPtr(hl_zombie_access::Tag_{f['id']}())).Set(target); return 1;")
    z_lines.append("    default: return 0;")
    z_lines.append("    }")
    z_lines.append("}")
    z_lines.append("}")
    z_lines.append("")

    return "\n".join(h_lines), "\n".join(c_lines), "\n".join(z_lines)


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


def instrument_zombie_cpp(
    raw_bytes: bytes,
    rel_source: str,
    class_close_offset: int,
    class_close_line: int,
    name_start: int,
    name_end: int,
    hook: Dict,
    zombie_bridge_footer: str,
) -> str:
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

    pieces = [f"#line 1 \"{rel_source}\"\n".encode("utf-8")]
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
{zombie_bridge_footer}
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
    parser = argparse.ArgumentParser(description="Stage 5 Clang 18 AST code generator")
    parser.add_argument("--manifest", required=True)
    parser.add_argument("--compile-commands", required=True)
    parser.add_argument("--source-root", required=True)
    parser.add_argument("--output-dir", default="")
    parser.add_argument("--target-abi", required=True, choices=["win32_msvc", "linux_gcc_x86"])
    parser.add_argument("--depfile", default="")
    parser.add_argument("--clang-library", default="")
    parser.add_argument("--report", default="")
    parser.add_argument("--check-only", action="store_true")
    parser.add_argument("--override-source", action="append", default=[])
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

    cls_cursor, _, defs = find_class_and_methods(tu, hook["class_name"], hook["method_name"], zombie_path)
    expected_ret = normalize_canonical_type(hook["canonical_return"])
    expected_params = [normalize_canonical_type(p) for p in hook["canonical_params"]]
    expected_sig = f"{expected_ret} ({', '.join(expected_params)})"
    expected_cc_name = EXPECTED_CC_BY_ABI[args.target_abi]

    if cls_cursor is None:
        raise SystemExit(f"ERROR: Class '{hook['class_name']}' definition not found in '{rel_zombie}'.")

    candidates = [(d, format_method_sig(d), cursor_calling_convention(cindex, d)) for d in defs]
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
            f"ERROR: Signature mismatch for '{hook['qualified_name']}'.\n"
            f"Expected: {expected_sig}\nObserved: {observed_sig}"
        )
    if observed_cc != expected_cc_name:
        raise SystemExit(
            f"ERROR: Calling convention mismatch for '{hook['qualified_name']}' under '{args.target_abi}'.\n"
            f"Expected: {expected_cc_name}\nObserved: {observed_cc}"
        )

    transitive_deps = set(collect_transitive_includes(tu, source_root))
    transitive_deps.add(rel_zombie)
    transitive_deps.add(normalize_rel_path(manifest_path, source_root))

    probe_cache: Dict[Tuple[str, ...], object] = {}
    class_reports = []
    fields_by_class: Dict[str, List[Dict]] = {}
    all_fields: List[Dict] = []

    for cls_spec in manifest["class_hierarchy"]:
        cname = cls_spec["name"]
        skind = cls_spec.get("source_kind", "header")
        excludes = set(cls_spec.get("exclude_fields", []))
        if skind == "zombie_cpp":
            c_cur = cls_cursor
            hdr_norm = rel_zombie
        else:
            inc_key = tuple(cls_spec["probe_includes"])
            if inc_key not in probe_cache:
                inc_lines = "\n".join(f"#include \"{h}\"" for h in inc_key)
                probe_name = f"__hl_probe_{len(probe_cache)}.cpp"
                ptu = idx.parse(
                    probe_name,
                    args=clang_flags,
                    unsaved_files=[(probe_name, inc_lines + "\n")],
                    options=parse_opts,
                )
                check_fatal_diagnostics(ptu, probe_name)
                transitive_deps.update(collect_transitive_includes(ptu, source_root))
                probe_cache[inc_key] = ptu
            c_cur, _, _ = find_class_and_methods(probe_cache[inc_key], cname, "", None)
            if c_cur is None:
                raise SystemExit(f"ERROR: Class '{cname}' not found via includes {cls_spec['probe_includes']}.")
            hdr_norm = normalize_rel_path(Path(c_cur.location.file.name), source_root)

        cfields = extract_class_fields(cindex, c_cur, cname, excludes, skind)
        fields_by_class[cname] = cfields
        all_fields.extend(cfields)
        class_reports.append(
            {
                "name": cname,
                "header": hdr_norm,
                "line": c_cur.location.line,
                "column": c_cur.location.column,
                "field_count": len(cfields),
                "private_field_count": sum(1 for f in cfields if f["access"] == "private"),
            }
        )

    found_qualified = {f"{f['class_name']}::{f['name']}" for f in all_fields}
    for req in manifest.get("required_fields", []):
        if req not in found_qualified:
            raise SystemExit(f"ERROR: Required field '{req}' missing from extracted AST fields.")

    field_ids: Dict[str, int] = {f["id"]: i for i, f in enumerate(all_fields)}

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
        "classes": class_reports,
        "field_count": len(all_fields),
        "fields": [
            {
                "id": f["id"],
                "enum_value": field_ids[f["id"]],
                "class_name": f["class_name"],
                "name": f["name"],
                "access": f["access"],
                "as_type": f["as_type"],
            }
            for f in all_fields
        ],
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
    fields_h, fields_cpp, zombie_bridge_footer = generate_field_cpp(all_fields, field_ids)
    gen_zombie = instrument_zombie_cpp(
        raw_zombie, rel_zombie, class_close_off, class_close_line, name_start, name_end, hook, zombie_bridge_footer
    )
    gen_hdr, gen_src = generate_cpp_glue(manifest, manifest_sha, args.target_abi)
    gen_base_as, gen_extern_as = generate_as_base(manifest, fields_by_class, field_ids)

    outputs = {
        "dlls/zombie.cpp": gen_zombie,
        "cpp/stage3_dispatch_gen.h": gen_hdr,
        "cpp/stage3_dispatch_gen.cpp": gen_src,
        "cpp/stage5_fields_gen.h": fields_h,
        "cpp/stage5_fields_gen.cpp": fields_cpp,
        "scripts/hl_generated_base.as": gen_base_as,
        "scripts/hl_generated_extern.as": gen_extern_as,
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
        dep_list = " ".join(
            (source_root / d).as_posix().replace(" ", "\\ ")
            for d in sorted(transitive_deps)
            if (source_root / d).is_file()
        )
        write_if_changed(dep_path, f"{target_file.replace(' ', '\\ ')}: {dep_list}\n")

    if args.report:
        write_if_changed(Path(args.report), json.dumps(metadata, indent=2, sort_keys=True) + "\n")

    print(
        f"[hl_codegen] OK target_abi={args.target_abi} hook={hook['id']} cc={observed_cc} "
        f"fields={len(all_fields)} outputs={len(outputs)}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
