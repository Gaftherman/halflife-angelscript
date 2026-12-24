#!/usr/bin/env python3
import argparse
import hashlib
import json
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path


def sha256_file(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def run_codegen(args_list):
    return subprocess.run(args_list, capture_output=True, text=True, check=False)


def main() -> int:
    parser = argparse.ArgumentParser(description="Stage 3 Case 3C codegen tests")
    parser.add_argument("--tool", required=True)
    parser.add_argument("--manifest", required=True)
    parser.add_argument("--compile-commands", required=True)
    parser.add_argument("--source-root", required=True)
    parser.add_argument("--target-abi", required=True)
    args = parser.parse_args()

    py = sys.executable
    tool = Path(args.tool).resolve()
    manifest = Path(args.manifest).resolve()
    cc = Path(args.compile_commands).resolve()
    root = Path(args.source_root).resolve()
    abi = args.target_abi

    base_cmd = [
        py,
        str(tool),
        "--manifest",
        str(manifest),
        "--compile-commands",
        str(cc),
        "--source-root",
        str(root),
        "--target-abi",
        abi,
    ]

    with tempfile.TemporaryDirectory(prefix="hl_stage3_3c_") as tmp_str:
        tmp = Path(tmp_str)
        out1 = tmp / "clean1"
        out2 = tmp / "clean2"
        dep1 = tmp / "clean1.d"

        r1 = run_codegen(base_cmd + ["--output-dir", str(out1), "--depfile", str(dep1)])
        if r1.returncode != 0:
            print(f"[3C] FAIL clean1:\n{r1.stdout}\n{r1.stderr}", file=sys.stderr)
            return 1

        r2 = run_codegen(base_cmd + ["--output-dir", str(out2)])
        if r2.returncode != 0:
            print(f"[3C] FAIL clean2:\n{r2.stdout}\n{r2.stderr}", file=sys.stderr)
            return 1

        for rel in (
            "dlls/zombie.cpp",
            "cpp/stage3_dispatch_gen.h",
            "cpp/stage3_dispatch_gen.cpp",
            "cpp/stage5_fields_gen.h",
            "cpp/stage5_fields_gen.cpp",
            "scripts/hl_generated_base.as",
            "scripts/hl_generated_extern.as",
            "metadata.json",
        ):
            p1 = out1 / rel
            p2 = out2 / rel
            if not p1.is_file() or not p2.is_file():
                print(f"[3C] FAIL missing output {rel}", file=sys.stderr)
                return 1
            if sha256_file(p1) != sha256_file(p2):
                print(f"[3C] FAIL non-deterministic output: {rel}", file=sys.stderr)
                return 1

        meta = json.loads((out1 / "metadata.json").read_text(encoding="utf-8"))
        if not dep1.is_file() or "basemonster.h" not in dep1.read_text(encoding="utf-8"):
            print("[3C] FAIL depfile missing transitive header basemonster.h", file=sys.stderr)
            return 1
        if meta["transitive_dependency_count"] < 5:
            print("[3C] FAIL suspiciously low transitive_dependency_count", file=sys.stderr)
            return 1
        if "\\" in meta["hook"]["source_file"]:
            print("[3C] FAIL non-POSIX path in metadata.json", file=sys.stderr)
            return 1
        if meta["schema_version"] != 2:
            print(f"[3C] FAIL expected schema_version=2, got {meta['schema_version']}", file=sys.stderr)
            return 1
        field_ids = {f["id"] for f in meta.get("fields", [])}
        if "CBaseMonster_m_afConditions" not in field_ids or "CZombie_m_flNextFlinch" not in field_ids:
            print("[3C] FAIL missing required private/subclass fields in metadata.json", file=sys.stderr)
            return 1
        priv_entries = [f for f in meta["fields"] if f["id"] == "CBaseMonster_m_afConditions"]
        if not priv_entries or priv_entries[0]["access"] != "private":
            print("[3C] FAIL CBaseMonster::m_afConditions access specifier is not private", file=sys.stderr)
            return 1
        print("[3C] clean-determinism-and-depfile: PASS")

        zombie_out = out1 / "dlls/zombie.cpp"
        mtime_before = zombie_out.stat().st_mtime_ns
        r_inc = run_codegen(base_cmd + ["--output-dir", str(out1)])
        if r_inc.returncode != 0:
            print(f"[3C] FAIL incremental:\n{r_inc.stdout}\n{r_inc.stderr}", file=sys.stderr)
            return 1
        if zombie_out.stat().st_mtime_ns != mtime_before:
            print("[3C] FAIL incremental rewrote unchanged zombie.cpp", file=sys.stderr)
            return 1
        print("[3C] incremental-write-if-changed: PASS")

        orig_zombie = (root / "dlls/zombie.cpp").read_text(encoding="utf-8")

        bad_sig = tmp / "zombie_bad_sig.cpp"
        bad_sig.write_text(
            orig_zombie.replace("float flDamage, int bitsDamageType", "double flDamage, int bitsDamageType"),
            encoding="utf-8",
        )
        r_sig = run_codegen(base_cmd + ["--check-only", "--override-source", f"dlls/zombie.cpp={bad_sig}"])
        if r_sig.returncode == 0 or "Signature mismatch" not in (r_sig.stdout + r_sig.stderr):
            print(f"[3C] FAIL bad signature did not reject properly:\n{r_sig.stdout}\n{r_sig.stderr}", file=sys.stderr)
            return 1
        print("[3C] negative-signature-change: PASS")

        deleted = tmp / "zombie_deleted.cpp"
        deleted.write_text(
            orig_zombie.replace("int CZombie :: TakeDamage(", "int CZombie :: TakeDamageRemoved("),
            encoding="utf-8",
        )
        r_del = run_codegen(base_cmd + ["--check-only", "--override-source", f"dlls/zombie.cpp={deleted}"])
        if r_del.returncode == 0 or "found 0" not in (r_del.stdout + r_del.stderr):
            print(f"[3C] FAIL deleted method did not reject properly:\n{r_del.stdout}\n{r_del.stderr}", file=sys.stderr)
            return 1
        print("[3C] negative-method-deletion: PASS")

        ambig = tmp / "zombie_ambig.cpp"
        ambig_src = orig_zombie.replace(
            "int TakeDamage( entvars_t *pevInflictor, entvars_t *pevAttacker, float flDamage, int bitsDamageType );",
            "int TakeDamage( entvars_t *pevInflictor, entvars_t *pevAttacker, float flDamage, int bitsDamageType );\n\tint TakeDamage( entvars_t *pevInflictor, entvars_t *pevAttacker, float flDamage );",
        ) + "\nint CZombie::TakeDamage(entvars_t *a, entvars_t *b, float c) { return 0; }\n"
        ambig.write_text(ambig_src, encoding="utf-8")
        r_amb = run_codegen(base_cmd + ["--check-only", "--override-source", f"dlls/zombie.cpp={ambig}"])
        if r_amb.returncode == 0 or "found 2" not in (r_amb.stdout + r_amb.stderr):
            print(f"[3C] FAIL ambiguous overload did not reject properly:\n{r_amb.stdout}\n{r_amb.stderr}", file=sys.stderr)
            return 1
        print("[3C] negative-ambiguous-overload: PASS")

        reloc = tmp / "zombie_reloc.cpp"
        reloc.write_text("\n\n\n\n\n" + orig_zombie, encoding="utf-8")
        reloc_out = tmp / "reloc_out"
        r_rel = run_codegen(base_cmd + ["--output-dir", str(reloc_out), "--override-source", f"dlls/zombie.cpp={reloc}"])
        if r_rel.returncode != 0:
            print(f"[3C] FAIL relocation:\n{r_rel.stdout}\n{r_rel.stderr}", file=sys.stderr)
            return 1
        rel_meta = json.loads((reloc_out / "metadata.json").read_text(encoding="utf-8"))
        if rel_meta["hook"]["definition_line"] != meta["hook"]["definition_line"] + 5:
            print(
                f"[3C] FAIL relocation line mismatch: {rel_meta['hook']['definition_line']} != {meta['hook']['definition_line'] + 5}",
                file=sys.stderr,
            )
            return 1
        print("[3C] relocation-line-tracking: PASS")

        git_bin = shutil.which("git")
        if git_bin and (root / ".git").exists():
            prot = ["dlls/zombie.cpp", "dlls/cbase.h", "dlls/basemonster.h", "dlls/weapons.h"]
            gr = subprocess.run(
                [git_bin, "-c", f"safe.directory={root.as_posix()}", "-C", str(root), "diff", "--ignore-cr-at-eol", "--quiet", "--"] + prot,
                capture_output=True,
                text=True,
                check=False,
            )
            if gr.returncode == 1:
                names = subprocess.run(
                    [git_bin, "-c", f"safe.directory={root.as_posix()}", "-C", str(root), "diff", "--ignore-cr-at-eol", "--name-only", "--"] + prot,
                    capture_output=True,
                    text=True,
                    check=False,
                )
                print(f"[3C] FAIL protected Valve file modified: {names.stdout.strip()}", file=sys.stderr)
                return 1
            print("[3C] protected-valve-files-clean: PASS")

    print("[3C] ALL PASS")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
