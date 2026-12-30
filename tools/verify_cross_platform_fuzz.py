#!/usr/bin/env python3
import argparse
import contextlib
import hashlib
import io
import json
import pathlib
import sys
import tempfile

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import verify_fuzz_manifest as vfm

PLATFORMS = ("win64", "win32", "lx86", "lx64_asan")
EXPECTED_ARCH = {"win64": "x64", "lx64_asan": "x64", "win32": "x86", "lx86": "x86"}
AUTHORIZED_M0_FLOAT_TOKENS = ("Normalize()", "Length()", "sqrt(")


def sha256_hex(text: str) -> str:
    return hashlib.sha256(text.encode("utf-8")).hexdigest()


def load_lines(path: pathlib.Path):
    return [ln for ln in path.read_text(encoding="utf-8").splitlines() if ln.strip()]


def parse_trace_fields(line: str):
    parts = line.split("|")
    if len(parts) < 12:
        raise ValueError(f"malformed trace line: {line}")
    kv = {}
    for p in parts[7:]:
        if "=" not in p:
            raise ValueError(f"malformed trace kv '{p}' in: {line}")
        k, v = p.split("=", 1)
        kv[k] = v
    return {
        "rev": parts[0],
        "seed": parts[1],
        "caseIndex": int(parts[2]),
        "family": int(parts[3]),
        "subcase": int(parts[4]),
        "transform": int(parts[5]),
        "mode": parts[6],
        "kv": kv,
    }


def is_authorized_m0_1ulp_diff(line_a: str, line_b: str, manifest_sources: dict) -> tuple[bool, str]:
    pa = parse_trace_fields(line_a)
    pb = parse_trace_fields(line_b)
    if pa["mode"] != "m0" or pb["mode"] != "m0":
        return False, "diff outside m0"
    if (
        pa["rev"] != pb["rev"]
        or pa["seed"] != pb["seed"]
        or pa["caseIndex"] != pb["caseIndex"]
        or pa["family"] != pb["family"]
        or pa["subcase"] != pb["subcase"]
        or pa["transform"] != pb["transform"]
    ):
        return False, "trace identity/order mismatch"
    if not (pa["family"] == 3 and pa["subcase"] == 1):
        return False, f"m0 float diff outside authorized F3S1 (got F{pa['family']}S{pa['subcase']})"
    src = manifest_sources.get(pa["caseIndex"], "")
    if not all(tok in src for tok in AUTHORIZED_M0_FLOAT_TOKENS):
        return False, f"case {pa['caseIndex']} lacks justified Normalize/Length/sqrt operations"
    ka, kb = pa["kv"], pb["kv"]
    if set(ka.keys()) != set(kb.keys()):
        return False, "trace field key set mismatch"
    for k in sorted(ka.keys()):
        if ka[k] == kb[k]:
            continue
        if k == "rf":
            try:
                diff = abs(int(ka[k]) - int(kb[k]))
            except ValueError:
                return False, f"non-integer rf bits {ka[k]} vs {kb[k]}"
            if diff != 1:
                return False, f"rf ULP diff={diff} exceeds 1 ULP"
        elif k == "tr":
            ea = ka[k].split(";")
            eb = kb[k].split(";")
            if len(ea) != len(eb):
                return False, "tr event count mismatch"
            for sa, sb in zip(ea, eb):
                if sa == sb:
                    continue
                fa = sa.split(":")
                fb = sb.split(":")
                if len(fa) != len(fb) or fa[:-1] != fb[:-1]:
                    return False, f"tr event mismatch {sa} vs {sb}"
                try:
                    diff = abs(int(fa[-1]) - int(fb[-1]))
                except ValueError:
                    return False, f"non-integer tr float bits {fa[-1]} vs {fb[-1]}"
                if diff != 1:
                    return False, f"tr float ULP diff={diff} exceeds 1 ULP"
        else:
            return False, f"non-float m0 field '{k}' differs ({ka[k]} vs {kb[k]})"
    return True, "authorized m0 F3S1 1-ULP libm/x87 rounding"


