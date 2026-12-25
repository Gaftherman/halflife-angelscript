#!/usr/bin/env python3
import argparse
import gzip
import hashlib
import io
import json
import os
import shutil
import sys
import tarfile
import tempfile
import zipfile
from pathlib import Path

BLOCKED_EXTENSIONS = {".bsp", ".wad", ".mdl", ".wav", ".spr"}
FIXED_ZIP_DATE = (2024, 1, 1, 0, 0, 0)
FIXED_MTIME = 1704067200


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def resolve_confined(root: Path, rel_str: str) -> Path:
    if not rel_str or "\x00" in rel_str:
        raise ValueError(f"Invalid empty or NUL path: {rel_str!r}")
    rel = Path(rel_str)
    if rel.is_absolute() or rel.drive or rel.root:
        raise ValueError(f"Absolute path not allowed: {rel_str}")
    if ".." in rel.parts:
        raise ValueError(f"Parent traversal not allowed: {rel_str}")
    root_resolved = root.resolve()
    candidate = root / rel
    if candidate.is_symlink():
        raise ValueError(f"Symlink not allowed: {rel_str}")
    cand_resolved = candidate.resolve()
    if not cand_resolved.is_relative_to(root_resolved) or cand_resolved == root_resolved:
        raise ValueError(f"Path escapes root {root_resolved}: {rel_str}")
    return cand_resolved


def assert_not_valve(dest: Path) -> None:
    resolved = dest.resolve()
    if any(part.lower() == "valve" for part in resolved.parts):
        raise ValueError(f"Refusing to modify valve/ path: {resolved}")


def assert_no_overlap(dest: Path, backup: Path) -> None:
    d = dest.resolve()
    b = backup.resolve()
    if d == b or d.is_relative_to(b) or b.is_relative_to(d):
        raise ValueError(f"Install and backup paths must not overlap: {d} vs {b}")


def blocked_extensions_for(mod_meta: dict) -> set[str]:
    exts = set(BLOCKED_EXTENSIONS)
    for ext in mod_meta.get("policies", {}).get("blocked_extensions", []):
        if isinstance(ext, str) and ext.startswith("."):
            exts.add(ext.lower())
    return exts


def validate_mod_dir(mod_dir: Path) -> dict:
    manifest_path = mod_dir / "mod.json"
    if not manifest_path.is_file() or manifest_path.is_symlink():
        raise ValueError(f"Missing mod.json in {mod_dir}")
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    if manifest.get("schema_version") != 1:
        raise ValueError("Unsupported mod.json schema_version")
    if not (mod_dir / "liblist.gam").is_file() or (mod_dir / "liblist.gam").is_symlink():
        raise ValueError(f"Missing liblist.gam in {mod_dir}")
    plugins_cfg = manifest.get("runtime", {}).get("server", {}).get("plugins_manifest", "scripts/plugins.cfg")
    if not resolve_confined(mod_dir, plugins_cfg).is_file():
        raise ValueError(f"Missing server plugins manifest: {plugins_cfg}")
    client_cfg = manifest.get("runtime", {}).get("client", {}).get("plugins_manifest", "scripts/client/plugins.json")
    client_manifest_path = resolve_confined(mod_dir, client_cfg)
    if client_manifest_path.is_file():
        data = json.loads(client_manifest_path.read_text(encoding="utf-8"))
        for entry in data.get("plugins", []):
            p = resolve_confined(client_manifest_path.parent, entry)
            if not p.is_file():
                raise ValueError(f"Missing client plugin declared in {client_cfg}: {entry}")
    return manifest


