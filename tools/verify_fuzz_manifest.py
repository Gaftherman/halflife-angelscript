import argparse
import hashlib
import json
import pathlib
import re
import sys
from collections import defaultdict

KEYWORDS = {
    "int", "float", "void", "bool", "class", "override", "for", "while", "if",
    "else", "switch", "case", "default", "break", "continue", "try", "catch",
    "return", "array", "Vector", "TrackedObj", "weakref", "null", "is", "auto",
    "const", "true", "false",
}
HOST_SYMBOLS = {
    "FuzzTrace", "FuzzTraceWrite", "FuzzMutateArray", "sqrt", "clamp", "fabs",
    "DotProduct", "Length", "Length2D", "Normalize", "resize", "insertLast",
    "removeLast", "length", "get", "logicalId", "value", "g_state", "g_outArr",
}
ENTRY_NAMES = {"Entry", "rm_Entry"}
TOKEN_RE = re.compile(
    r"//[^\n]*|/\*[\s\S]*?\*/|"
    r"0[xX][0-9A-Fa-f]+|\d+\.\d+f?|\d+|"
    r"!is(?![A-Za-z0-9_])|==|!=|<=|>=|&&|\|\||<<|>>|\+\+|--|\+=|-=|\*=|/=|%=|\^=|&=|\|=|"
    r"[A-Za-z_][A-Za-z0-9_]*|"
    r"[{}()\[\];,.:=+\-*/%^&|<>?@~!]"
)


def lex_source(src: str):
    toks = []
    for m in TOKEN_RE.finditer(src):
        t = m.group(0)
        if t.startswith("//") or t.startswith("/*"):
            continue
        toks.append(t)
    return toks


def is_ident(tok: str) -> bool:
    return bool(tok) and (tok[0].isalpha() or tok[0] == "_")


def is_num(tok: str) -> bool:
    return bool(tok) and tok[0].isdigit()


def split_top_level_decls(toks):
    decls = []
    i = 0
    n = len(toks)
    while i < n:
        start = i
        depth = 0
        saw_brace = False
        while i < n:
            if toks[i] == "{":
                depth += 1
                saw_brace = True
            elif toks[i] == "}":
                depth -= 1
                if depth == 0 and saw_brace:
                    i += 1
                    if i < n and toks[i] == ";":
                        i += 1
                    break
            elif toks[i] == ";" and depth == 0:
                i += 1
                break
            i += 1
        decls.append(toks[start:i])
    return decls


def decl_name(decl):
    if not decl:
        return ""
    if decl[0] == "class" and len(decl) >= 2 and is_ident(decl[1]):
        return decl[1]
    for idx, t in enumerate(decl):
        if t == "(" and idx > 0 and is_ident(decl[idx - 1]):
            return decl[idx - 1]
        if t in ("=", ";") and idx > 0 and is_ident(decl[idx - 1]):
            return decl[idx - 1]
    return ""


def strip_dead_top_level_decls(toks):
    decls = split_top_level_decls(toks)
    if not decls:
        return toks
    names = [decl_name(d) for d in decls]
    roots = set()
    for idx, nm in enumerate(names):
        if nm in ENTRY_NAMES or nm in ("g_state", "g_outArr"):
            roots.add(idx)
    if not roots:
        return toks
    by_name = defaultdict(list)
    for idx, nm in enumerate(names):
        if nm:
            by_name[nm].append(idx)
    live = set(roots)
    stack = list(roots)
    while stack:
        cur = stack.pop()
        for t in decls[cur]:
            if t in by_name:
                for nxt in by_name[t]:
                    if nxt not in live:
                        live.add(nxt)
                        stack.append(nxt)
    out = []
    for idx, d in enumerate(decls):
        if idx in live:
            out.extend(d)
    return out