def verify_lanes(lanes_by_plat: dict, report: list) -> int:
    fail = 0
    headers = {}
    common_maps = {}
    x64_maps = {}
    for p in PLATFORMS:
        objs = lanes_by_plat[p]
        if not objs:
            report.append(f"FAIL [{p}] empty lanes jsonl")
            return 1
        hdr = objs[0]
        if hdr.get("type") != "header" or hdr.get("schema") != "s19a-lanes-v2":
            report.append(f"FAIL [{p}] expected header schema=s19a-lanes-v2 got={hdr.get('schema')}")
            return 1
        if hdr.get("arch") != EXPECTED_ARCH[p]:
            report.append(f"FAIL [{p}] arch mismatch expected={EXPECTED_ARCH[p]} got={hdr.get('arch')}")
            return 1
        headers[p] = hdr
        cmap = {}
        xmap = {}
        c_digest_acc = []
        x_digest_acc = []
        c_checks = 0
        x_checks = 0
        seen_keys = set()
        for obj in objs[1:]:
            if obj.get("type") != "lane":
                report.append(f"FAIL [{p}] unexpected lane record type={obj.get('type')}")
                return 1
            key = (obj["lane"], obj["mode"])
            if key in seen_keys:
                report.append(f"FAIL [{p}] duplicate lane record {key}")
                return 1
            seen_keys.add(key)
            line_d = f"{obj['lane']}:{obj['mode']}:{obj['digest']}\n"
            if obj.get("scope") == "common":
                cmap[key] = obj
                c_digest_acc.append(line_d)
                c_checks += int(obj["checks"])
            elif obj.get("scope") == "x64":
                xmap[key] = obj
                x_digest_acc.append(line_d)
                x_checks += int(obj["checks"])
            else:
                report.append(f"FAIL [{p}] invalid lane scope={obj.get('scope')} at {key}")
                return 1
        recomp_c = sha256_hex("".join(c_digest_acc))
        recomp_x = sha256_hex("".join(x_digest_acc)) if xmap else ""
        recomp_all = sha256_hex("".join(c_digest_acc + x_digest_acc))
        if recomp_c != hdr.get("commonDigest") or c_checks != hdr.get("commonChecks"):
            report.append(f"FAIL [{p}] commonDigest/commonChecks mismatch")
            return 1
        if recomp_x != hdr.get("x64Digest") or x_checks != hdr.get("x64Checks"):
            report.append(f"FAIL [{p}] x64Digest/x64Checks mismatch")
            return 1
        if recomp_all != hdr.get("s19aDigest"):
            report.append(f"FAIL [{p}] s19aDigest mismatch")
            return 1
        common_maps[p] = cmap
        x64_maps[p] = xmap
        report.append(
            f"[{p}] lanes schema=v2 arch={hdr['arch']} common={len(cmap)}({c_checks} chk) "
            f"x64={len(xmap)}({x_checks} chk) commonDigest={recomp_c[:16]} x64Digest={recomp_x[:16] or 'none'}"
        )

    ref_p = PLATFORMS[0]
    ref_c = common_maps[ref_p]
    for p in PLATFORMS[1:]:
        if headers[p]["commonDigest"] != headers[ref_p]["commonDigest"]:
            report.append(f"FAIL commonDigest mismatch {ref_p} vs {p}")
            fail = 1
        if headers[p]["commonChecks"] != headers[ref_p]["commonChecks"]:
            report.append(f"FAIL commonChecks mismatch {ref_p} vs {p}")
            fail = 1
        keys = sorted(set(ref_c) | set(common_maps[p]))
        diffs = [k for k in keys if ref_c.get(k) != common_maps[p].get(k)]
        report.append(f"COMMON_LANE_CMP {ref_p} vs {p}: diffs={len(diffs)} keys={len(keys)}")
        if diffs:
            report.append(f"  FIRST_DIFF: {diffs[0]}")
            fail = 1

    if headers["win64"]["x64Digest"] != headers["lx64_asan"]["x64Digest"]:
        report.append("FAIL x64Digest mismatch win64 vs lx64_asan")
        fail = 1
    if headers["win64"]["x64Checks"] != headers["lx64_asan"]["x64Checks"] or headers["win64"]["x64Checks"] == 0:
        report.append("FAIL x64Checks mismatch or zero on x64")
        fail = 1
    xk = sorted(set(x64_maps["win64"]) | set(x64_maps["lx64_asan"]))
    xdiffs = [k for k in xk if x64_maps["win64"].get(k) != x64_maps["lx64_asan"].get(k)]
    report.append(f"X64_LANE_CMP win64 vs lx64_asan: diffs={len(xdiffs)} keys={len(xk)}")
    if xdiffs:
        fail = 1
    if x64_maps["win32"] or x64_maps["lx86"]:
        report.append("FAIL unexpected x64 lanes present on x86")
        fail = 1
    return fail