def collect_files(mod_dir: Path, extras: list[tuple[Path, str]], blocked_exts: set[str]) -> list[tuple[Path, str]]:
    items: list[tuple[Path, str]] = []
    seen: set[str] = set()
    root_resolved = mod_dir.resolve()
    for root, dirs, files in os.walk(mod_dir, followlinks=False):
        dirs.sort()
        root_path = Path(root)
        for dname in dirs:
            if (root_path / dname).is_symlink():
                raise ValueError(f"Symlink directory not allowed in mod tree: {dname}")
        for name in sorted(files):
            full = root_path / name
            rel = full.relative_to(mod_dir).as_posix()
            if full.is_symlink():
                raise ValueError(f"Symlink file not allowed in mod tree: {rel}")
            if not full.resolve().is_relative_to(root_resolved):
                raise ValueError(f"File escapes mod root: {rel}")
            if rel == "install-manifest.json":
                continue
            if full.suffix.lower() in blocked_exts:
                raise ValueError(f"Blocked Valve asset extension in mod tree: {rel}")
            if rel in seen:
                raise ValueError(f"Duplicate archive path: {rel}")
            seen.add(rel)
            items.append((full, rel))
    for src, rel in extras:
        if src.is_symlink():
            raise ValueError(f"Symlink not allowed for extra binary: {src}")
        if not src.is_file():
            raise ValueError(f"Missing extra binary: {src}")
        if src.suffix.lower() in blocked_exts:
            raise ValueError(f"Blocked Valve asset extension in extra file: {rel}")
        if rel in seen:
            raise ValueError(f"Duplicate path collides with extra binary: {rel}")
        seen.add(rel)
        items.append((src, rel))
    items.sort(key=lambda pair: pair[1])
    return items


def build_manifest(mod_meta: dict, items: list[tuple[Path, str]]) -> dict:
    entries = []
    for src, rel in items:
        entries.append({
            "path": rel,
            "size": src.stat().st_size,
            "sha256": sha256_file(src),
        })
    return {
        "schema_version": 1,
        "id": mod_meta.get("id", "unknown"),
        "version": mod_meta.get("version", "0.0.0"),
        "files": entries,
    }


