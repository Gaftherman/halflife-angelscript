import ctypes
import glob
import os
import re
import shlex
import subprocess
from dataclasses import dataclass, field
from pathlib import Path
from typing import Dict, List, Optional, Set, Tuple

from .annotations import ReflectionAnnotation, read_cursor_annotations
from .type_mapper import MappedType, TypeMapper, normalize_canonical_type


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


@dataclass
class FieldInfo:
    field_id: str
    class_name: str
    name: str
    access: str
    mapped: MappedType
    source_kind: str
    source_file: str
    is_const: bool = False


@dataclass
class EnumInfo:
    name: str
    source_file: str
    values: List[Tuple[str, int]] = field(default_factory=list)


@dataclass
class MethodParam:
    name: str
    raw_type: str
    canonical_type: str
    mapped: MappedType


@dataclass
class MethodInfo:
    hook_id: str
    class_name: str
    name: str
    qualified_name: str
    return_type: MappedType
    canonical_return: str
    params: List[MethodParam]
    is_const: bool
    is_virtual: bool
    calling_convention: str
    source_file: str
    def_start_offset: int
    def_end_offset: int
    name_start_offset: int
    name_end_offset: int


@dataclass
class ClassInfo:
    name: str
    base_class: Optional[str]
    annotation: ReflectionAnnotation
    source_kind: str
    source_file: str
    class_close_offset: int
    class_close_line: int
    fields: List[FieldInfo] = field(default_factory=list)
    hook_methods: List[MethodInfo] = field(default_factory=list)
    factory_match: Optional[Tuple[int, int, str]] = None
    factory_source: Optional[str] = None


@dataclass
class ScanResult:
    classes: Dict[str, ClassInfo]
    tu_sources: List[str]
    transitive_deps: List[str]
    clang_version: str
    diagnostics: List[str]
    enums: Dict[str, EnumInfo] = field(default_factory=dict)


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


def load_libclang(explicit_lib: Optional[str] = None):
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
    vswhere = (
        Path(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)"))
        / "Microsoft Visual Studio"
        / "Installer"
        / "vswhere.exe"
    )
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

    kits_inc = (
        Path(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)"))
        / "Windows Kits"
        / "10"
        / "Include"
    )
    if kits_inc.is_dir():
        versions = sorted(p for p in kits_inc.iterdir() if p.is_dir() and p.name.startswith("10."))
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
            if tok in (
                "/c", "-c", "/nologo", "/W0", "/W1", "/W2", "/W3", "/W4",
                "/Zi", "/ZI", "/Z7", "/O1", "/O2", "/Od", "/Ox", "/Oi",
                "/Oy-", "/Gy", "/GL", "/GR", "/GR-", "/MD", "/MDd", "/MT", "/MTd",
            ):
                continue
            if tok.startswith((
                "/Fo", "/Fd", "/Fp", "/Fe", "/external:", "/FS", "/EH",
                "/std:", "/Zc:", "/GS", "/Gm", "/RTC", "/MP", "/TP", "/TC",
                "/arch:", "/Q",
            )):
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

        if tok in ("-c", "-o", "-MF", "-MT", "-MQ"):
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

    if "-DHL_AS_CODEGEN_PARSE" not in args:
        args.append("-DHL_AS_CODEGEN_PARSE")

    if is_win32:
        clang_args = [
            "-x", "c++",
            "--target=i686-pc-windows-msvc",
            "-m32",
            "-std=c++14",
            "-fms-extensions",
            "-fms-compatibility",
            "-fms-compatibility-version=19.44",
            "-fdelayed-template-parsing",
            "-D_ALLOW_COMPILER_AND_STL_VERSION_MISMATCH",
            "-Wno-everything",
        ]
        for inc in discover_msvc_system_includes():
            clang_args.extend(["-isystem", Path(inc).as_posix()])
        clang_args.extend(args)
        return clang_args

    return [
        "-x", "c++",
        "--target=i686-pc-linux-gnu",
        "-m32",
        "-std=gnu++11",
        "-fpermissive",
        "-Wno-everything",
    ] + args


def normalize_rel_path(path: Path, source_root: Path) -> str:
    try:
        return path.resolve().relative_to(source_root.resolve()).as_posix()
    except ValueError:
        return path.as_posix()


def cursor_calling_convention(cindex, cursor) -> str:
    ft = cursor.type
    if ft is None:
        return "Unknown"
    try:
        fn = cindex.conf.lib.clang_getFunctionTypeCallingConv
        fn.argtypes = [cindex.Type]
        fn.restype = ctypes.c_int
        return CX_CALLING_CONV_NAMES.get(int(fn(ft)), "Unknown")
    except Exception:
        return "Unknown"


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
            f"ERROR: Could not locate method identifier '{method_name}' in extent [{start}, {end}]"
        )
    m = matches[-1]
    return start + m.start(), start + m.end()