def verify_path_evidence(path: pathlib.Path, manifest_contracts: dict) -> tuple[bool, str]:
    lines = load_lines(path)
    if not lines:
        return False, f"empty path evidence {path}"
    seen_records = set()
    for ln in lines:
        obj = json.loads(ln)
        for req_key in ("caseIndex", "mode", "liveGeneration", "activeTier", "expected", "observed"):
            if req_key not in obj:
                return False, f"missing key {req_key}"
        key = (obj["caseIndex"], obj["mode"], obj["transform"])
        if key in seen_records:
            return False, f"duplicate path record {key}"
        seen_records.add(key)
        mc = manifest_contracts.get(obj["caseIndex"], {}).get(obj["mode"])
        if mc is not None and obj["expected"] != mc:
            return False, f"expected contract mismatch at {key}"
        obs = obj["observed"]
        exp = obj["expected"]
        if exp["fallbackPolicy"] == "FORBIDDEN" and obs.get("bails"):
            return False, f"forbidden bail observed at {key}"
        if exp["fallbackPolicy"] == "REQUIRED" and not obs.get("bails"):
            return False, f"missing required bail at {key}"
        if obj["liveGeneration"] < 0:
            return False, f"invalid liveGeneration={obj['liveGeneration']} at {key}"
        if obj["mode"] == "m2" and obj["activeTier"] != 2:
            return False, f"invalid m2 activeTier={obj['activeTier']} at {key}"
        if obj["mode"] == "m3" and obj["activeTier"] == 2 and obj["liveGeneration"] < 1:
            return False, f"invalid m3 Tier2 liveGeneration={obj['liveGeneration']} at {key}"
        for ev in obs.get("bails", []):
            if not all(k in ev for k in ("siteId", "opcode", "reason")):
                return False, f"malformed bail event at {key}"
            if ev["reason"] in ("", "Unknown"):
                return False, f"invalid bail reason at {key}"
        for ev in obs.get("specHits", []):
            if not all(k in ev for k in ("siteId", "opcode")):
                return False, f"malformed specHit event at {key}"
    return True, f"records={len(seen_records)}"


