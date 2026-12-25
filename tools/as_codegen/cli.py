#!/usr/bin/env python3
import argparse
import hashlib
import json
import sys
from pathlib import Path
from typing import Dict, List

if __package__ in (None, ""):
    sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

from as_codegen.ast_scanner import FieldInfo, load_libclang, scan_compile_commands
from as_codegen.emit_adapters import emit_adapters_header
from as_codegen.emit_as import _order_classes, emit_angelscript
from as_codegen.emit_cpp import emit_fields_cpp, emit_hooks_cpp
from as_codegen.instrument_tu import instrument_tu_source
from as_codegen.type_mapper import TypeMapper


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def sha256_file(path: Path) -> str:
    return sha256_bytes(path.read_bytes())


def write_if_changed(path: Path, content: str) -> bool:
    data = content.replace("\r\n", "\n").encode("utf-8")
    if path.is_file() and path.read_bytes() == data:
        return False
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    return True


def main() -> int:
    parser = argparse.ArgumentParser(description="Game-agnostic Clang 18 AST reflection code generator")
    parser.add_argument("--types-config", required=True)
    parser.add_argument("--compile-commands", required=True)
    parser.add_argument("--source-root", required=True)
    parser.add_argument("--output-dir", default="")
    parser.add_argument("--target-abi", required=True, choices=["win32_msvc", "linux_gcc_x86"])
    parser.add_argument("--depfile", default="")
    parser.add_argument("--libclang", default="")
    parser.add_argument("--override-source", action="append", default=[])
    parser.add_argument("--preflight-only", action="store_true")
    args = parser.parse_args()

    types_path = Path(args.types_config).resolve()
    cc_path = Path(args.compile_commands).resolve()
    source_root = Path(args.source_root).resolve()
    types_config = json.loads(types_path.read_text(encoding="utf-8"))
    config_sha = sha256_file(types_path)

    override_sources: Dict[str, Path] = {}
    for item in args.override_source:
        if "=" not in item:
            raise SystemExit(f"ERROR: Invalid --override-source '{item}', expected rel=path")
        k, v = item.split("=", 1)
        override_sources[k.replace("\\", "/").strip()] = Path(v.strip()).resolve()

    cindex = load_libclang(args.libclang or None)
    mapper = TypeMapper(types_config)
    scan = scan_compile_commands(
        cindex, cc_path, source_root, args.target_abi, types_config, mapper, override_sources or None
    )

    if not scan.classes:
        raise SystemExit("ERROR: No AS_CLASS/AS_ENTITY annotated classes discovered in compile_commands.json")

    ordered = _order_classes(scan.classes, types_config.get("class_id_order", []))
    all_fields: List[FieldInfo] = []
    field_ids: Dict[str, int] = {}
    for cinfo in ordered:
        for f in cinfo.fields:
            field_ids[f.field_id] = len(all_fields)
            all_fields.append(f)

    hook_id_map: Dict[str, int] = {}
    hook_meta: List[Dict] = []
    for cinfo in ordered:
        for hm in sorted(cinfo.hook_methods, key=lambda m: m.hook_id):
            hook_id_map[hm.hook_id] = len(hook_meta)
            hook_meta.append(
                {
                    "id": hook_id_map[hm.hook_id],
                    "hook_id": hm.hook_id,
                    "qualified_name": hm.qualified_name,
                    "class_name": hm.class_name,
                    "method_name": hm.name,
                    "calling_convention": hm.calling_convention,
                    "canonical_return": hm.canonical_return,
                    "canonical_params": [p.canonical_type for p in hm.params],
                    "source_file": hm.source_file,
                }
            )

    if args.preflight_only:
        print(
            json.dumps(
                {
                    "schema_version": types_config.get("schema_version", 3),
                    "target_abi": args.target_abi,
                    "clang_version": scan.clang_version,
                    "classes": [c.name for c in ordered],
                    "field_count": len(all_fields),
                    "hook_count": len(hook_meta),
                },
                indent=2,
            )
        )
        return 0

    if not args.output_dir:
        raise SystemExit("ERROR: --output-dir is required unless --preflight-only is set")

    constants_file = str(types_config.get("constants_file", "")).strip()
    constants_text = ""
    constants_path = None
    if constants_file:
        constants_path = (source_root / constants_file).resolve()
        if not constants_path.is_file():
            raise SystemExit(f"ERROR: Configured constants_file not found: {constants_path}")
        constants_text = constants_path.read_text(encoding="utf-8")

    out_dir = Path(args.output_dir).resolve()
    as_base, as_extern = emit_angelscript(scan, types_config, all_fields, field_ids, constants_text)
    fields_h, fields_cpp, tu_footers = emit_fields_cpp(scan, types_config, all_fields, field_ids)
    hooks_h, hooks_cpp, dispatch_h, dispatch_cpp = emit_hooks_cpp(scan, types_config, config_sha, args.target_abi)
    adapters_h = emit_adapters_header(types_config)

    outputs: List[Path] = []
    for rel_path, content in (
        ("scripts/hl_generated_base.as", as_base),
        ("scripts/hl_generated_extern.as", as_extern),
        ("cpp/stage5_fields_gen.h", fields_h),
        ("cpp/stage5_fields_gen.cpp", fields_cpp),
        ("cpp/as_hooks_gen.h", hooks_h),
        ("cpp/as_hooks_gen.cpp", hooks_cpp),
        ("cpp/stage3_dispatch_gen.h", dispatch_h),
        ("cpp/stage3_dispatch_gen.cpp", dispatch_cpp),
        ("cpp/scripted_adapters_gen.h", adapters_h),
    ):
        target = out_dir / rel_path
        write_if_changed(target, content)
        outputs.append(target)

    tu_to_classes: Dict[str, List] = {}
    for cinfo in ordered:
        if cinfo.source_kind == "tu":
            tu_to_classes.setdefault(cinfo.source_file, []).append(cinfo)
        if cinfo.factory_source and cinfo.factory_source != cinfo.source_file:
            tu_to_classes.setdefault(cinfo.factory_source, []).append(cinfo)

    for rel_tu, cinfos in sorted(tu_to_classes.items()):
        src_path = override_sources[rel_tu] if rel_tu in override_sources else (source_root / rel_tu)
        raw_bytes = src_path.read_bytes()
        inst = instrument_tu_source(
            raw_bytes,
            rel_tu,
            cinfos,
            hook_id_map,
            types_config,
            tu_footers.get(rel_tu, ""),
        )
        target = out_dir / rel_tu
        write_if_changed(target, inst)
        outputs.append(target)

    pilot_qname = types_config.get("compat_pilot_hook", "")
    pilot_entry = next((h for h in hook_meta if h["qualified_name"] == pilot_qname), hook_meta[0] if hook_meta else {})

    meta = {
        "schema_version": types_config.get("schema_version", 3),
        "types_config_sha256": config_sha,
        "target_abi": args.target_abi,
        "clang_version": scan.clang_version,
        "tu_sources": scan.tu_sources,
        "transitive_dependency_count": len(scan.transitive_deps),
        "classes": [
            {
                "name": c.name,
                "base_class": c.base_class,
                "kind": c.annotation.kind,
                "entity_name": c.annotation.entity_name,
                "replaceable": c.annotation.replaceable,
                "source_kind": c.source_kind,
                "source_file": c.source_file,
                "field_count": len(c.fields),
                "hook_count": len(c.hook_methods),
            }
            for c in ordered
        ],
        "hook": {
            "qualified_name": pilot_entry.get("qualified_name", ""),
            "source_file": pilot_entry.get("source_file", ""),
            "calling_convention": pilot_entry.get("calling_convention", ""),
        },
        "hooks": hook_meta,
        "enums": [
            {
                "name": e.name,
                "source_file": e.source_file,
                "count": len(e.values),
            }
            for e in sorted(scan.enums.values(), key=lambda x: x.name)
        ],
        "fields": [
            {
                "id": f.field_id,
                "class_name": f.class_name,
                "name": f.name,
                "access": f.access,
                "as_type": f.mapped.as_type,
                "source_kind": f.source_kind,
                "is_const": f.is_const,
            }
            for f in all_fields
        ],
    }
    meta_path = out_dir / "metadata.json"
    write_if_changed(meta_path, json.dumps(meta, indent=2) + "\n")
    outputs.append(meta_path)

    if args.depfile:
        dep_path = Path(args.depfile).resolve()
        dep_targets = " ".join(p.as_posix().replace(" ", "\\ ") for p in outputs)
        deps = [types_path.as_posix()] + [(source_root / r).as_posix() for r in scan.transitive_deps]
        if constants_path is not None:
            deps.append(constants_path.as_posix())
        dep_str = " ".join(d.replace(" ", "\\ ") for d in sorted(set(deps)))
        write_if_changed(dep_path, f"{dep_targets}: {dep_str}\n")

    print(
        f"[as_codegen] abi={args.target_abi} classes={len(ordered)} fields={len(all_fields)} "
        f"hooks={len(hook_meta)} tus={len(tu_to_classes)} deps={len(scan.transitive_deps)}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