def write_zip(out_path: Path, items: list[tuple[Path, str]], install_manifest: dict) -> None:
    out_path.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(out_path, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        for src, rel in items:
            zi = zipfile.ZipInfo(rel, date_time=FIXED_ZIP_DATE)
            zi.create_system = 3
            zi.compress_type = zipfile.ZIP_DEFLATED
            zi.external_attr = 0o644 << 16
            zf.writestr(zi, src.read_bytes())
        zi = zipfile.ZipInfo("install-manifest.json", date_time=FIXED_ZIP_DATE)
        zi.create_system = 3
        zi.compress_type = zipfile.ZIP_DEFLATED
        zi.external_attr = 0o644 << 16
        zf.writestr(zi, json.dumps(install_manifest, indent=2, sort_keys=True) + "\n")


def write_tar_gz(out_path: Path, items: list[tuple[Path, str]], install_manifest: dict) -> None:
    out_path.parent.mkdir(parents=True, exist_ok=True)
    with out_path.open("wb") as raw_f:
        with gzip.GzipFile(filename="", mode="wb", fileobj=raw_f, mtime=0) as gz:
            with tarfile.open(fileobj=gz, mode="w|", format=tarfile.USTAR_FORMAT) as tf:
                for src, rel in items:
                    data = src.read_bytes()
                    ti = tarfile.TarInfo(rel)
                    ti.size = len(data)
                    ti.mtime = FIXED_MTIME
                    ti.mode = 0o644
                    tf.addfile(ti, io.BytesIO(data))
                raw = (json.dumps(install_manifest, indent=2, sort_keys=True) + "\n").encode("utf-8")
                ti = tarfile.TarInfo("install-manifest.json")
                ti.size = len(raw)
                ti.mtime = FIXED_MTIME
                ti.mode = 0o644
                tf.addfile(ti, io.BytesIO(raw))


def swap_directory_atomic(dest: Path, staged: Path, backup_target: Path | None) -> None:
    old_tmp: Path | None = None
    had_dest = dest.exists()
    if had_dest:
        old_tmp = Path(tempfile.mkdtemp(prefix=f".{dest.name}.prev.", dir=str(dest.parent)))
        shutil.rmtree(old_tmp)
        dest.rename(old_tmp)
    try:
        staged.rename(dest)
    except Exception:
        if old_tmp is not None and old_tmp.exists() and not dest.exists():
            old_tmp.rename(dest)
        raise
    if old_tmp is not None and old_tmp.exists():
        if backup_target is not None:
            if backup_target.exists():
                shutil.rmtree(backup_target)
            shutil.copytree(old_tmp, backup_target, symlinks=False)
        shutil.rmtree(old_tmp)


def install_dir(dest: Path, items: list[tuple[Path, str]], install_manifest: dict, backup: Path | None) -> None:
    assert_not_valve(dest)
    if backup is not None:
        assert_not_valve(backup)
        assert_no_overlap(dest, backup)
    dest.parent.mkdir(parents=True, exist_ok=True)
    staged = Path(tempfile.mkdtemp(prefix=f".{dest.name}.stage.", dir=str(dest.parent)))
    try:
        for src, rel in items:
            target = staged / rel
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(src, target)
        (staged / "install-manifest.json").write_text(
            json.dumps(install_manifest, indent=2, sort_keys=True) + "\n",
            encoding="utf-8",
        )
        swap_directory_atomic(dest, staged, backup)
    except Exception:
        if staged.exists():
            shutil.rmtree(staged, ignore_errors=True)
        raise


def verify_install(dest: Path) -> None:
    manifest_path = dest / "install-manifest.json"
    if not manifest_path.is_file() or manifest_path.is_symlink():
        raise ValueError(f"Missing install-manifest.json in {dest}")
    data = json.loads(manifest_path.read_text(encoding="utf-8"))
    for entry in data.get("files", []):
        p = resolve_confined(dest, entry["path"])
        if not p.is_file():
            raise ValueError(f"Missing installed file: {entry['path']}")
        actual = sha256_file(p)
        if actual != entry["sha256"]:
            raise ValueError(f"SHA-256 mismatch for {entry['path']}: {actual} != {entry['sha256']}")
    for root, _, files in os.walk(dest, followlinks=False):
        for name in files:
            p = Path(root, name)
            if p.is_symlink():
                raise ValueError(f"Symlink found in install dir: {p}")
            if p.suffix.lower() in BLOCKED_EXTENSIONS:
                raise ValueError(f"Blocked Valve asset found in install dir: {p}")


def rollback_dir(dest: Path, backup: Path) -> None:
    assert_not_valve(dest)
    assert_no_overlap(dest, backup)
    if not backup.is_dir():
        raise ValueError(f"Backup directory missing: {backup}")
    dest.parent.mkdir(parents=True, exist_ok=True)
    staged = Path(tempfile.mkdtemp(prefix=f".{dest.name}.rollback.", dir=str(dest.parent)))
    shutil.rmtree(staged)
    try:
        shutil.copytree(backup, staged, symlinks=False)
        swap_directory_atomic(dest, staged, None)
    except Exception:
        if staged.exists():
            shutil.rmtree(staged, ignore_errors=True)
        raise


def main() -> int:
    parser = argparse.ArgumentParser(description="Package, install, verify, and rollback Half-Life AngelScript mods")
    parser.add_argument("--source", type=Path, help="Source mod directory containing mod.json")
    parser.add_argument("--server-bin", type=Path, help="Server binary (hl.dll or hl.so)")
    parser.add_argument("--client-bin", type=Path, help="Client binary (client.dll or client.so)")
    parser.add_argument("--generated-scripts", type=Path, help="Directory containing hl_generated_base.as and hl_generated_extern.as")
    parser.add_argument("--build-aot", action="store_true", help="Compile and bundle server/client AOT modules via build_mod_aot.py")
    parser.add_argument("--build-dir", type=Path, help="CMake build directory containing hl_as_aot_compiler (required with --build-aot)")
    parser.add_argument("--aot-mode", type=int, choices=(1, 2), default=1, help="AOT optimization mode (default 1)")
    parser.add_argument("--aot-extra-server", action="append", default=[], help="Extra server script relative path for --build-aot")
    parser.add_argument("--aot-extra-client", action="append", default=[], help="Extra client script relative path for --build-aot")
    parser.add_argument("--out", type=Path, help="Output archive (.zip or .tar.gz)")
    parser.add_argument("--install", type=Path, help="Install directory")
    parser.add_argument("--backup", type=Path, help="Backup directory for install/rollback")
    parser.add_argument("--verify-install", action="store_true", help="Verify installed files against install-manifest.json")
    parser.add_argument("--rollback", type=Path, help="Rollback target mod directory from --backup")
    args = parser.parse_args()

    if args.rollback:
        if not args.backup:
            parser.error("--rollback requires --backup")
        rollback_dir(args.rollback, args.backup)
        print(f"[OK] rolled back {args.rollback} from {args.backup}")
        return 0

    if args.verify_install and not args.source:
        target = args.install
        if not target:
            parser.error("--verify-install requires --install")
        verify_install(target)
        print(f"[OK] verified install at {target}")
        return 0

    if not args.source:
        parser.error("--source is required")

    if args.build_aot:
        if not args.build_dir:
            parser.error("--build-aot requires --build-dir")
        if args.build_dir.is_symlink() or not args.build_dir.is_dir():
            raise ValueError(f"Invalid --build-dir for --build-aot: {args.build_dir}")

    mod_meta = validate_mod_dir(args.source)
    if args.build_aot:
        server_scripts_root = args.source / "scripts"
        for rel in args.aot_extra_server:
            resolve_confined(server_scripts_root, rel)
        client_scripts_root = args.source / "scripts" / "client"
        for rel in args.aot_extra_client:
            resolve_confined(client_scripts_root, rel)
    blocked_exts = blocked_extensions_for(mod_meta)
    extras: list[tuple[Path, str]] = []
    if args.server_bin:
        extras.append((args.server_bin, f"dlls/{args.server_bin.name}"))
    if args.client_bin:
        extras.append((args.client_bin, f"cl_dlls/{args.client_bin.name}"))
    if args.generated_scripts:
        for fname in ("hl_generated_base.as", "hl_generated_extern.as"):
            src = args.generated_scripts / fname
            if not src.is_file():
                raise ValueError(f"Missing generated script: {src}")
            extras.append((src, f"scripts/{fname}"))

    import subprocess

    def _run_and_collect_aot(tmp_root: Path) -> None:
        builder_script = Path(__file__).resolve().parent / "build_mod_aot.py"
        if not builder_script.is_file():
            raise ValueError(f"Missing build_mod_aot.py: {builder_script}")
        srv_out = tmp_root / "server_aot"
        srv_cmd = [
            sys.executable,
            str(builder_script),
            "--game-dir", str(args.source),
            "--build-dir", str(args.build_dir),
            "--out-dir", str(srv_out),
            "--mode", str(args.aot_mode),
        ]
        for rel in args.aot_extra_server:
            srv_cmd.extend(["--extra", rel])
        res = subprocess.run(srv_cmd, check=False)
        if res.returncode != 0:
            raise RuntimeError(f"build_mod_aot.py (server) failed with exit {res.returncode}")
        for f in sorted(srv_out.iterdir()):
            if f.is_symlink():
                raise ValueError(f"Symlink not allowed in server AOT output: {f}")
            if f.is_file() and (f.name.endswith(".aot.dll") or f.name.endswith(".aot.so") or f.name.endswith(".externs")):
                extras.append((f, f"scripts/aot/{f.name}"))

        client_cfg = mod_meta.get("runtime", {}).get("client", {}).get("plugins_manifest", "scripts/client/plugins.json")
        client_manifest_path = resolve_confined(args.source, client_cfg)
        if client_manifest_path.is_file():
            cli_out = tmp_root / "client_aot"
            cli_cmd = [
                sys.executable,
                str(builder_script),
                "--client",
                "--game-dir", str(args.source),
                "--build-dir", str(args.build_dir),
                "--out-dir", str(cli_out),
                "--mode", str(args.aot_mode),
            ]
            for rel in args.aot_extra_client:
                cli_cmd.extend(["--extra", rel])
            res_cli = subprocess.run(cli_cmd, check=False)
            if res_cli.returncode != 0:
                raise RuntimeError(f"build_mod_aot.py (client) failed with exit {res_cli.returncode}")
            for f in sorted(cli_out.iterdir()):
                if f.is_symlink():
                    raise ValueError(f"Symlink not allowed in client AOT output: {f}")
                if f.is_file() and (f.name.endswith(".aot.dll") or f.name.endswith(".aot.so") or f.name.endswith(".externs")):
                    extras.append((f, f"scripts/client/aot/{f.name}"))

    def _finish() -> int:
        items = collect_files(args.source, extras, blocked_exts)
        install_manifest = build_manifest(mod_meta, items)

        if args.out:
            if args.out.name.endswith(".tar.gz"):
                write_tar_gz(args.out, items, install_manifest)
            else:
                write_zip(args.out, items, install_manifest)
            print(f"[OK] wrote archive {args.out} ({len(items)} files)")

        if args.install:
            install_dir(args.install, items, install_manifest, args.backup)
            print(f"[OK] installed to {args.install} ({len(items)} files)")
            if args.verify_install:
                verify_install(args.install)
                print(f"[OK] verified install at {args.install}")

        if not args.out and not args.install:
            print(f"[OK] validated mod {args.source} ({len(items)} files)")
        return 0

    if args.build_aot:
        with tempfile.TemporaryDirectory(prefix="hl_pkg_aot_") as td:
            _run_and_collect_aot(Path(td))
            return _finish()
    return _finish()


if __name__ == "__main__":
    sys.exit(main())