def verify_all(fuzz_dir: pathlib.Path, expected_count: int, out_path: pathlib.Path | None) -> int:
    report = [f"=== CROSS-PLATFORM FUZZ VERIFICATION ({fuzz_dir.name}) ==="]
    fail = 0
    manifest_sources = {}
    manifest_contracts = {}
    traces = {}
    lanes_by_plat = {}

    for p in PLATFORMS:
        mp = fuzz_dir / f"{p}_2000_manifest.jsonl"
        tp = fuzz_dir / f"{p}_2000_traces.jsonl"
        lp = fuzz_dir / f"{p}_s19a_lanes.jsonl"
        pp = fuzz_dir / f"{p}_2000_paths.jsonl"
        for req in (mp, tp, lp, pp):
            if not req.is_file():
                report.append(f"FAIL missing file: {req}")
                fail = 1
        if fail:
            break
        buf = io.StringIO()
        with contextlib.redirect_stdout(buf), contextlib.redirect_stderr(buf):
            rc = vfm.verify_manifest(mp, expected_count)
        if rc != 0:
            report.append(f"FAIL [{p}] verify_fuzz_manifest failed: {buf.getvalue().strip()}")
            fail = 1
            break
        report.append(f"[{p}] {buf.getvalue().splitlines()[0]}")
        mlines = load_lines(mp)
        if p == PLATFORMS[0]:
            for ln in mlines[1:]:
                r = json.loads(ln)
                if r.get("type") == "case":
                    manifest_sources[r["caseIndex"]] = r["source"]
                    manifest_contracts[r["caseIndex"]] = r.get("expectedContracts", {})
        traces[p] = load_lines(tp)
        lanes_by_plat[p] = [json.loads(x) for x in load_lines(lp)]
        ok_p, msg_p = verify_path_evidence(pp, manifest_contracts)
        if not ok_p:
            report.append(f"FAIL [{p}] path evidence: {msg_p}")
            fail = 1
        else:
            report.append(f"[{p}] path_evidence PASS {msg_p}")

    if not fail:
        fail |= verify_lanes(lanes_by_plat, report)
        ref_hdr = traces["win64"][0]
        for p in PLATFORMS:
            if traces[p][0] != ref_hdr:
                report.append(f"FAIL trace header mismatch win64 vs {p}: {traces[p][0]}")
                fail = 1
        for pa, pb in (("win64", "lx64_asan"), ("win32", "lx86"), ("win64", "win32")):
            la, lb = traces[pa], traces[pb]
            if len(la) != len(lb):
                report.append(f"FAIL trace line count {pa}={len(la)} vs {pb}={len(lb)}")
                fail = 1
                continue
            auth_m0 = 0
            bad = 0
            for idx, (a, b) in enumerate(zip(la[1:], lb[1:]), start=1):
                if a == b:
                    continue
                if pa == "win64" and pb == "lx64_asan":
                    report.append(f"FAIL trace diff win64 vs lx64_asan at line {idx}: {a} vs {b}")
                    bad += 1
                else:
                    ok, reason = is_authorized_m0_1ulp_diff(a, b, manifest_sources)
                    if ok:
                        auth_m0 += 1
                    else:
                        report.append(f"FAIL unauthorized trace diff {pa} vs {pb} line {idx}: {reason}")
                        bad += 1
            report.append(f"TRACE_CMP {pa} vs {pb}: unauthorized={bad} authorized_m0_1ulp={auth_m0}")
            if bad:
                fail = 1

    report.append(f"OVERALL={'PASS' if fail == 0 else 'FAIL'}")
    text = "\n".join(report) + "\n"
    if out_path is not None:
        out_path.parent.mkdir(parents=True, exist_ok=True)
        out_path.write_text(text, encoding="utf-8")
    print(text)
    return fail


