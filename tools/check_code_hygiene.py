#!/usr/bin/env python3
import argparse
import re
import shutil
import subprocess
import sys
from pathlib import Path


FIRST_PARTY_DIRS = [
    "scripting",
    "tests/scripting",
    "tools",
    "mod/half-life-angelscript/scripts",
    "templates/hl1-as-mod/scripts",
]
FIRST_PARTY_FILES = [
    "public/as_reflect.h",
    "dlls/script_bridge.cpp",
    "cl_dll/client_script_bridge.cpp",
    "codegen/hl1_constants.as",
]
CPP_EXTS = {".h", ".hpp", ".cpp"}
PY_EXTS = {".py"}
AS_EXTS = {".as"}

SLOP_PATTERNS = [
    (re.compile(r"^\s*(//|#)\s*[=\-_*]{6,}"), "decorative banner comment"),
    (re.compile(r"^\s*(//|#)\s*Step\s+\d+\s*:", re.IGNORECASE), "workflow narration comment"),
    (re.compile(r"^\s*\}\s*//\s*end\b", re.IGNORECASE), "redundant end marker"),
    (re.compile(r"^\s*(//|#)\s*TODO\s*:\s*(improve|clean\s*up|optimize|refactor)\s*$", re.IGNORECASE), "vague TODO"),
    (re.compile(r"[\u2705\u274c\U0001f680\U0001f512\u26a0]"), "decorative emoji"),
]


def collect_files(root: Path, exts: set[str]) -> list[Path]:
    out: list[Path] = []
    for rel_dir in FIRST_PARTY_DIRS:
        base = root / rel_dir
        if not base.is_dir():
            continue
        for p in sorted(base.rglob("*")):
            if p.is_file() and p.suffix in exts and "__pycache__" not in p.parts:
                out.append(p)
    for rel_file in FIRST_PARTY_FILES:
        p = root / rel_file
        if p.is_file() and p.suffix in exts:
            out.append(p)
    return sorted(set(out))


def check_comments(root: Path) -> list[str]:
    issues: list[str] = []
    for p in collect_files(root, CPP_EXTS | PY_EXTS | AS_EXTS):
        rel = p.relative_to(root).as_posix()
        for lineno, line in enumerate(p.read_text(encoding="utf-8", errors="ignore").splitlines(), start=1):
            is_comment = False
            stripped = line.lstrip()
            if p.suffix in (CPP_EXTS | AS_EXTS) and (stripped.startswith("//") or stripped.startswith("} //")):
                is_comment = True
            elif p.suffix in PY_EXTS and stripped.startswith("#"):
                is_comment = True
            if not is_comment:
                continue
            for regex, label in SLOP_PATTERNS:
                if regex.search(line):
                    issues.append(f"{rel}:{lineno}: {label}: {line.strip()}")
    return issues


def find_clang_format() -> str | None:
    tool = shutil.which("clang-format") or shutil.which("clang-format-18")
    if tool is not None:
        return tool
    for cand in (
        r"C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Tools\Llvm\x64\bin\clang-format.exe",
        r"C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Tools\Llvm\bin\clang-format.exe",
    ):
        if Path(cand).is_file():
            return cand
    return None


def check_clang_format(root: Path, require_tool: bool) -> list[str]:
    tool = find_clang_format()
    if tool is None:
        if require_tool:
            return ["clang-format not found on PATH"]
        print("[hygiene] clang-format not found on PATH; skipping format check")
        return []
    issues: list[str] = []
    for p in collect_files(root, CPP_EXTS):
        proc = subprocess.run([tool, "--dry-run", "--Werror", str(p)], capture_output=True, text=True, check=False)
        if proc.returncode != 0:
            rel = p.relative_to(root).as_posix()
            issues.append(f"{rel}: clang-format check failed")
    return issues


ANON_NAMESPACE_RE = re.compile(r"(^|[;{}])\s*namespace\s*(?:/\*.*?\*/\s*)?\{")
CLIENT_SHORTCUT_RE = re.compile(
    r"\b(gHUD_|pEfxAPI::|pEventAPI::|pTriAPI::|Client::|Hud::)"
    r'|ScopedNs\s*\([^,]+,\s*"(?:Client|Hud|pEfxAPI|pEventAPI|pTriAPI)"\s*\)'
    r'|SetDefaultNamespace\s*\(\s*"(?:Client|Hud|pEfxAPI|pEventAPI|pTriAPI)"\s*\)'
)


def check_namespaces_and_client_api(root: Path) -> list[str]:
    issues: list[str] = []
    for p in collect_files(root, CPP_EXTS):
        rel = p.relative_to(root).as_posix()
        for lineno, line in enumerate(p.read_text(encoding="utf-8", errors="ignore").splitlines(), start=1):
            if ANON_NAMESPACE_RE.search(line):
                issues.append(f"{rel}:{lineno}: anonymous namespace forbidden: {line.strip()}")
    for p in collect_files(root, AS_EXTS | CPP_EXTS):
        rel = p.relative_to(root).as_posix()
        check_shortcut = (
            p.suffix in AS_EXTS
            or rel.startswith("scripting/client/")
            or rel == "cl_dll/client_script_bridge.cpp"
        )
        if not check_shortcut:
            continue
        for lineno, line in enumerate(p.read_text(encoding="utf-8", errors="ignore").splitlines(), start=1):
            match = CLIENT_SHORTCUT_RE.search(line)
            if match:
                issues.append(f"{rel}:{lineno}: forbidden client shortcut '{match.group(1)}': {line.strip()}")
    return issues


def main() -> int:
    parser = argparse.ArgumentParser(description="Check first-party code hygiene and formatting")
    parser.add_argument("--source-root", default=str(Path(__file__).resolve().parent.parent))
    parser.add_argument("--check-format", action="store_true")
    parser.add_argument("--require-clang-format", action="store_true")
    args = parser.parse_args()

    root = Path(args.source_root).resolve()
    issues = check_comments(root)
    issues.extend(check_namespaces_and_client_api(root))
    if args.check_format or args.require_clang_format:
        issues.extend(check_clang_format(root, args.require_clang_format))

    if issues:
        for item in issues:
            print(f"[hygiene] FAIL {item}", file=sys.stderr)
        return 1
    print(f"[hygiene] PASS checked {len(collect_files(root, CPP_EXTS | PY_EXTS | AS_EXTS))} first-party files")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