def canonicalize_source(src: str) -> str:
    toks = strip_dead_top_level_decls(lex_source(src))
    scopes = [{}]
    member_map = {}
    class_names = set()
    next_id = 0
    next_member_id = 0
    brace_depth = 0
    paren_depth = 0
    class_brace_depth = -1
    pending_class = False
    pending_func_params = False
    pending_func_body_scope = False
    out = []
    for i, t in enumerate(toks):
        prev = toks[i - 1] if i > 0 else ""
        if t == "class":
            pending_class = True
            out.append(t)
            continue
        if t == "(":
            paren_depth += 1
            if (
                paren_depth == 1
                and not pending_func_body_scope
                and i > 0
                and is_ident(prev)
                and prev not in KEYWORDS
                and prev not in HOST_SYMBOLS
                and (brace_depth == 0 or (class_brace_depth >= 0 and brace_depth == class_brace_depth + 1))
            ):
                scopes.append({})
                pending_func_params = True
            out.append(t)
            continue
        if t == ")":
            if paren_depth > 0:
                paren_depth -= 1
            if paren_depth == 0 and pending_func_params:
                pending_func_params = False
                pending_func_body_scope = True
            out.append(t)
            continue
        if t == "{":
            if pending_class:
                class_brace_depth = brace_depth
                pending_class = False
            if pending_func_body_scope:
                pending_func_body_scope = False
            else:
                scopes.append({})
            brace_depth += 1
            out.append(t)
        elif t == "}":
            if brace_depth > 0:
                brace_depth -= 1
            if class_brace_depth == brace_depth:
                class_brace_depth = -1
            if len(scopes) > 1:
                scopes.pop()
            out.append(t)
        elif t == ";":
            if pending_func_body_scope:
                pending_func_body_scope = False
                if len(scopes) > 1:
                    scopes.pop()
            out.append(t)
        elif is_num(t):
            out.append("<NUM>")
        elif is_ident(t):
            if t in ENTRY_NAMES:
                out.append("<ENTRY>")
            elif t in KEYWORDS or t in HOST_SYMBOLS:
                out.append(t)
            elif prev == ".":
                if t not in member_map:
                    member_map[t] = f"$m{next_member_id}"
                    next_member_id += 1
                out.append(member_map[t])
            elif prev == "class":
                class_names.add(t)
                if t not in scopes[0]:
                    scopes[0][t] = f"$v{next_id}"
                    next_id += 1
                out.append(scopes[0][t])
            elif (
                class_brace_depth >= 0
                and brace_depth == class_brace_depth + 1
                and paren_depth == 0
                and i + 1 < len(toks)
                and toks[i + 1] in ("(", ";", "=")
            ):
                if t in class_names:
                    out.append(scopes[0][t])
                else:
                    if t not in member_map:
                        member_map[t] = f"$m{next_member_id}"
                        next_member_id += 1
                    out.append(member_map[t])
            else:
                mapped = None
                for sc in reversed(scopes):
                    if t in sc:
                        mapped = sc[t]
                        break
                if mapped is None:
                    mapped = f"$v{next_id}"
                    next_id += 1
                    scopes[-1][t] = mapped
                out.append(mapped)
        else:
            out.append(t)
    return " ".join(out)


def sha256_hex(text: str) -> str:
    return hashlib.sha256(text.encode("utf-8")).hexdigest()