def find_class_closing_offset(raw_bytes: bytes, class_cursor) -> Tuple[int, int]:
    start = class_cursor.extent.start.offset
    end = class_cursor.extent.end.offset
    close_idx = raw_bytes.rfind(b"}", start, end)
    if close_idx == -1:
        raise SystemExit(f"ERROR: Could not locate closing brace for class {class_cursor.spelling}")
    line_num = raw_bytes[:close_idx].count(b"\n") + 1
    return close_idx, line_num


def find_factory_macro(raw_bytes: bytes, macro_name: str, entity_name: str, class_name: str) -> Optional[Tuple[int, int, str]]:
    if not macro_name or not entity_name:
        return None
    pat = re.compile(
        re.escape(macro_name.encode("ascii"))
        + rb"\s*\(\s*"
        + re.escape(entity_name.encode("ascii"))
        + rb"\s*,\s*"
        + re.escape(class_name.encode("ascii"))
        + rb"\s*\)\s*;"
    )
    m = pat.search(raw_bytes)
    if not m:
        return None
    return m.start(), m.end(), m.group(0).decode("utf-8", errors="ignore")


def check_fatal_diagnostics(tu, label: str) -> List[str]:
    diags: List[str] = []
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


def _is_same_file(cursor_file, target_resolved: Path) -> bool:
    if cursor_file is None:
        return False
    try:
        return Path(cursor_file.name).resolve() == target_resolved
    except OSError:
        return False


