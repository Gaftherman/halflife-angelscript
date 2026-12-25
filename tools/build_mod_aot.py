#!/usr/bin/env python3
import argparse
import json
import locale
import os
import platform
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path


def parse_plugins_cfg(cfg_path: Path) -> list[str]:
    if not cfg_path.is_file():
        return []
    out: list[str] = []
    for raw in cfg_path.read_text(encoding="utf-8", errors="ignore").splitlines():
        line = raw.split("#", 1)[0].split("//", 1)[0].strip()
        if not line:
            continue
        rel_path = Path(line)
        if rel_path.is_absolute() or ".." in rel_path.parts:
            raise ValueError(f"Disallowed plugin path in {cfg_path}: {line}")
        out.append(line)
    return out


def find_msvc_shim(build_dir: Path) -> Path | None:
    matches = [p for p in (build_dir / "external" / "angelscript-jit-staged").rglob("msvc_shim.h") if p.is_file()]
    if not matches:
        return None
    matches.sort(key=lambda p: (p.stat().st_mtime, str(p)), reverse=True)
    return matches[0]


def find_vcvarsall() -> Path | None:
    for cand in (
        r"C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvarsall.bat",
        r"C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvarsall.bat",
        r"C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvarsall.bat",
        r"C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat",
    ):
        if Path(cand).is_file():
            return Path(cand)
    return None


def compile_c_aot(
    c_path: Path, obj_path: Path, out_bin: Path, build_dir: Path, is_windows: bool, compiler: str
) -> None:
    if is_windows:
        shim = find_msvc_shim(build_dir)
        vcvars = find_vcvarsall()
        if shim is None or vcvars is None:
            raise RuntimeError("Missing msvc_shim.h or vcvarsall.bat for Win32 AOT compile")

        bat_body = (
            "@echo off\r\n"
            "setlocal DisableDelayedExpansion\r\n"
            'call "%HL_AOT_VCVARS%" x86 >nul\r\n'
            "if errorlevel 1 exit /b %errorlevel%\r\n"
            'cl /nologo /TC /O2 /Oi /Ot /GL /LD /MT /FI"%HL_AOT_SHIM%" /DASEA_SUPPORT=1 '
            '/Fe:"%HL_AOT_OUT%" /Fo:"%HL_AOT_OBJ%" "%HL_AOT_SRC%" /link /LTCG\r\n'
        )
        env = os.environ.copy()
        env["HL_AOT_VCVARS"] = str(vcvars)
        env["HL_AOT_SHIM"] = str(shim)
        env["HL_AOT_OUT"] = str(out_bin)
        env["HL_AOT_OBJ"] = str(obj_path)
        env["HL_AOT_SRC"] = str(c_path)
        cmd_enc = locale.getpreferredencoding(False) or "mbcs"
        with tempfile.NamedTemporaryFile("w", suffix=".cmd", delete=False, encoding=cmd_enc) as tf:
            tf.write(bat_body)
            bat_path = Path(tf.name)
        try:
            proc = subprocess.run(["cmd.exe", "/c", str(bat_path)], env=env, check=False)
        finally:
            bat_path.unlink(missing_ok=True)
    else:
        proc = subprocess.run(
            [
                compiler,
                "-m32",
                "-shared",
                "-O3",
                "-msse2",
                "-mfpmath=sse",
                "-fno-math-errno",
                "-fvisibility=hidden",
                "-flto",
                "-fPIC",
                "-fno-strict-aliasing",
                "-DASEA_SUPPORT=1",
                "-o",
                str(out_bin),
                str(c_path),
                "-lm",
            ],
            check=False,
        )
    if proc.returncode != 0:
        raise RuntimeError(f"AOT compile failed for {c_path} (exit {proc.returncode})")


def _is_confined_regular_file(candidate: Path, root: Path) -> bool:
    try:
        if candidate.is_symlink():
            return False
        canon_root = root.resolve(strict=True)
        canon_cand = candidate.resolve(strict=True)
        canon_cand.relative_to(canon_root)
        return canon_cand.is_file()
    except (OSError, ValueError):
        return False


def collect_client_scripts(game_dir: Path, extras: list[str]) -> list[tuple[Path, str]]:
    client_dir = game_dir / "scripts" / "client"
    items: list[tuple[Path, str]] = []
    pj = client_dir / "plugins.json"
    if pj.is_file():
        data = json.loads(pj.read_text(encoding="utf-8", errors="ignore"))
        plugins = data.get("plugins", [])
        if not isinstance(plugins, list):
            raise ValueError(f"'plugins' must be a list in {pj}")
        for rel in plugins:
            if not isinstance(rel, str) or not rel:
                continue
            rp = Path(rel)
            if rp.is_absolute() or ".." in rp.parts:
                raise ValueError(f"Disallowed client plugin path in {pj}: {rel}")
            sp = client_dir / rp
            if not _is_confined_regular_file(sp, client_dir):
                raise ValueError(f"Client plugin path escaped {client_dir}: {rel}")
            items.append((sp, sp.stem))
    maps_dir = client_dir / "maps"
    if maps_dir.is_dir():
        for mp in sorted(maps_dir.glob("*.as")):
            if not _is_confined_regular_file(mp, client_dir):
                raise ValueError(f"Client map script escaped {client_dir}: {mp}")
            items.append((mp, f"map_{mp.stem}"))
    for rel in extras:
        rp = Path(rel)
        if rp.is_absolute() or ".." in rp.parts:
            raise ValueError(f"Disallowed --extra client script path: {rel}")
        sp = client_dir / rp
        if not _is_confined_regular_file(sp, client_dir):
            raise ValueError(f"Client extra script escaped {client_dir}: {rel}")
        items.append((sp, sp.stem))
    return items


