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
            names = zf.namelist()
            assert all(info.create_system == 3 for info in zf.infolist()), "zip create_system must be normalized to 3"
            assert not any(".aot." in n for n in names), f"unexpected AOT artifact in package: {names}"

    print("[PASS] stage4_template_tests")
    return 0


if __name__ == "__main__":
    sys.exit(main())