def run_self_test() -> int:
    def cid(s):
        return sha256_hex(canonicalize_source(s))

    base = "int g_state = 0; int Entry(int n, float f) { int x = n + 1; int y = x * 2; return x + y; }"
    renamed = "int g_state = 0; int rm_Entry(int a, float b) { int p = a + 1; int q = p * 2; return p + q; }"
    dead = "int g_state = 0; int unused_z = 99; int deadFn(int k) { return k + 7; }\nint Entry(int n, float f) { int x = n + 1; int y = x * 2; return x + y; }"
    lit_chg = "int g_state = 0; int Entry(int n, float f) { int x = n + 42; int y = x * 9; return x + y; }"
    op_chg = "int g_state = 0; int Entry(int n, float f) { int x = n - 1; int y = x * 2; return x + y; }"
    alias_a = "int Entry(int n, float f) { int x = n; int y = n; return x + y; }"
    alias_b = "int Entry(int n, float f) { int x = n; int y = n; return x + x; }"
    type_chg = "float Entry(int n, float f) { float x = n + 1; float y = x * 2; return x + y; }"

    assert cid(base) == cid(renamed), "Renamed copy must share canonical ID"
    assert cid(base) == cid(dead), "Dead declaration must not change canonical ID"
    assert cid(base) == cid(lit_chg), "Literal sweep must not change canonical ID"
    assert cid(base) != cid(op_chg), "Operator change must produce distinct canonical ID"
    assert cid(alias_a) != cid(alias_b), "Variable identity x+y vs x+x must stay distinct"
    assert cid(base) != cid(type_chg), "Type change must produce distinct canonical ID"
    bang_a = "int Entry(int n, float f) { bool b = n > 0; return (!b) ? 1 : 2; }"
    bang_b = "int Entry(int n, float f) { bool b = n > 0; return (b) ? 1 : 2; }"
    assert cid(bang_a) != cid(bang_b), "Unary ! must stay distinct"
    h_scope_a = "int H0(int x) { return x + 1; } int Entry(int n, float f) { return H0(n); }"
    h_scope_b = "int H0(int n) { return n + 1; } int Entry(int n, float f) { return H0(n); }"
    assert cid(h_scope_a) == cid(h_scope_b), "Helper parameter rename must deduplicate"
    mem_a = "class Obj { int A() { return 1; } int B() { return 2; } }\nint Entry(int n, float f) { Obj c; return c.A(); }"
    mem_b = "class Obj { int A() { return 1; } int B() { return 2; } }\nint Entry(int n, float f) { Obj c; return c.B(); }"
    assert cid(mem_a) != cid(mem_b), "Distinct member calls c.A() vs c.B() must stay distinct"

    import contextlib
    import io
    import tempfile

    def make_v2_manifest():
        src0 = "int Entry(int n, float f) { return n + 1; }"
        src1 = "int Entry(int n, float f) { return n - 2; }"
        cases = []
        parts = []
        for idx, (src, arg_n, arg_f_bits, warm_n, warm_calls, ex_rel) in enumerate(
            [(src0, 5, 1065353216, 3, 2, False), (src1, 7, 1073741824, 4, 3, True)]
        ):
            ch = cid(src)
            inp_d = sha256_hex(f"{arg_n}:{arg_f_bits}:{warm_n}")
            ev_d = sha256_hex(f"{warm_calls}:{1 if ex_rel else 0}:0:0")
            cases.append(
                {
                    "type": "case",
                    "caseIndex": idx,
                    "family": 0,
                    "subcase": idx,
                    "canonicalId": ch,
                    "inputDigest": inp_d,
                    "eventSeqDigest": ev_d,
                    "eventSeq": {
                        "warmupCalls": warm_calls,
                        "exerciseReload": ex_rel,
                        "exerciseFailedReload": False,
                        "prePromotionOnly": False,
                    },
                    "expectedContracts": {
                        "m2": {
                            "pathContract": "TIER2_LIVE_GEN",
                            "fallbackPolicy": "FORBIDDEN",
                            "allowDemotion": False,
                            "expectedBailSites": [],
                            "expectedSpecSites": [],
                        }
                    },
                    "argN": arg_n,
                    "argF": 1.0,
                    "argFBits": arg_f_bits,
                    "warmupArgN": warm_n,
                    "source": src,
                }
            )
            parts.append(f"{idx}:{ch}:{inp_d}:{ev_d}\n")
        hdr = {
            "type": "header",
            "schema": "s18.8-manifest-v2",
            "rev": "s18.8-v3",
            "seed": 123,
            "count": 2,
            "corpusDigest": sha256_hex("".join(parts)),
        }
        return hdr, cases

    def check_manifest_obj(hdr, cases):
        with tempfile.TemporaryDirectory() as td:
            mp = pathlib.Path(td) / "m.jsonl"
            mp.write_text("\n".join([json.dumps(hdr)] + [json.dumps(c) for c in cases]) + "\n", encoding="utf-8")
            buf = io.StringIO()
            with contextlib.redirect_stdout(buf), contextlib.redirect_stderr(buf):
                return verify_manifest(mp, 2)

    hdr, cases = make_v2_manifest()
    assert check_manifest_obj(hdr, cases) == 0, "valid v2 manifest must pass"

    # Negative controls: every single tamper must be rejected.
    t_ev = json.loads(json.dumps((hdr, cases)))
    t_ev[1][1]["eventSeq"]["exerciseReload"] = False
    assert check_manifest_obj(*t_ev) != 0, "tampered eventSeq flag must fail"

    t_ev_del = json.loads(json.dumps((hdr, cases)))
    del t_ev_del[1][0]["eventSeq"]["warmupCalls"]
    assert check_manifest_obj(*t_ev_del) != 0, "deleted eventSeq key must fail"

    t_argn = json.loads(json.dumps((hdr, cases)))
    t_argn[1][0]["argN"] += 1
    assert check_manifest_obj(*t_argn) != 0, "tampered argN must fail"

    t_argfb = json.loads(json.dumps((hdr, cases)))
    t_argfb[1][0]["argFBits"] ^= 1
    assert check_manifest_obj(*t_argfb) != 0, "tampered argFBits must fail"

    t_warm = json.loads(json.dumps((hdr, cases)))
    t_warm[1][0]["warmupArgN"] += 1
    assert check_manifest_obj(*t_warm) != 0, "tampered warmupArgN must fail"

    t_src = json.loads(json.dumps((hdr, cases)))
    t_src[1][0]["source"] = "int Entry(int n, float f) { return n * 1; }"
    assert check_manifest_obj(*t_src) != 0, "tampered source must fail"

    t_ord = json.loads(json.dumps((hdr, cases)))
    t_ord[1] = [t_ord[1][1], t_ord[1][0]]
    assert check_manifest_obj(*t_ord) != 0, "reordered cases must fail"

    t_corp = json.loads(json.dumps((hdr, cases)))
    t_corp[0]["corpusDigest"] = "0" * 64
    assert check_manifest_obj(*t_corp) != 0, "tampered corpusDigest must fail"

    t_cnt = json.loads(json.dumps((hdr, cases)))
    t_cnt[0]["count"] = 3
    assert check_manifest_obj(*t_cnt) != 0, "tampered header count must fail"

    t_pol = json.loads(json.dumps((hdr, cases)))
    t_pol[1][0]["expectedContracts"]["m2"]["fallbackPolicy"] = "MAYBE"
    assert check_manifest_obj(*t_pol) != 0, "invalid fallbackPolicy must fail"

    print("[verify_fuzz_manifest] SELF_TEST PASS (incl. 10 v2 negative controls)")
    return 0