def main() -> int:
    parser = argparse.ArgumentParser(description="Compile and verify all enabled mod scripts to x86 AOT modules")
    parser.add_argument("--game-dir", required=True)
    parser.add_argument("--build-dir", required=True)
    parser.add_argument("--gen-dir", default="")
    parser.add_argument("--out-dir", default="")
    parser.add_argument("--aot-compiler", default="")
    parser.add_argument("--mode", type=int, default=1, choices=(1, 2))
    parser.add_argument("--extra", action="append", default=[])
    parser.add_argument("--cc", default="")
    parser.add_argument("--client", action="store_true")
    parser.add_argument("--keep-temp", action="store_true")
    args = parser.parse_args()

    is_windows = os.name == "nt" or platform.system() == "Windows"
    game_dir = Path(args.game_dir).resolve()
    build_dir = Path(args.build_dir).resolve()
    gen_dir = Path(args.gen_dir).resolve() if args.gen_dir else (build_dir / "generated" / "scripts")
    default_out = (game_dir / "scripts" / "client" / "aot") if args.client else (game_dir / "scripts" / "aot")
    out_dir = Path(args.out_dir).resolve() if args.out_dir else default_out
    out_dir.mkdir(parents=True, exist_ok=True)

    if args.aot_compiler:
        aot_exe = Path(args.aot_compiler).resolve()
    elif is_windows:
        aot_exe = build_dir / "tools" / "Release" / "hl_as_aot_compiler.exe"
    else:
        aot_exe = build_dir / "tools" / "hl_as_aot_compiler"
    if not aot_exe.is_file():
        print(f"[build_mod_aot] Missing compiler executable: {aot_exe}", file=sys.stderr)
        return 1

    compiler = args.cc or (shutil.which("gcc-13") or "gcc")
    if args.client:
        entries = collect_client_scripts(game_dir, args.extra)
    else:
        scripts_dir = game_dir / "scripts"
        entries = []
        for rel in parse_plugins_cfg(scripts_dir / "plugins.cfg") + args.extra:
            rp = Path(rel)
            if rp.is_absolute() or ".." in rp.parts:
                raise ValueError(f"Disallowed server script path: {rel}")
            sp = scripts_dir / rp
            if not _is_confined_regular_file(sp, scripts_dir):
                raise ValueError(f"Server script escaped {scripts_dir}: {rel}")
            entries.append((sp, sp.stem))
    if not entries:
        print("[build_mod_aot] No enabled scripts found")
        return 0

    ext = ".aot.dll" if is_windows else ".aot.so"
    seen_stems: dict[str, Path] = {}
    for script_path, stem in entries:
        if not script_path.is_file():
            print(f"[build_mod_aot] Missing script: {script_path}", file=sys.stderr)
            return 1
        if stem in seen_stems:
            print(
                f"[build_mod_aot] Duplicate output stem '{stem}' for {script_path} and {seen_stems[stem]}",
                file=sys.stderr,
            )
            return 1
        seen_stems[stem] = script_path

    mode_flags = ["--client"] if args.client else ["--gen-dir", str(gen_dir)]
    for script_path, stem in entries:
        out_base = out_dir / stem
        c_path = Path(f"{out_base}.c")
        obj_path = Path(f"{out_base}.obj")
        out_bin = Path(f"{out_base}{ext}")
        verified = False
        print(f"[build_mod_aot] Exporting {script_path.name} -> {out_bin} (mode={args.mode}{' client' if args.client else ''})")
        try:
            exp = subprocess.run(
                [
                    str(aot_exe),
                    "--script",
                    str(script_path),
                    "--out-base",
                    str(out_base),
                    "--mode",
                    str(args.mode),
                    "--game-dir",
                    str(game_dir),
                    *mode_flags,
                ],
                check=False,
            )
            if exp.returncode != 0:
                return exp.returncode
            compile_c_aot(c_path, obj_path, out_bin, build_dir, is_windows, compiler)
            ver = subprocess.run(
                [
                    str(aot_exe),
                    "--script",
                    str(script_path),
                    "--verify-load",
                    str(out_base),
                    "--mode",
                    str(args.mode),
                    "--game-dir",
                    str(game_dir),
                    *mode_flags,
                ],
                check=False,
            )
            if ver.returncode != 0:
                return ver.returncode
            verified = True
        finally:
            if not verified:
                if out_bin.is_file():
                    out_bin.unlink(missing_ok=True)
                ext_path = Path(f"{out_base}.externs")
                if ext_path.is_file():
                    ext_path.unlink(missing_ok=True)
            if not args.keep_temp:
                for suffix in (".c", ".obj", ".exp", ".lib", ".aot.exp", ".aot.lib"):
                    tmp = Path(f"{out_base}{suffix}")
                    if tmp.is_file():
                        tmp.unlink(missing_ok=True)

    print(f"[build_mod_aot] PASS built and verified {len(entries)} AOT module(s) in {out_dir}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
