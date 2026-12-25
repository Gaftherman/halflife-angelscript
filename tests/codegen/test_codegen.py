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

        # Stage 10 parity checks against Valve headers and generated adapters
        import re

        progdefs_txt = (root / "engine/progdefs.h").read_text(encoding="utf-8", errors="ignore")
        ev_body = re.search(r"typedef struct entvars_s\s*\{(.*?)\}\s*entvars_t;", progdefs_txt, re.S).group(1)
        ev_hdr_fields = set(
            re.findall(r"^\s*(?:string_t|vec3_t|float|int|byte|edict_t)\s+\*?(\w+)(?:\[\d+\])?\s*;", ev_body, re.M)
        )
        gv_body = re.search(r"typedef struct\s*\{(.*?)\}\s*globalvars_t;", progdefs_txt, re.S).group(1)
        gv_hdr_fields = set(
            re.findall(r"^\s*(?:const\s+char|void|string_t|vec3_t|float|int|edict_t)\s+\*?(\w+)\s*;", gv_body, re.M)
        )
        def_prog = (root / "scripting/hl1/hl1_progdefs_fields.def").read_text(encoding="utf-8")
        ev_def_fields = set(re.findall(r"^HL_ENTVARS_\w+\(\s*\w+\s*,\s*(\w+)", def_prog, re.M))
        gv_def_fields = set(re.findall(r"^HL_GLOBALVARS_\w+\(\s*\w+\s*,\s*(\w+)", def_prog, re.M))
        if ev_hdr_fields != ev_def_fields or len(ev_def_fields) != 123:
            print(
                f"[10-cg] FAIL entvars_t parity: hdr={len(ev_hdr_fields)} def={len(ev_def_fields)} "
                f"missing={ev_hdr_fields - ev_def_fields} extra={ev_def_fields - ev_hdr_fields}",
                file=sys.stderr,
            )
            return 1
        expected_gv = gv_hdr_fields - {"pStringBase", "pSaveData"}
        if expected_gv != gv_def_fields or len(gv_hdr_fields) != 31 or len(gv_def_fields) != 29:
            print(
                f"[10-cg] FAIL globalvars_t parity: hdr={len(gv_hdr_fields)} def={len(gv_def_fields)} "
                f"missing={expected_gv - gv_def_fields} extra={gv_def_fields - expected_gv}",
                file=sys.stderr,
            )
            return 1

        ev_ro_match = re.findall(r"^HL_ENTVARS_EDICT_RO\(\s*(\w+)\s*,\s*(\w+)\s*\)", def_prog, re.M)
        if ev_ro_match != [("PContainingEntity", "pContainingEntity")]:
            print(f"[10-cg] FAIL pContainingEntity must be HL_ENTVARS_EDICT_RO, got {ev_ro_match}", file=sys.stderr)
            return 1

        skill_txt = (root / "dlls/skill.h").read_text(encoding="utf-8", errors="ignore")
        sk_body = re.search(r"struct skilldata_t\s*\{(.*?)\};", skill_txt, re.S).group(1)
        sk_hdr_order = re.findall(r"^\s*(int|float)\s+(\w+)\s*;", sk_body, re.M)
        def_skill = (root / "scripting/hl1/hl1_skill_fields.def").read_text(encoding="utf-8")
        sk_def_order = [
            ("int" if kind == "INT" else "float", name)
            for kind, name in re.findall(r"^HL_SKILL_(INT|FLOAT)\(\s*(\w+)\s*,", def_skill, re.M)
        ]
        if sk_hdr_order != sk_def_order or len(sk_def_order) != 85:
            print(
                f"[10-cg] FAIL skilldata_t ordered/typed parity: hdr={len(sk_hdr_order)} def={len(sk_def_order)}",
                file=sys.stderr,
            )
            return 1

        player_txt = (root / "dlls/player.cpp").read_text(encoding="utf-8", errors="ignore")
        gmsg_hdr = set(re.findall(r"^int\s+(gmsg\w+)\s*=\s*0;", player_txt, re.M))
        def_gmsg = (root / "scripting/hl1/hl1_usermsgs.def").read_text(encoding="utf-8")
        gmsg_def_pairs = re.findall(r'^HL_USERMSG\(\s*(gmsg\w+)\s*,\s*"([^"]*)"\s*\)', def_gmsg, re.M)
        gmsg_def = {sym for sym, _ in gmsg_def_pairs}
        if gmsg_hdr != gmsg_def or len(gmsg_def) != 37:
            print(
                f"[10-cg] FAIL gmsg parity: hdr={len(gmsg_hdr)} def={len(gmsg_def)} "
                f"missing={gmsg_hdr - gmsg_def} extra={gmsg_def - gmsg_hdr}",
                file=sys.stderr,
            )
            return 1
        static_wire_hdr = dict(
            re.findall(r'^\s*(gmsg\w+)\s*=\s*REG_USER_MSG\(\s*"([^"]+)"', player_txt, re.M)
        )
        static_wire_def = {sym: wire for sym, wire in gmsg_def_pairs if wire}
        for sym, wire in static_wire_def.items():
            if static_wire_hdr.get(sym) != wire:
                print(
                    f"[10-cg] FAIL gmsg wire name mismatch for {sym}: hdr={static_wire_hdr.get(sym)!r} def={wire!r}",
                    file=sys.stderr,
                )
                return 1
        # gmsgLogo is registered lazily inside player.cpp; gmsgSetCurWeap has no REG_USER_MSG call
        missing_wire = set(static_wire_hdr.keys()) - set(static_wire_def.keys()) - {"gmsgLogo"}
        if missing_wire:
            print(f"[10-cg] FAIL missing static gmsg wire names: {missing_wire}", file=sys.stderr)
            return 1

        def_slots = (root / "scripting/hl1/hl1_virtual_slots.def").read_text(encoding="utf-8")
        slot_names = re.findall(r'^HL_VIRTUAL_SLOT\(\s*(\w+)\s*,\s*"([^"]+)"\s*\)', def_slots, re.M)
        if len(slot_names) < 53 or len(slot_names) != len({n for n, _ in slot_names}):
            print(f"[10-cg] FAIL hl1_virtual_slots.def count/duplication error: {len(slot_names)}", file=sys.stderr)
            return 1

        adapters1 = (out1 / "cpp/scripted_adapters_gen.h").read_text(encoding="utf-8")
        adapters2 = (out2 / "cpp/scripted_adapters_gen.h").read_text(encoding="utf-8")
        if adapters1 != adapters2:
            print("[10-cg] FAIL scripted_adapters_gen.h is not deterministic", file=sys.stderr)
            return 1
        for req_cls in (
            "class CScriptedWeapon : public CBasePlayerWeapon",
            "class CScriptedAmmo : public CBasePlayerAmmo",
            "class CScriptedItem : public CItem",
            "class CScriptedTalkMonster : public CTalkMonster",
            "class CScriptedFlyingMonster : public CFlyingMonster",
            "class CScriptedGrenade : public CGrenade",
            "class CScriptedSquadMonster : public CSquadMonster",
            "class CScriptedMonster : public CBaseMonster",
            "class CScriptedToggle : public CBaseToggle",
            "class CScriptedAnimating : public CBaseAnimating",
            "class CScriptedEntity : public CBaseEntity",
            "kGeneratedReplacementDenylist",
            "TrySpawnScriptedEntityTrampoline",
        ):
            if req_cls not in adapters1:
                print(f"[10-cg] FAIL scripted_adapters_gen.h missing {req_cls}", file=sys.stderr)
                return 1
        print("[10-cg] single-source-parity-and-generated-adapters: PASS")

    print("[6A-cg] ALL PASS")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