def run_self_test() -> int:
    # Build minimal valid synthetic 4-platform fixture and confirm 10 negative controls fail.
    src_f3 = (
        "float Entry(int n, float f) { Vector p(f, 1.0f, 1.0f); "
        "Vector q = p.Normalize(); float l = p.Length(); return sqrt(l); }"
    )
    cid_f3 = sha256_hex(vfm.canonicalize_source(src_f3))
    inp_d = sha256_hex("1:1065353216:1")
    ev_d = sha256_hex("2:0:0:0")
    corp_d = sha256_hex(f"0:{cid_f3}:{inp_d}:{ev_d}\n")
    contract_m2 = {
        "pathContract": "TIER2_LIVE_GEN",
        "fallbackPolicy": "FORBIDDEN",
        "allowDemotion": False,
        "expectedBailSites": [],
        "expectedSpecSites": [],
    }
    m_hdr = {
        "type": "header",
        "schema": "s18.8-manifest-v2",
        "rev": "s18.8-v3",
        "seed": 7,
        "count": 1,
        "corpusDigest": corp_d,
    }
    m_case = {
        "type": "case",
        "caseIndex": 0,
        "family": 3,
        "subcase": 1,
        "canonicalId": cid_f3,
        "inputDigest": inp_d,
        "eventSeqDigest": ev_d,
        "eventSeq": {
            "warmupCalls": 2,
            "exerciseReload": False,
            "exerciseFailedReload": False,
            "prePromotionOnly": False,
        },
        "expectedContracts": {"m2": contract_m2},
        "argN": 1,
        "argF": 1.0,
        "argFBits": 1065353216,
        "warmupArgN": 1,
        "source": src_f3,
    }
    t_hdr = f"#HL_FUZZ_TRACE|schema=2|rev=s18.8-v3|seed=7|count=1|mode=all|scope=base|corpus={corp_d}|build=OFF"
    t_m0 = "s18.8-v3|7|0|3|1|0|m0|st=0|ec=0|el=-3|ri=0|rf=1076547941|gs=83|tr=1:0:41:83:1076547941|arr=83|dtor="
    t_m0_1ulp = "s18.8-v3|7|0|3|1|0|m0|st=0|ec=0|el=-3|ri=0|rf=1076547942|gs=83|tr=1:0:41:83:1076547942|arr=83|dtor="
    t_m2 = "s18.8-v3|7|0|3|1|0|m2|st=0|ec=0|el=-3|ri=0|rf=1076547941|gs=83|tr=1:0:41:83:1076547941|arr=83|dtor="
    p_rec = {
        "caseIndex": 0,
        "family": 3,
        "subcase": 1,
        "transform": 0,
        "mode": "m2",
        "liveGeneration": 1,
        "activeTier": 2,
        "expected": contract_m2,
        "observed": {"t1": 0, "t2live": 1, "t2stale": 0, "demotions": 0, "bails": [], "specHits": [], "specMisses": []},
    }
    c_digest_base = sha256_hex("L9:m0:aaaa\n")
    x_digest_base = sha256_hex("L9_x64:m0:bbbb\n")

    def write_fixture(td: pathlib.Path, mutate=None):
        for plat in PLATFORMS:
            arch = EXPECTED_ARCH[plat]
            (td / f"{plat}_2000_manifest.jsonl").write_text(
                json.dumps(m_hdr) + "\n" + json.dumps(m_case) + "\n", encoding="utf-8"
            )
            m0_line = t_m0_1ulp if plat == "lx86" else t_m0
            (td / f"{plat}_2000_traces.jsonl").write_text("\n".join([t_hdr, m0_line, t_m2]) + "\n", encoding="utf-8")
            (td / f"{plat}_2000_paths.jsonl").write_text(json.dumps(p_rec) + "\n", encoding="utf-8")
            is_x64 = arch == "x64"
            l_hdr = {
                "type": "header",
                "schema": "s19a-lanes-v2",
                "arch": arch,
                "seed": 7,
                "lanes": 2 if is_x64 else 1,
                "commonLanes": 1,
                "x64Lanes": 1 if is_x64 else 0,
                "modes": 1,
                "commonChecks": 24,
                "x64Checks": 2 if is_x64 else 0,
                "commonDigest": c_digest_base,
                "x64Digest": x_digest_base if is_x64 else "",
                "s19aDigest": sha256_hex("L9:m0:aaaa\n" + ("L9_x64:m0:bbbb\n" if is_x64 else "")),
            }
            l_rows = [
                {
                    "type": "lane",
                    "lane": "L9",
                    "scope": "common",
                    "mode": "m0",
                    "checks": 24,
                    "digest": "aaaa",
                    "hasThinGuarded": False,
                    "usedSsaTier2": False,
                    "thinGuardedBails": 0,
                    "specHits": 0,
                    "specMisses": 0,
                    "demotions": 0,
                }
            ]
            if is_x64:
                l_rows.append(
                    {
                        "type": "lane",
                        "lane": "L9_x64",
                        "scope": "x64",
                        "mode": "m0",
                        "checks": 2,
                        "digest": "bbbb",
                        "hasThinGuarded": False,
                        "usedSsaTier2": False,
                        "thinGuardedBails": 0,
                        "specHits": 0,
                        "specMisses": 0,
                        "demotions": 0,
                    }
                )
            (td / f"{plat}_s19a_lanes.jsonl").write_text(
                "\n".join([json.dumps(l_hdr)] + [json.dumps(r) for r in l_rows]) + "\n", encoding="utf-8"
            )
        if mutate:
            mutate(td)

    def run_case(mutate=None) -> int:
        with tempfile.TemporaryDirectory() as td_s:
            td = pathlib.Path(td_s)
            write_fixture(td, mutate)
            buf = io.StringIO()
            with contextlib.redirect_stdout(buf), contextlib.redirect_stderr(buf):
                return verify_all(td, 1, None)

    assert run_case() == 0, "baseline valid synthetic fixture must pass"

    def m_del_trace(td):
        p = td / "win32_2000_traces.jsonl"
        p.write_text("\n".join([t_hdr, t_m0]) + "\n", encoding="utf-8")

    def m_dup_lane(td):
        p = td / "win64_s19a_lanes.jsonl"
        lns = p.read_text(encoding="utf-8").splitlines()
        p.write_text("\n".join(lns + [lns[1]]) + "\n", encoding="utf-8")

    def m_reorder_trace(td):
        p = td / "win32_2000_traces.jsonl"
        p.write_text("\n".join([t_hdr, t_m2, t_m0]) + "\n", encoding="utf-8")

    def m_bad_gen(td):
        bad = json.loads(json.dumps(p_rec))
        bad["liveGeneration"] = -1
        (td / "win64_2000_paths.jsonl").write_text(json.dumps(bad) + "\n", encoding="utf-8")

    def m_bad_bail_reason(td):
        bad = json.loads(json.dumps(p_rec))
        bad["observed"]["bails"] = [{"siteId": 1, "opcode": 10, "reason": "Unknown"}]
        (td / "win64_2000_paths.jsonl").write_text(json.dumps(bad) + "\n", encoding="utf-8")

    def m_bad_arch(td):
        p = td / "win64_s19a_lanes.jsonl"
        lns = p.read_text(encoding="utf-8").splitlines()
        h = json.loads(lns[0])
        h["arch"] = "x86"
        p.write_text("\n".join([json.dumps(h)] + lns[1:]) + "\n", encoding="utf-8")

    def m_bad_checks(td):
        p = td / "win32_s19a_lanes.jsonl"
        lns = p.read_text(encoding="utf-8").splitlines()
        h = json.loads(lns[0])
        h["commonChecks"] = 25
        p.write_text("\n".join([json.dumps(h)] + lns[1:]) + "\n", encoding="utf-8")

    def m_non_m0_diff(td):
        t_bad = t_m2.replace("rf=1076547941", "rf=1076547942").replace(":1076547941", ":1076547942")
        (td / "lx86_2000_traces.jsonl").write_text("\n".join([t_hdr, t_m0_1ulp, t_bad]) + "\n", encoding="utf-8")

    def m_m0_int_diff(td):
        t_bad = t_m0_1ulp.replace("gs=83", "gs=84")
        (td / "lx86_2000_traces.jsonl").write_text("\n".join([t_hdr, t_bad, t_m2]) + "\n", encoding="utf-8")

    def m_m0_2ulp(td):
        t_bad = t_m0_1ulp.replace("rf=1076547942", "rf=1076547943").replace(":1076547942", ":1076547943")
        (td / "lx86_2000_traces.jsonl").write_text("\n".join([t_hdr, t_bad, t_m2]) + "\n", encoding="utf-8")

    def m_m0_wrong_family(td):
        t_hdr_f0 = t_hdr
        t0 = t_m0.replace("|3|1|", "|0|0|")
        t1 = t_m0_1ulp.replace("|3|1|", "|0|0|")
        (td / "win32_2000_traces.jsonl").write_text("\n".join([t_hdr_f0, t0, t_m2]) + "\n", encoding="utf-8")
        (td / "lx86_2000_traces.jsonl").write_text("\n".join([t_hdr_f0, t1, t_m2]) + "\n", encoding="utf-8")

    for name, fn in (
        ("deleted_trace", m_del_trace),
        ("duplicate_lane", m_dup_lane),
        ("reordered_trace", m_reorder_trace),
        ("bad_generation", m_bad_gen),
        ("bad_bail_reason", m_bad_bail_reason),
        ("bad_arch_header", m_bad_arch),
        ("bad_checks_count", m_bad_checks),
        ("non_m0_diff", m_non_m0_diff),
        ("m0_int_diff", m_m0_int_diff),
        ("m0_2ulp_diff", m_m0_2ulp),
        ("m0_wrong_family", m_m0_wrong_family),
    ):
        assert run_case(fn) != 0, f"negative control {name} must fail"

    print("[verify_cross_platform_fuzz] SELF_TEST PASS (11 negative controls rejected)")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--fuzz-dir", type=pathlib.Path)
    ap.add_argument("--expected-count", type=int, default=2000)
    ap.add_argument("--out", type=pathlib.Path, default=None)
    ap.add_argument("--self-test", action="store_true")
    args = ap.parse_args()
    if args.self_test:
        rc = run_self_test()
        if rc != 0 or not args.fuzz_dir:
            return rc
    if not args.fuzz_dir:
        ap.error("--fuzz-dir is required")
    return verify_all(args.fuzz_dir, args.expected_count, args.out)


if __name__ == "__main__":
    sys.exit(main())
