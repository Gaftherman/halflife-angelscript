#!/usr/bin/env python3
import argparse
import hashlib
import json
import subprocess
import sys
import tempfile
from pathlib import Path


def sha256_file(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def run_codegen(args_list):
    return subprocess.run(args_list, capture_output=True, text=True, check=False)


def main() -> int:
    parser = argparse.ArgumentParser(description="Stage 6A generic Clang AST reflection tests")
    parser.add_argument("--tool", required=True)
    parser.add_argument("--types-config", required=True)
    parser.add_argument("--compile-commands", required=True)
    parser.add_argument("--source-root", required=True)
    parser.add_argument("--target-abi", required=True)
    args = parser.parse_args()

    py = sys.executable
    tool = Path(args.tool).resolve()
    types_cfg = Path(args.types_config).resolve()
    cc = Path(args.compile_commands).resolve()
    root = Path(args.source_root).resolve()
    abi = args.target_abi

    base_cmd = [
        py,
        str(tool),
        "--types-config",
        str(types_cfg),
        "--compile-commands",
        str(cc),
        "--source-root",
        str(root),
        "--target-abi",
        abi,
    ]

    with tempfile.TemporaryDirectory(prefix="hl_stage6a_cg_") as tmp_str:
        tmp = Path(tmp_str)
        out1 = tmp / "clean1"
        out2 = tmp / "clean2"
        dep1 = tmp / "clean1.d"

        r1 = run_codegen(base_cmd + ["--output-dir", str(out1), "--depfile", str(dep1)])
        if r1.returncode != 0:
            print(f"[6A-cg] FAIL clean1:\n{r1.stdout}\n{r1.stderr}", file=sys.stderr)
            return 1

        r2 = run_codegen(base_cmd + ["--output-dir", str(out2)])
        if r2.returncode != 0:
            print(f"[6A-cg] FAIL clean2:\n{r2.stdout}\n{r2.stderr}", file=sys.stderr)
            return 1

        expected_outputs = (
            "dlls/zombie.cpp",
            "dlls/hgrunt.cpp",
            "cpp/stage3_dispatch_gen.h",
            "cpp/stage3_dispatch_gen.cpp",
            "cpp/stage5_fields_gen.h",
            "cpp/stage5_fields_gen.cpp",
            "cpp/as_hooks_gen.h",
            "cpp/as_hooks_gen.cpp",
            "scripts/hl_generated_base.as",
            "scripts/hl_generated_extern.as",
            "metadata.json",
        )
        for rel in expected_outputs:
            p1 = out1 / rel
            p2 = out2 / rel
            if not p1.is_file() or not p2.is_file():
                print(f"[6A-cg] FAIL missing output {rel}", file=sys.stderr)
                return 1
            if sha256_file(p1) != sha256_file(p2):
                print(f"[6A-cg] FAIL non-deterministic output: {rel}", file=sys.stderr)
                return 1

        meta = json.loads((out1 / "metadata.json").read_text(encoding="utf-8"))
        if meta["schema_version"] != 3:
            print(f"[6A-cg] FAIL expected schema_version=3, got {meta['schema_version']}", file=sys.stderr)
            return 1
        dep_txt = dep1.read_text(encoding="utf-8")
        if "basemonster.h" not in dep_txt or "squadmonster.h" not in dep_txt:
            print("[6A-cg] FAIL depfile missing transitive headers", file=sys.stderr)
            return 1
        if "\\" in meta["hook"]["source_file"]:
            print("[6A-cg] FAIL non-POSIX path in metadata.json", file=sys.stderr)
            return 1

        cls_names = {c["name"] for c in meta["classes"]}
        for required_cls in (
            "CBaseEntity",
            "CBaseDelay",
            "CBaseAnimating",
            "CBaseToggle",
            "CBaseMonster",
            "CSquadMonster",
            "CBasePlayerItem",
            "CBasePlayerWeapon",
            "CZombie",
            "CHGrunt",
        ):
            if required_cls not in cls_names:
                print(f"[6A-cg] FAIL missing annotated class {required_cls}", file=sys.stderr)
                return 1

        field_ids = {f["id"] for f in meta["fields"]}
        for req_field in (
            "CBaseMonster_m_afConditions",
            "CZombie_m_flNextFlinch",
            "CSquadMonster_m_iMySlot",
            "CHGrunt_m_cClipSize",
        ):
            if req_field not in field_ids:
                print(f"[6A-cg] FAIL missing field {req_field}", file=sys.stderr)
                return 1

        priv_entries = [f for f in meta["fields"] if f["id"] == "CBaseMonster_m_afConditions"]
        if not priv_entries or priv_entries[0]["access"] != "private":
            print("[6A-cg] FAIL CBaseMonster::m_afConditions access != private", file=sys.stderr)
            return 1

        hook_qnames = {h["qualified_name"] for h in meta["hooks"]}
        for req_hook in ("CZombie::TakeDamage", "CHGrunt::TakeDamage", "CHGrunt::Classify", "CHGrunt::Spawn"):
            if req_hook not in hook_qnames:
                print(f"[6A-cg] FAIL missing auto-discovered hook {req_hook}", file=sys.stderr)
                return 1

        util_h = (root / "dlls/util.h").read_text(encoding="utf-8", errors="ignore")
        if "HL_Script_TrySpawnEntity(#mapClassName, pev)" not in util_h:
            print("[6A-cg] FAIL missing universal LINK_ENTITY_TO_CLASS hook in dlls/util.h", file=sys.stderr)
            return 1
        hgrunt_out = (out1 / "dlls/hgrunt.cpp").read_text(encoding="utf-8", errors="ignore")
        if "LINK_ENTITY_TO_CLASS( monster_human_grunt, CHGrunt )" not in hgrunt_out and "LINK_ENTITY_TO_CLASS(monster_human_grunt, CHGrunt)" not in hgrunt_out:
            print("[6A-cg] FAIL missing original LINK_ENTITY_TO_CLASS in hgrunt.cpp", file=sys.stderr)
            return 1
        print("[6A-cg] multi-tu-determinism-and-reflection: PASS")

        zombie_out = out1 / "dlls/zombie.cpp"
        mtime_before = zombie_out.stat().st_mtime_ns
        r_inc = run_codegen(base_cmd + ["--output-dir", str(out1)])
        if r_inc.returncode != 0 or zombie_out.stat().st_mtime_ns != mtime_before:
            print("[6A-cg] FAIL incremental write_if_changed rewrote unchanged output", file=sys.stderr)
            return 1
        print("[6A-cg] incremental-write-if-changed: PASS")

        orig_zombie = (root / "dlls/zombie.cpp").read_text(encoding="utf-8")
        deleted = tmp / "zombie_deleted.cpp"
        deleted.write_text(
            orig_zombie.replace("int CZombie :: TakeDamage(", "int CZombie :: TakeDamageRemoved("),
            encoding="utf-8",
        )
        r_del = run_codegen(base_cmd + ["--preflight-only", "--override-source", f"dlls/zombie.cpp={deleted}"])
        if r_del.returncode == 0 or "not found" not in (r_del.stdout + r_del.stderr):
            print(f"[6A-cg] FAIL deleted hook was not rejected:\n{r_del.stdout}\n{r_del.stderr}", file=sys.stderr)
            return 1
        print("[6A-cg] negative-missing-hook: PASS")

        ambig = tmp / "zombie_ambig.cpp"
        ambig_src = orig_zombie.replace(
            "int TakeDamage( entvars_t *pevInflictor, entvars_t *pevAttacker, float flDamage, int bitsDamageType );",
            "int TakeDamage( entvars_t *pevInflictor, entvars_t *pevAttacker, float flDamage, int bitsDamageType );\n\tint TakeDamage( entvars_t *pevInflictor, entvars_t *pevAttacker, float flDamage );",
        ) + "\nint CZombie::TakeDamage(entvars_t *a, entvars_t *b, float c) { return 0; }\n"
        ambig.write_text(ambig_src, encoding="utf-8")
        r_amb = run_codegen(base_cmd + ["--preflight-only", "--override-source", f"dlls/zombie.cpp={ambig}"])
        if r_amb.returncode == 0 or "Ambiguous" not in (r_amb.stdout + r_amb.stderr):
            print(f"[6A-cg] FAIL ambiguous hook was not rejected:\n{r_amb.stdout}\n{r_amb.stderr}", file=sys.stderr)
            return 1
        print("[6A-cg] negative-ambiguous-hook: PASS")

    print("[6A-cg] ALL PASS")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
