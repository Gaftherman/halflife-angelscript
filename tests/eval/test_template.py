#!/usr/bin/env python3
import hashlib
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PACKAGER = ROOT / "tools" / "package_mod.py"
TEMPLATE = ROOT / "templates" / "hl1-as-mod"
MOD_DIR = ROOT / "mod" / "half-life-angelscript"


def run(args: list[str]) -> subprocess.CompletedProcess:
    return subprocess.run([sys.executable, str(PACKAGER), *args], capture_output=True, text=True)


def sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main() -> int:
    with tempfile.TemporaryDirectory(prefix="hl_as_mod_test_") as td:
        tmp = Path(td)

        r = run(["--source", str(TEMPLATE)])
        assert r.returncode == 0, f"template validation failed: {r.stderr}"
        r = run(["--source", str(MOD_DIR)])
        assert r.returncode == 0, f"mod validation failed: {r.stderr}"

        bad = tmp / "bad_mod"
        shutil.copytree(TEMPLATE, bad)
        (bad / "maps").mkdir()
        (bad / "maps" / "forbidden.bsp").write_bytes(b"valve")
        r = run(["--source", str(bad)])
        assert r.returncode != 0, "packager must reject .bsp assets"

        zip1 = tmp / "a.zip"
        zip2 = tmp / "b.zip"
        r1 = run(["--source", str(MOD_DIR), "--out", str(zip1)])
        r2 = run(["--source", str(MOD_DIR), "--out", str(zip2)])
        assert r1.returncode == 0 and r2.returncode == 0, f"zip failed: {r1.stderr} {r2.stderr}"
        assert sha256(zip1) == sha256(zip2), "zip packaging must be deterministic"

        tar1 = tmp / "a.tar.gz"
        tar2 = tmp / "b.tar.gz"
        r1 = run(["--source", str(MOD_DIR), "--out", str(tar1)])
        r2 = run(["--source", str(MOD_DIR), "--out", str(tar2)])
        assert r1.returncode == 0 and r2.returncode == 0, f"tar.gz failed: {r1.stderr} {r2.stderr}"
        assert sha256(tar1) == sha256(tar2), "tar.gz packaging must be deterministic"

        install = tmp / "game" / "half-life-angelscript"
        backup = tmp / "backup"
        install.mkdir(parents=True)
        (install / "marker.txt").write_text("old", encoding="utf-8")
        r = run(["--source", str(MOD_DIR), "--install", str(install), "--backup", str(backup), "--verify-install"])
        assert r.returncode == 0, f"install+verify failed: {r.stderr}"

        (install / "mod.json").write_text("tampered", encoding="utf-8")
        r = run(["--install", str(install), "--verify-install"])
        assert r.returncode != 0, "verify must fail on tampered file"

        r = run(["--rollback", str(install), "--backup", str(backup)])
        assert r.returncode == 0, f"rollback failed: {r.stderr}"
        assert (install / "marker.txt").read_text(encoding="utf-8") == "old", "rollback restored marker"

        valve = tmp / "valve"
        r = run(["--source", str(MOD_DIR), "--install", str(valve)])
        assert r.returncode != 0, "packager must refuse installing over valve/"

        valve_sub = tmp / "valve" / "cl_dlls"
        r = run(["--source", str(MOD_DIR), "--install", str(valve_sub)])
        assert r.returncode != 0, "packager must refuse installing under valve/"

        overlap_dest = tmp / "overlap"
        overlap_bak = overlap_dest / "bak"
        r = run(["--source", str(MOD_DIR), "--install", str(overlap_dest), "--backup", str(overlap_bak)])
        assert r.returncode != 0, "packager must refuse overlapping install/backup"

        trav = tmp / "trav_mod"
        shutil.copytree(TEMPLATE, trav)
        mj = trav / "mod.json"
        mj.write_text(mj.read_text(encoding="utf-8").replace("scripts/plugins.cfg", "../escape.cfg"), encoding="utf-8")
        r = run(["--source", str(trav)])
        assert r.returncode != 0, "packager must reject traversal in mod.json"

        import zipfile
        with zipfile.ZipFile(zip1, "r") as zf:
            assert all(info.create_system == 3 for info in zf.infolist()), "zip create_system must be normalized to 3"

        import os
        bad_aot = run([
            "--source", str(MOD_DIR),
            "--build-aot",
            "--build-dir", str(tmp),
            "--aot-extra-server", "../escape.as",
        ])
        assert bad_aot.returncode != 0, "packager must reject --aot-extra-server traversal"

        aot_build_dir = os.environ.get("HL_PACKAGE_TEST_BUILD_DIR", "")
        if aot_build_dir:
            aot_zip = tmp / "with_aot.zip"
            aot_install = tmp / "aot_game" / "half-life-angelscript"
            aot_backup = tmp / "aot_backup"
            aot_install.mkdir(parents=True)
            (aot_install / "old.txt").write_text("prev", encoding="utf-8")
            ra = run([
                "--source", str(MOD_DIR),
                "--build-aot",
                "--build-dir", aot_build_dir,
                "--out", str(aot_zip),
                "--install", str(aot_install),
                "--backup", str(aot_backup),
                "--verify-install",
            ])
            assert ra.returncode == 0, f"--build-aot failed: {ra.stdout}\n{ra.stderr}"
            import json
            with zipfile.ZipFile(aot_zip, "r") as zf:
                names = zf.namelist()
                assert any(n.startswith("scripts/aot/") and (n.endswith(".aot.dll") or n.endswith(".aot.so")) for n in names), f"missing server AOT in {names}"
                assert any(n.startswith("scripts/client/aot/") and (n.endswith(".aot.dll") or n.endswith(".aot.so")) for n in names), f"missing client AOT in {names}"
                manifest = json.loads(zf.read("install-manifest.json").decode("utf-8"))
                mpaths = [e["path"] for e in manifest.get("files", [])]
                assert any(p.startswith("scripts/aot/") for p in mpaths), "install-manifest.json missing server AOT"
                assert any(p.startswith("scripts/client/aot/") for p in mpaths), "install-manifest.json missing client AOT"
            rr = run(["--rollback", str(aot_install), "--backup", str(aot_backup)])
            assert rr.returncode == 0 and (aot_install / "old.txt").read_text(encoding="utf-8") == "prev"

    print("[PASS] stage4_template_tests")
    return 0


if __name__ == "__main__":
    sys.exit(main())