def verify_manifest(path: pathlib.Path, expected_count: int) -> int:
    if not path.exists():
        print(f"[verify_fuzz_manifest] FAIL: missing manifest {path}", file=sys.stderr)
        return 1
    lines = [ln for ln in path.read_text(encoding="utf-8").splitlines() if ln.strip()]
    if not lines:
        print("[verify_fuzz_manifest] FAIL: empty manifest", file=sys.stderr)
        return 1
    header = json.loads(lines[0])
    if header.get("type") != "header":
        print("[verify_fuzz_manifest] FAIL: first JSONL record must be header", file=sys.stderr)
        return 1
    schema = header.get("schema", "s18.8-manifest-v1")
    if schema not in ("s18.8-manifest-v1", "s18.8-manifest-v2"):
        print(f"[verify_fuzz_manifest] FAIL: unsupported manifest schema={schema}", file=sys.stderr)
        return 1
    is_v2 = schema == "s18.8-manifest-v2"
    seen = {}
    bucket_counts = defaultdict(int)
    digest_parts = []
    case_count = 0
    expected_idx = 0
    for ln in lines[1:]:
        rec = json.loads(ln)
        if rec.get("type") != "case":
            continue
        case_count += 1
        idx = rec.get("caseIndex")
        if idx != expected_idx:
            print(
                f"[verify_fuzz_manifest] FAIL: out-of-order or missing caseIndex expected={expected_idx} got={idx}",
                file=sys.stderr,
            )
            return 1
        expected_idx += 1
        src = rec["source"]
        canon = canonicalize_source(src)
        h = sha256_hex(canon)
        if h != rec["canonicalId"]:
            print(
                f"[verify_fuzz_manifest] FAIL: canonicalId mismatch at idx={idx} cpp={rec['canonicalId']} py={h}",
                file=sys.stderr,
            )
            return 1
        if h in seen:
            print(
                f"[verify_fuzz_manifest] FAIL: duplicate canonical structure at idx={idx} (matches idx={seen[h]})",
                file=sys.stderr,
            )
            return 1
        seen[h] = idx
        bucket_counts[(rec["family"], rec["subcase"])] += 1
        input_digest = rec.get("inputDigest", "")
        if is_v2:
            if not all(k in rec for k in ("argN", "argFBits", "warmupArgN")):
                print(
                    f"[verify_fuzz_manifest] FAIL: v2 manifest missing argN/argFBits/warmupArgN at idx={idx}",
                    file=sys.stderr,
                )
                return 1
            recomp_input = sha256_hex(f"{rec['argN']}:{rec['argFBits']}:{rec['warmupArgN']}")
            if recomp_input != input_digest:
                print(
                    f"[verify_fuzz_manifest] FAIL: inputDigest mismatch at idx={idx} rec={input_digest} py={recomp_input}",
                    file=sys.stderr,
                )
                return 1
        ev = rec.get("eventSeq")
        ev_digest = rec.get("eventSeqDigest", "")
        if ev is not None or is_v2:
            if not isinstance(ev, dict) or not all(
                k in ev for k in ("warmupCalls", "exerciseReload", "exerciseFailedReload", "prePromotionOnly")
            ):
                print(f"[verify_fuzz_manifest] FAIL: malformed eventSeq at idx={idx}", file=sys.stderr)
                return 1
            recomp_ev = sha256_hex(
                f"{ev['warmupCalls']}:{1 if ev['exerciseReload'] else 0}:"
                f"{1 if ev['exerciseFailedReload'] else 0}:{1 if ev['prePromotionOnly'] else 0}"
            )
            if recomp_ev != ev_digest:
                print(
                    f"[verify_fuzz_manifest] FAIL: eventSeqDigest mismatch at idx={idx} rec={ev_digest} py={recomp_ev}",
                    file=sys.stderr,
                )
                return 1
        if "expectedContracts" in rec:
            ec = rec["expectedContracts"]
            if not isinstance(ec, dict) or not ec:
                print(f"[verify_fuzz_manifest] FAIL: empty or malformed expectedContracts at idx={idx}", file=sys.stderr)
                return 1
            for mk, mv in ec.items():
                if not isinstance(mv, dict) or not all(
                    k in mv
                    for k in ("pathContract", "fallbackPolicy", "allowDemotion", "expectedBailSites", "expectedSpecSites")
                ):
                    print(
                        f"[verify_fuzz_manifest] FAIL: malformed expectedContracts[{mk}] at idx={idx}",
                        file=sys.stderr,
                    )
                    return 1
                if mv["fallbackPolicy"] not in ("FORBIDDEN", "ALLOWED", "REQUIRED"):
                    print(
                        f"[verify_fuzz_manifest] FAIL: invalid fallbackPolicy={mv['fallbackPolicy']} at idx={idx} {mk}",
                        file=sys.stderr,
                    )
                    return 1
        digest_parts.append(f"{idx}:{h}:{input_digest}:{ev_digest}\n")
    if expected_count > 0 and len(seen) != expected_count:
        print(
            f"[verify_fuzz_manifest] FAIL: expected {expected_count} unique structures, got {len(seen)}",
            file=sys.stderr,
        )
        return 1
    if header.get("count") != case_count:
        print(
            f"[verify_fuzz_manifest] FAIL: header count mismatch header={header.get('count')} actual={case_count}",
            file=sys.stderr,
        )
        return 1
    recomputed_digest = sha256_hex("".join(digest_parts))
    if header.get("corpusDigest") != recomputed_digest:
        print(
            f"[verify_fuzz_manifest] FAIL: corpusDigest mismatch header={header.get('corpusDigest')} computed={recomputed_digest}",
            file=sys.stderr,
        )
        return 1
    print(
        f"[verify_fuzz_manifest] PASS schema={schema} rev={header.get('rev')} seed={header.get('seed')} "
        f"unique_structures={len(seen)} cases={case_count} corpus={recomputed_digest[:16]}"
    )
    for f in range(8):
        for s in range(2):
            c = bucket_counts[(f, s)]
            if c > 0:
                print(f"  F{f}S{s}: {c} unique")
    return 0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("manifest", nargs="?")
    ap.add_argument("--expected-count", type=int, default=0)
    ap.add_argument("--self-test", action="store_true")
    args = ap.parse_args()
    if args.self_test:
        rc = run_self_test()
        if rc != 0 or not args.manifest:
            sys.exit(rc)
    if not args.manifest:
        ap.error("manifest path is required")
    sys.exit(verify_manifest(pathlib.Path(args.manifest), args.expected_count))


if __name__ == "__main__":
    main()