def scan_compile_commands(
    cindex,
    compile_commands_path: Path,
    source_root: Path,
    target_abi: str,
    types_config: Dict,
    mapper: TypeMapper,
    override_sources: Optional[Dict[str, Path]] = None,
) -> ScanResult:
    import json

    entries = json.loads(compile_commands_path.read_text(encoding="utf-8"))
    if not isinstance(entries, list) or not entries:
        raise SystemExit(f"ERROR: Empty or invalid compile_commands.json: {compile_commands_path}")

    is_win32 = target_abi == "win32_msvc"
    expected_cc = types_config.get("expected_calling_convention", {}).get(target_abi, "")
    factory_macro = types_config.get("factory_macro", "")
    root_resolved = source_root.resolve()
    idx = cindex.Index.create()

    classes: Dict[str, ClassInfo] = {}
    enums: Dict[str, EnumInfo] = {}
    reflected_enums: Set[str] = set(types_config.get("reflected_enums", []))
    tu_sources: List[str] = []
    transitive_deps: Set[str] = set()
    all_diags: List[str] = []
    seen_tu_files: Set[Path] = set()

    for entry in entries:
        file_str = str(entry.get("file", ""))
        work_dir = Path(str(entry.get("directory", source_root)))
        tu_path = Path(file_str)
        if not tu_path.is_absolute():
            tu_path = work_dir / tu_path
        tu_resolved = tu_path.resolve()
        if tu_resolved in seen_tu_files:
            continue
        if not tu_resolved.is_file():
            raise SystemExit(f"ERROR: Source file listed in compile_commands.json not found: {tu_resolved}")
        seen_tu_files.add(tu_resolved)

        rel_tu = normalize_rel_path(tu_resolved, source_root)
        parse_path = tu_resolved
        if override_sources and rel_tu in override_sources:
            parse_path = override_sources[rel_tu].resolve()
        tu_sources.append(rel_tu)
        raw_tokens = split_compile_command(entry, is_win32)
        clang_args = translate_flags(raw_tokens, work_dir, target_abi)

        tu = idx.parse(str(parse_path), args=clang_args)
        all_diags.extend(check_fatal_diagnostics(tu, rel_tu))

        transitive_deps.add(rel_tu)
        for inc in tu.get_includes():
            try:
                inc_resolved = Path(inc.include.name).resolve()
                transitive_deps.add(inc_resolved.relative_to(root_resolved).as_posix())
            except Exception:
                continue

        tu_raw_bytes = parse_path.read_bytes()
        tu_classes: Dict[str, ClassInfo] = {}
        method_defs: Dict[Tuple[str, str], List] = {}
        method_decls: Dict[Tuple[str, str], List] = {}

        def walk(node):
            if node.kind == cindex.CursorKind.CLASS_DECL and node.is_definition():
                annots = read_cursor_annotations(node)
                class_annot = next((a for a in annots if a.kind in ("as_class", "as_entity")), None)
                if class_annot is not None and not any(a.is_ignored for a in annots):
                    cname = node.spelling.strip()
                    if cname and cname not in classes:
                        base_name = None
                        for ch in node.get_children():
                            if ch.kind == cindex.CursorKind.CXX_BASE_SPECIFIER:
                                base_name = ch.spelling.replace("class ", "").replace("struct ", "").strip()
                                break
                        in_tu = _is_same_file(node.location.file, parse_path)
                        def_file = Path(node.location.file.name).resolve() if node.location.file else tu_resolved
                        rel_def = rel_tu if in_tu else normalize_rel_path(def_file, source_root)
                        source_kind = "tu" if in_tu else "header"
                        close_off = 0
                        close_line = 0
                        if in_tu:
                            close_off, close_line = find_class_closing_offset(tu_raw_bytes, node)
                        info = ClassInfo(
                            name=cname,
                            base_class=base_name,
                            annotation=class_annot,
                            source_kind=source_kind,
                            source_file=rel_def,
                            class_close_offset=close_off,
                            class_close_line=close_line,
                        )
                        if class_annot.expose_all:
                            seen_fields: Set[str] = set()
                            for ch in node.get_children():
                                if ch.kind != cindex.CursorKind.FIELD_DECL:
                                    continue
                                f_annots = read_cursor_annotations(ch)
                                if any(a.is_ignored for a in f_annots):
                                    continue
                                fname = ch.spelling.strip()
                                if not fname or fname in seen_fields or mapper.is_field_excluded(fname):
                                    continue
                                mapped = mapper.map_field_cursor(ch)
                                if mapped is None:
                                    continue
                                seen_fields.add(fname)
                                access = ch.access_specifier.name.lower() if ch.access_specifier else "public"
                                info.fields.append(
                                    FieldInfo(
                                        field_id=f"{cname}_{fname}",
                                        class_name=cname,
                                        name=fname,
                                        access=access,
                                        mapped=mapped,
                                        source_kind=source_kind,
                                        source_file=rel_def,
                                        is_const=bool(ch.type.is_const_qualified()),
                                    )
                                )
                            info.fields.sort(key=lambda f: f.name)
                        if in_tu and class_annot.replaceable and class_annot.entity_name:
                            info.factory_match = find_factory_macro(
                                tu_raw_bytes, factory_macro, class_annot.entity_name, cname
                            )
                            if info.factory_match is not None:
                                info.factory_source = rel_tu
                        classes[cname] = info
                        if in_tu:
                            tu_classes[cname] = info
                    elif cname in classes and _is_same_file(node.location.file, parse_path):
                        tu_classes[cname] = classes[cname]

            if node.kind == cindex.CursorKind.TYPEDEF_DECL and node.is_definition():
                tname = node.spelling.strip()
                if tname in reflected_enums and tname not in enums:
                    for ch in node.get_children():
                        if ch.kind == cindex.CursorKind.ENUM_DECL and ch.is_definition():
                            vals: List[Tuple[str, int]] = []
                            for ec in ch.get_children():
                                if ec.kind == cindex.CursorKind.ENUM_CONSTANT_DECL and ec.spelling:
                                    vals.append((ec.spelling.strip(), int(ec.enum_value)))
                            if vals:
                                ef = Path(ch.location.file.name).resolve() if ch.location.file else tu_resolved
                                enums[tname] = EnumInfo(
                                    name=tname,
                                    source_file=normalize_rel_path(ef, source_root),
                                    values=vals,
                                )

            if node.kind == cindex.CursorKind.ENUM_DECL and node.is_definition():
                e_annots = read_cursor_annotations(node)
                ename = node.spelling.strip()
                if (ename in reflected_enums or any(a.kind == "as_enum" for a in e_annots)) and ename and ename not in enums:
                    vals = []
                    for ec in node.get_children():
                        if ec.kind == cindex.CursorKind.ENUM_CONSTANT_DECL and ec.spelling:
                            vals.append((ec.spelling.strip(), int(ec.enum_value)))
                    if vals:
                        ef = Path(node.location.file.name).resolve() if node.location.file else tu_resolved
                        enums[ename] = EnumInfo(
                            name=ename,
                            source_file=normalize_rel_path(ef, source_root),
                            values=vals,
                        )

            if node.kind == cindex.CursorKind.CXX_METHOD and _is_same_file(node.location.file, parse_path):
                sem = node.semantic_parent
                if sem is not None and sem.spelling:
                    key = (sem.spelling.strip(), node.spelling.strip())
                    if node.is_definition():
                        method_defs.setdefault(key, []).append(node)
                    else:
                        method_decls.setdefault(key, []).append(node)

            for ch in node.get_children():
                if node.kind == cindex.CursorKind.TRANSLATION_UNIT and ch.location.file is not None:
                    try:
                        ch_path = Path(ch.location.file.name).resolve()
                        if ch_path != parse_path and not str(ch_path).startswith(str(root_resolved)):
                            continue
                    except OSError:
                        continue
                walk(ch)

        walk(tu.cursor)

        for cname, cinfo in list(classes.items()):
            if (
                cinfo.annotation.replaceable
                and cinfo.annotation.entity_name
                and cinfo.factory_match is None
                and cname not in tu_classes
            ):
                fm = find_factory_macro(tu_raw_bytes, factory_macro, cinfo.annotation.entity_name, cname)
                if fm is not None:
                    cinfo.factory_match = fm
                    cinfo.factory_source = rel_tu
                    tu_classes[cname] = cinfo

        for cname, cinfo in sorted(tu_classes.items()):
            if cinfo.annotation.kind != "as_entity":
                continue
            override_targets = types_config.get("dispatch_overrides", {})
            for (parent_cls, mname), defs in sorted(method_defs.items()):
                if parent_cls != cname:
                    continue
                if len(defs) != 1:
                    qname = f"{parent_cls}::{mname}"
                    if qname in override_targets:
                        raise SystemExit(
                            f"ERROR: Ambiguous definitions for override hook '{qname}' in {rel_tu} (found {len(defs)})"
                        )
                    continue
                mdef = defs[0]
                m_annots = read_cursor_annotations(mdef)
                if any(a.is_ignored for a in m_annots):
                    continue
                decls = method_decls.get((parent_cls, mname), [])
                decl = decls[0] if decls else mdef
                d_annots = read_cursor_annotations(decl)
                if any(a.is_ignored for a in d_annots):
                    continue

                is_virt = bool(decl.is_virtual_method() or mdef.is_virtual_method())
                explicit_hook = any(a.kind == "as_method" and "hook" in a.flags for a in (m_annots + d_annots))
                if not ((cinfo.annotation.hook_virtuals and is_virt) or explicit_hook):
                    continue
                if mdef.extent.start.line == mdef.extent.end.line and decl is mdef:
                    continue
                if mdef.location.file is None or not _is_same_file(mdef.location.file, parse_path):
                    continue
                if decl.location.file is None or not _is_same_file(decl.location.file, parse_path):
                    continue

                ret_mapped = mapper.map_type(mdef.result_type.spelling, mdef.result_type.get_canonical())
                if ret_mapped is None or ret_mapped.cpp_kind == "EntVarsPtr":
                    continue
                params: List[MethodParam] = []
                params_ok = True
                for arg_i, arg in enumerate(mdef.get_arguments()):
                    pmap = mapper.map_type(arg.type.spelling, arg.type.get_canonical(), allow_enum=True)
                    if pmap is None or pmap.cpp_kind == "Void":
                        params_ok = False
                        break
                    pname = arg.spelling.strip() or f"arg{arg_i}"
                    params.append(
                        MethodParam(
                            name=pname,
                            raw_type=arg.type.spelling.strip(),
                            canonical_type=normalize_canonical_type(arg.type.get_canonical().spelling),
                            mapped=pmap,
                        )
                    )
                if not params_ok:
                    continue

                cc = cursor_calling_convention(cindex, mdef)
                qname = f"{cname}::{mname}"
                if qname in override_targets and expected_cc and cc != expected_cc:
                    raise SystemExit(
                        f"ERROR: Unexpected calling convention for {qname} on {target_abi}: got {cc}, expected {expected_cc}"
                    )

                n_start, n_end = find_method_name_offset(tu_raw_bytes, mdef, mname)
                cinfo.hook_methods.append(
                    MethodInfo(
                        hook_id=f"{cname}_{mname}",
                        class_name=cname,
                        name=mname,
                        qualified_name=qname,
                        return_type=ret_mapped,
                        canonical_return=normalize_canonical_type(mdef.result_type.get_canonical().spelling),
                        params=params,
                        is_const=bool(mdef.is_const_method()),
                        is_virtual=is_virt,
                        calling_convention=cc,
                        source_file=rel_tu,
                        def_start_offset=mdef.extent.start.offset,
                        def_end_offset=mdef.extent.end.offset,
                        name_start_offset=n_start,
                        name_end_offset=n_end,
                    )
                )

    override_targets = types_config.get("dispatch_overrides", {})
    found_hook_qnames = {hm.qualified_name for c in classes.values() for hm in c.hook_methods}
    for qname, ov in override_targets.items():
        if qname not in found_hook_qnames:
            raise SystemExit(f"ERROR: Required dispatch override '{qname}' not found or incompatible in scanned TUs")

    return ScanResult(
        classes=classes,
        tu_sources=sorted(tu_sources),
        transitive_deps=sorted(transitive_deps),
        clang_version=get_clang_version_string(cindex),
        diagnostics=all_diags,
        enums=enums,
    )
