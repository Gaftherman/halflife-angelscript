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
EXPECTED_MODES = ("m0", "m1", "m2", "m3")
ASBC_CALLINTF = 139
AUTHORIZED_M0_FLOAT_TOKENS = ("Normalize()", "Length()", "sqrt(")


def sha256_hex(text: str) -> str:
    return hashlib.sha256(text.encode("utf-8")).hexdigest()


def is_nonneg_int(v) -> bool:
    return type(v) is int and v >= 0


def build_expected_keys(expected_count: int) -> set[tuple[int, str, int]]:
    return {(i, m, 0) for i in range(expected_count) for m in EXPECTED_MODES}


def load_lines(path: pathlib.Path):
    return [ln for ln in path.read_text(encoding="utf-8").splitlines() if ln.strip()]


def parse_trace_header(line: str) -> dict:
    if not line.startswith("#HL_FUZZ_TRACE|"):
        raise ValueError(f"malformed trace header: {line}")
    kv = {}
    for part in line.split("|")[1:]:
        if "=" not in part:
            raise ValueError(f"malformed trace header token '{part}' in: {line}")
        k, v = part.split("=", 1)
        kv[k] = v
    return kv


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


def load_manifest_meta(path: pathlib.Path, expected_count: int) -> tuple[dict | None, str]:
    lines = load_lines(path)
    if not lines:
        return None, "empty manifest"
    hdr = json.loads(lines[0])
    cases = {}
    for ln in lines[1:]:
        r = json.loads(ln)
        if r.get("type") != "case":
            continue
        idx = r.get("caseIndex")
        if not is_nonneg_int(idx):
            return None, f"invalid caseIndex={idx}"
        ec = r.get("expectedContracts")
        if not isinstance(ec, dict):
            return None, f"missing expectedContracts at case {idx}"
        missing_modes = [m for m in EXPECTED_MODES if m not in ec]
        if missing_modes:
            return None, f"case {idx} missing expectedContracts modes {missing_modes}"
        cases[idx] = {
            "family": r["family"],
            "subcase": r["subcase"],
            "source": r["source"],
            "expectedContracts": ec,
        }
    expected_indices = set(range(expected_count))
    if set(cases.keys()) != expected_indices:
        return None, f"manifest case index set mismatch got={len(cases)} expected={expected_count}"
    return {
        "rev": str(hdr["rev"]),
        "seed": str(hdr["seed"]),
        "corpusDigest": str(hdr["corpusDigest"]),
        "cases": cases,
    }, ""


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


def verify_path_evidence(path: pathlib.Path, manifest_meta: dict, expected_count: int) -> tuple[bool, str]:
    lines = load_lines(path)
    if not lines:
        return False, f"empty path evidence {path}"
    expected_keys = build_expected_keys(expected_count)
    cases = manifest_meta["cases"]
    seen_records = set()
    req_top = (
        "caseIndex",
        "family",
        "subcase",
        "transform",
        "mode",
        "liveGeneration",
        "activeTier",
        "expected",
        "observed",
    )
    req_obs = ("t1", "t2live", "t2stale", "demotions", "bails", "specHits", "specMisses")

    for ln in lines:
        obj = json.loads(ln)
        if not isinstance(obj, dict):
            return False, "non-object path record"
        for req_key in req_top:
            if req_key not in obj:
                return False, f"missing key {req_key}"
        for int_key in ("caseIndex", "family", "subcase", "transform", "liveGeneration", "activeTier"):
            if not is_nonneg_int(obj[int_key]):
                return False, f"invalid integer {int_key}={obj[int_key]!r}"
        mode = obj["mode"]
        if mode not in EXPECTED_MODES:
            return False, f"invalid mode={mode!r}"
        key = (obj["caseIndex"], mode, obj["transform"])
        if key not in expected_keys:
            return False, f"unexpected path record key {key}"
        if key in seen_records:
            return False, f"duplicate path record {key}"
        seen_records.add(key)

        case_meta = cases[obj["caseIndex"]]
        if (obj["family"], obj["subcase"]) != (case_meta["family"], case_meta["subcase"]):
            return False, f"family/subcase mismatch at {key}"
        mc = case_meta["expectedContracts"].get(mode)
        if mc is None:
            return False, f"missing manifest contract at {key}"
        if obj["expected"] != mc:
            return False, f"expected contract mismatch at {key}"

        exp = obj["expected"]
        obs = obj["observed"]
        if not isinstance(exp, dict) or not isinstance(obs, dict):
            return False, f"expected/observed must be dicts at {key}"
        for rk in req_obs:
            if rk not in obs:
                return False, f"missing observed key {rk} at {key}"
        for ck in ("t1", "t2live", "t2stale", "demotions"):
            if not is_nonneg_int(obs[ck]):
                return False, f"invalid observed {ck}={obs[ck]!r} at {key}"
        for lk in ("bails", "specHits", "specMisses"):
            if not isinstance(obs[lk], list):
                return False, f"observed {lk} must be list at {key}"

        kind = exp.get("pathContract")
        policy = exp.get("fallbackPolicy")
        allow_demotion = exp.get("allowDemotion")
        if type(allow_demotion) is not bool:
            return False, f"invalid allowDemotion at {key}"
        if policy not in ("FORBIDDEN", "ALLOWED", "REQUIRED"):
            return False, f"invalid fallbackPolicy={policy!r} at {key}"

        # Allowed (mode, pathContract, activeTier, liveGeneration):
        # m0: M0_INTERP (tier=0, gen=0); m1: TIER1_OR_TIER2 (tier in {1,2}, gen=0);
        # m2: Tier 2 direct compile (tier=2, gen>=0); m3: TIER1_PREPROMO (tier=1, gen=0)
        # or promoted Tier 2 (tier=2, gen>=1).
        tier = obj["activeTier"]
        gen = obj["liveGeneration"]
        if mode == "m0":
            if kind != "M0_INTERP" or tier != 0 or gen != 0:
                return False, f"invalid m0 contract/tier/gen ({kind}, tier={tier}, gen={gen}) at {key}"
        elif mode == "m1":
            if kind != "TIER1_OR_TIER2" or tier not in (1, 2) or gen != 0:
                return False, f"invalid m1 contract/tier/gen ({kind}, tier={tier}, gen={gen}) at {key}"
        elif mode == "m2":
            if kind not in ("TIER2_LIVE_GEN", "TIER2_SPEC_HIT", "TIER2_SPEC_MISS") or tier != 2 or gen < 0:
                return False, f"invalid m2 contract/tier/gen ({kind}, tier={tier}, gen={gen}) at {key}"
        elif mode == "m3":
            if kind == "TIER1_PREPROMO":
                if tier != 1 or gen != 0:
                    return False, f"invalid m3 pre-promo tier/gen (tier={tier}, gen={gen}) at {key}"
            elif kind in ("TIER2_LIVE_GEN", "TIER2_SPEC_HIT", "TIER2_SPEC_MISS"):
                if tier != 2 or gen < 1:
                    return False, f"invalid m3 Tier2 tier/gen (tier={tier}, gen={gen}) at {key}"
            else:
                return False, f"invalid m3 pathContract={kind!r} at {key}"

        t1 = obs["t1"]
        t2live = obs["t2live"]
        t2stale = obs["t2stale"]
        demotions = obs["demotions"]
        bails = obs["bails"]
        spec_hits = obs["specHits"]
        spec_misses = obs["specMisses"]

        if not allow_demotion and demotions > 0:
            return False, f"unexpected demotion count={demotions} at {key}"

        if kind == "M0_INTERP":
            if t1 != 0 or t2live != 0 or t2stale != 0 or bails or spec_hits or spec_misses:
                return False, f"M0_INTERP contract violated at {key}"
        elif kind == "TIER1_PREPROMO":
            if t1 == 0 or t2live != 0 or t2stale != 0 or bails or spec_hits or spec_misses:
                return False, f"TIER1_PREPROMO contract violated at {key}"
        elif kind == "TIER1_OR_TIER2":
            if t1 == 0 and t2live == 0:
                return False, f"TIER1_OR_TIER2 missing Tier1/Tier2 entry at {key}"
            if t2stale > 0:
                return False, f"stale Tier2 entry t2stale={t2stale} at {key}"
        elif kind == "TIER2_LIVE_GEN":
            if t2stale > 0 or t2live == 0:
                return False, f"TIER2_LIVE_GEN violated (t2live={t2live}, t2stale={t2stale}) at {key}"
        elif kind == "TIER2_SPEC_HIT":
            if t2stale > 0 or t2live == 0 or len(spec_hits) == 0:
                return False, f"TIER2_SPEC_HIT violated at {key}"
        elif kind == "TIER2_SPEC_MISS":
            if t2stale > 0 or t2live == 0 or len(spec_misses) == 0:
                return False, f"TIER2_SPEC_MISS violated at {key}"
        else:
            return False, f"unknown pathContract={kind!r} at {key}"

        exp_bail_list = exp.get("expectedBailSites")
        if not isinstance(exp_bail_list, list):
            return False, f"expectedBailSites must be list at {key}"
        expected_bails: dict[tuple[int, int, str], bool] = {}
        for eb in exp_bail_list:
            if not isinstance(eb, dict):
                return False, f"malformed expectedBailSite at {key}"
            if not (
                is_nonneg_int(eb.get("siteId"))
                and is_nonneg_int(eb.get("opcode"))
                and isinstance(eb.get("reason"), str)
                and eb["reason"] not in ("", "Unknown")
                and type(eb.get("required")) is bool
            ):
                return False, f"invalid expectedBailSite entry at {key}"
            expected_bails[(eb["siteId"], eb["opcode"], eb["reason"])] = eb["required"]

        for ev in bails:
            if not isinstance(ev, dict):
                return False, f"malformed bail event at {key}"
            if not (
                is_nonneg_int(ev.get("siteId"))
                and is_nonneg_int(ev.get("opcode"))
                and isinstance(ev.get("reason"), str)
                and ev["reason"] not in ("", "Unknown")
            ):
                return False, f"invalid bail event at {key}"

        if policy == "FORBIDDEN":
            if bails:
                return False, f"forbidden bail observed at {key}"
        else:
            matched_required = False
            for ev in bails:
                bk = (ev["siteId"], ev["opcode"], ev["reason"])
                if bk not in expected_bails:
                    return False, f"undeclared bail event {bk} at {key}"
                if expected_bails[bk]:
                    matched_required = True
            if policy == "REQUIRED" and kind != "TIER1_OR_TIER2" and not matched_required:
                return False, f"missing required bail matching expectedBailSites at {key}"

        exp_spec_list = exp.get("expectedSpecSites")
        if not isinstance(exp_spec_list, list) or not all(is_nonneg_int(s) for s in exp_spec_list):
            return False, f"invalid expectedSpecSites at {key}"
        expected_spec_sites = set(exp_spec_list)
        for label, ev_list in (("specHit", spec_hits), ("specMiss", spec_misses)):
            for ev in ev_list:
                if not isinstance(ev, dict):
                    return False, f"malformed {label} event at {key}"
                sid = ev.get("siteId")
                opc = ev.get("opcode")
                if not (is_nonneg_int(sid) and is_nonneg_int(opc)):
                    return False, f"invalid {label} event at {key}"
                if opc != ASBC_CALLINTF or sid not in expected_spec_sites:
                    return False, f"unexpected {label} siteId={sid} opcode={opc} at {key}"

    if seen_records != expected_keys:
        missing = sorted(expected_keys - seen_records)
        extra = sorted(seen_records - expected_keys)
        parts = [f"path record set mismatch missing={len(missing)} extra={len(extra)}"]
        if missing:
            parts.append(f"first_missing={missing[0]}")
        if extra:
            parts.append(f"first_extra={extra[0]}")
        return False, " ".join(parts)

    return True, f"records={len(seen_records)}"


def verify_trace_completeness(
    plat: str, trace_lines: list[str], manifest_meta: dict, expected_count: int, report: list
) -> int:
    if not trace_lines:
        report.append(f"FAIL [{plat}] empty trace file")
        return 1
    try:
        hdr = parse_trace_header(trace_lines[0])
    except ValueError as exc:
        report.append(f"FAIL [{plat}] {exc}")
        return 1
    if (
        hdr.get("count") != str(expected_count)
        or hdr.get("corpus") != manifest_meta["corpusDigest"]
        or hdr.get("rev") != manifest_meta["rev"]
        or hdr.get("seed") != manifest_meta["seed"]
    ):
        report.append(f"FAIL [{plat}] trace header mismatch against manifest: {trace_lines[0]}")
        return 1
    expected_keys = build_expected_keys(expected_count)
    cases = manifest_meta["cases"]
    seen_keys = set()
    for idx, ln in enumerate(trace_lines[1:], start=1):
        try:
            tf = parse_trace_fields(ln)
        except ValueError as exc:
            report.append(f"FAIL [{plat}] trace line {idx}: {exc}")
            return 1
        if tf["rev"] != manifest_meta["rev"] or tf["seed"] != manifest_meta["seed"]:
            report.append(f"FAIL [{plat}] trace rev/seed mismatch at line {idx}")
            return 1
        key = (tf["caseIndex"], tf["mode"], tf["transform"])
        if key not in expected_keys:
            report.append(f"FAIL [{plat}] unexpected trace key {key} at line {idx}")
            return 1
        if key in seen_keys:
            report.append(f"FAIL [{plat}] duplicate trace key {key} at line {idx}")
            return 1
        cm = cases[tf["caseIndex"]]
        if (tf["family"], tf["subcase"]) != (cm["family"], cm["subcase"]):
            report.append(f"FAIL [{plat}] trace family/subcase mismatch at {key}")
            return 1
        seen_keys.add(key)
    if seen_keys != expected_keys:
        missing = sorted(expected_keys - seen_keys)
        extra = sorted(seen_keys - expected_keys)
        first_m = missing[0] if missing else None
        first_e = extra[0] if extra else None
        report.append(
            f"FAIL [{plat}] trace key set mismatch missing={len(missing)} extra={len(extra)} "
            f"first_missing={first_m} first_extra={first_e}"
        )
        return 1
    return 0


def verify_all(fuzz_dir: pathlib.Path, expected_count: int, out_path: pathlib.Path | None) -> int:
    report = [f"=== CROSS-PLATFORM FUZZ VERIFICATION ({fuzz_dir.name}) ==="]
    fail = 0
    ref_meta = None
    manifest_sources = {}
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
        meta, err_m = load_manifest_meta(mp, expected_count)
        if meta is None:
            report.append(f"FAIL [{p}] manifest metadata: {err_m}")
            fail = 1
            break
        if ref_meta is None:
            ref_meta = meta
            manifest_sources = {k: v["source"] for k, v in meta["cases"].items()}
        else:
            if (
                meta["corpusDigest"] != ref_meta["corpusDigest"]
                or meta["rev"] != ref_meta["rev"]
                or meta["seed"] != ref_meta["seed"]
                or meta["cases"] != ref_meta["cases"]
            ):
                report.append(f"FAIL [{p}] manifest differs from {PLATFORMS[0]}")
                fail = 1
                break
        traces[p] = load_lines(tp)
        lanes_by_plat[p] = [json.loads(x) for x in load_lines(lp)]
        ok_p, msg_p = verify_path_evidence(pp, meta, expected_count)
        if not ok_p:
            report.append(f"FAIL [{p}] path evidence: {msg_p}")
            fail = 1
        else:
            report.append(f"[{p}] path_evidence PASS {msg_p}")
        fail |= verify_trace_completeness(p, traces[p], meta, expected_count, report)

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
    def make_contract(kind, policy, allow_dem=False, bail_sites=None, spec_sites=None):
        return {
            "pathContract": kind,
            "fallbackPolicy": policy,
            "allowDemotion": allow_dem,
            "expectedBailSites": bail_sites if bail_sites is not None else [],
            "expectedSpecSites": spec_sites if spec_sites is not None else [],
        }

    src_f3 = (
        "float Entry(int n, float f) { Vector p(f, 1.0f, 1.0f); "
        "Vector q = p.Normalize(); float l = p.Length(); return sqrt(l); }"
    )
    src_f1 = "int Entry(int n, float f) { return n + 3; }"
    src_f7 = "int Entry(int n, float f) { return n * 2 + 1; }"

    c0_contracts = {
        "m0": make_contract("M0_INTERP", "FORBIDDEN"),
        "m1": make_contract("TIER1_OR_TIER2", "FORBIDDEN"),
        "m2": make_contract("TIER2_LIVE_GEN", "FORBIDDEN"),
        "m3": make_contract("TIER1_PREPROMO", "FORBIDDEN"),
    }
    c1_bails = [{"siteId": 50, "opcode": 186, "reason": "SpeculativeGuardColdBail", "required": False}]
    c1_contracts = {
        "m0": make_contract("M0_INTERP", "FORBIDDEN"),
        "m1": make_contract("TIER1_OR_TIER2", "ALLOWED", bail_sites=c1_bails, spec_sites=[55]),
        "m2": make_contract("TIER2_SPEC_HIT", "ALLOWED", bail_sites=c1_bails, spec_sites=[55]),
        "m3": make_contract("TIER2_SPEC_MISS", "ALLOWED", spec_sites=[66]),
    }
    c2_bails = [{"siteId": 3, "opcode": 189, "reason": "RareOpcodeVmBail", "required": True}]
    c2_contracts = {
        "m0": make_contract("M0_INTERP", "FORBIDDEN"),
        "m1": make_contract("TIER1_OR_TIER2", "ALLOWED", bail_sites=c2_bails),
        "m2": make_contract("TIER2_LIVE_GEN", "REQUIRED", bail_sites=c2_bails),
        "m3": make_contract("TIER2_LIVE_GEN", "REQUIRED", allow_dem=True, bail_sites=c2_bails),
    }

    case_specs = [
        (0, 3, 1, src_f3, c0_contracts, 1, 1065353216, 1, 2),
        (1, 1, 0, src_f1, c1_contracts, 2, 1073741824, 2, 4),
        (2, 7, 0, src_f7, c2_contracts, 3, 1077936128, 3, 6),
    ]

    m_cases = []
    corp_lines = []
    for idx, fam, sub, src, contracts, arg_n, arg_fb, warm_n, warm_calls in case_specs:
        cid = sha256_hex(vfm.canonicalize_source(src))
        inp_d = sha256_hex(f"{arg_n}:{arg_fb}:{warm_n}")
        ev_d = sha256_hex(f"{warm_calls}:0:0:0")
        corp_lines.append(f"{idx}:{cid}:{inp_d}:{ev_d}\n")
        m_cases.append(
            {
                "type": "case",
                "caseIndex": idx,
                "family": fam,
                "subcase": sub,
                "canonicalId": cid,
                "inputDigest": inp_d,
                "eventSeqDigest": ev_d,
                "eventSeq": {
                    "warmupCalls": warm_calls,
                    "exerciseReload": False,
                    "exerciseFailedReload": False,
                    "prePromotionOnly": False,
                },
                "expectedContracts": contracts,
                "argN": arg_n,
                "argF": 1.0,
                "argFBits": arg_fb,
                "warmupArgN": warm_n,
                "source": src,
            }
        )
    corp_d = sha256_hex("".join(corp_lines))
    m_hdr = {
        "type": "header",
        "schema": "s18.8-manifest-v2",
        "rev": "s18.8-v3",
        "seed": 7,
        "count": 3,
        "corpusDigest": corp_d,
    }
    t_hdr = f"#HL_FUZZ_TRACE|schema=2|rev=s18.8-v3|seed=7|count=3|mode=all|scope=base|corpus={corp_d}|build=OFF"

    def trace_line(idx, fam, sub, mode, rf=1076547941, gs=83):
        return (
            f"s18.8-v3|7|{idx}|{fam}|{sub}|0|{mode}|st=0|ec=0|el=-3|ri=0|rf={rf}|gs={gs}"
            f"|tr=1:0:41:83:{rf}|arr=83|dtor="
        )

    def path_rec(idx, fam, sub, mode, gen, tier, contract, t1=0, t2live=0, t2stale=0, dem=0, bails=None, sh=None, sm=None):
        return {
            "caseIndex": idx,
            "family": fam,
            "subcase": sub,
            "transform": 0,
            "mode": mode,
            "liveGeneration": gen,
            "activeTier": tier,
            "expected": contract,
            "observed": {
                "t1": t1,
                "t2live": t2live,
                "t2stale": t2stale,
                "demotions": dem,
                "bails": bails if bails is not None else [],
                "specHits": sh if sh is not None else [],
                "specMisses": sm if sm is not None else [],
            },
        }

    base_paths = [
        path_rec(0, 3, 1, "m0", 0, 0, c0_contracts["m0"]),
        path_rec(0, 3, 1, "m1", 0, 1, c0_contracts["m1"], t1=1),
        path_rec(0, 3, 1, "m2", 0, 2, c0_contracts["m2"], t2live=1),
        path_rec(0, 3, 1, "m3", 0, 1, c0_contracts["m3"], t1=1),
        path_rec(1, 1, 0, "m0", 0, 0, c1_contracts["m0"]),
        path_rec(1, 1, 0, "m1", 0, 2, c1_contracts["m1"], t2live=1),
        path_rec(1, 1, 0, "m2", 0, 2, c1_contracts["m2"], t2live=2, sh=[{"siteId": 55, "opcode": 139}]),
        path_rec(1, 1, 0, "m3", 1, 2, c1_contracts["m3"], t2live=2, sm=[{"siteId": 66, "opcode": 139}]),
        path_rec(2, 7, 0, "m0", 0, 0, c2_contracts["m0"]),
        path_rec(2, 7, 0, "m1", 0, 2, c2_contracts["m1"], t2live=1),
        path_rec(
            2, 7, 0, "m2", 0, 2, c2_contracts["m2"], t2live=1, bails=[{"siteId": 3, "opcode": 189, "reason": "RareOpcodeVmBail"}]
        ),
        path_rec(
            2, 7, 0, "m3", 1, 2, c2_contracts["m3"], t2live=2, dem=1, bails=[{"siteId": 3, "opcode": 189, "reason": "RareOpcodeVmBail"}]
        ),
    ]

    def build_traces(plat):
        lines = [t_hdr]
        for idx, fam, sub, *_ in case_specs:
            for mode in EXPECTED_MODES:
                rf = 1076547942 if (plat == "lx86" and idx == 0 and mode == "m0") else 1076547941
                lines.append(trace_line(idx, fam, sub, mode, rf=rf))
        return lines

    c_digest_base = sha256_hex("L9:m0:aaaa\n")
    x_digest_base = sha256_hex("L9_x64:m0:bbbb\n")

    def write_fixture(td: pathlib.Path, mutate=None):
        for plat in PLATFORMS:
            arch = EXPECTED_ARCH[plat]
            (td / f"{plat}_2000_manifest.jsonl").write_text(
                "\n".join([json.dumps(m_hdr)] + [json.dumps(c) for c in m_cases]) + "\n", encoding="utf-8"
            )
            (td / f"{plat}_2000_traces.jsonl").write_text("\n".join(build_traces(plat)) + "\n", encoding="utf-8")
            (td / f"{plat}_2000_paths.jsonl").write_text(
                "\n".join(json.dumps(r) for r in base_paths) + "\n", encoding="utf-8"
            )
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
                return verify_all(td, 3, None)

    def edit_paths(plat, fn):
        def _mut(td):
            p = td / f"{plat}_2000_paths.jsonl"
            rows = [json.loads(x) for x in load_lines(p)]
            rows = fn(rows)
            p.write_text("\n".join(json.dumps(r) for r in rows) + "\n", encoding="utf-8")

        return _mut

    def find_row(rows, idx, mode):
        for r in rows:
            if r["caseIndex"] == idx and r["mode"] == mode:
                return r
        raise KeyError((idx, mode))

    assert run_case() == 0, "baseline valid synthetic fixture must pass"

    def pos_m3_gen2(rows):
        find_row(rows, 2, "m3")["liveGeneration"] = 2
        return rows

    assert run_case(edit_paths("win64", pos_m3_gen2)) == 0, "positive m3 liveGeneration=2 must pass"

    def m_del_last_path(rows):
        return rows[:-1]

    def m_bail_site_999999(rows):
        find_row(rows, 2, "m2")["observed"]["bails"][0]["siteId"] = 999999
        return rows

    def m_extra_unknown_path(rows):
        extra = json.loads(json.dumps(rows[0]))
        extra["caseIndex"] = 99
        rows.append(extra)
        return rows

    def m_dup_path(rows):
        rows.append(json.loads(json.dumps(rows[0])))
        return rows

    def m_bail_wrong_opcode(rows):
        find_row(rows, 2, "m2")["observed"]["bails"][0]["opcode"] = 190
        return rows

    def m_bail_wrong_reason(rows):
        find_row(rows, 2, "m2")["observed"]["bails"][0]["reason"] = "SpeculativeGuardColdBail"
        return rows

    def m_bail_unknown_reason(rows):
        find_row(rows, 2, "m2")["observed"]["bails"][0]["reason"] = "Unknown"
        return rows

    def m_missing_required_bail(rows):
        find_row(rows, 2, "m2")["observed"]["bails"] = []
        return rows

    def m_forbidden_bail(rows):
        find_row(rows, 0, "m2")["observed"]["bails"] = [{"siteId": 1, "opcode": 10, "reason": "RareOpcodeVmBail"}]
        return rows

    def m_t2stale_nonzero(rows):
        find_row(rows, 0, "m2")["observed"]["t2stale"] = 1
        return rows

    def m_missing_required_t2live(rows):
        find_row(rows, 0, "m2")["observed"]["t2live"] = 0
        return rows

    def m_spec_hit_missing(rows):
        find_row(rows, 1, "m2")["observed"]["specHits"] = []
        return rows

    def m_spec_hit_wrong_site(rows):
        find_row(rows, 1, "m2")["observed"]["specHits"] = [{"siteId": 999, "opcode": 139}]
        return rows

    def m_spec_hit_wrong_opcode(rows):
        find_row(rows, 1, "m2")["observed"]["specHits"] = [{"siteId": 55, "opcode": 140}]
        return rows

    def m_spec_miss_missing(rows):
        find_row(rows, 1, "m3")["observed"]["specMisses"] = []
        return rows

    def m_spec_miss_wrong_site(rows):
        find_row(rows, 1, "m3")["observed"]["specMisses"] = [{"siteId": 999, "opcode": 139}]
        return rows

    def m_unauthorized_demotion(rows):
        find_row(rows, 0, "m2")["observed"]["demotions"] = 1
        return rows

    def m_m0_jit_entry(rows):
        find_row(rows, 0, "m0")["observed"]["t1"] = 1
        return rows

    def m_m3_prepromo_t2_entry(rows):
        find_row(rows, 0, "m3")["observed"]["t2live"] = 1
        return rows

    def m_bad_gen_negative(rows):
        find_row(rows, 0, "m2")["liveGeneration"] = -1
        return rows

    def m_bad_m3_promoted_gen0(rows):
        find_row(rows, 2, "m3")["liveGeneration"] = 0
        return rows

    def m_bad_m3_prepromo_gen1(rows):
        find_row(rows, 0, "m3")["liveGeneration"] = 1
        return rows

    def m_bad_m2_active_tier1(rows):
        find_row(rows, 0, "m2")["activeTier"] = 1
        return rows

    def m_del_trace_single(td):
        p = td / "win32_2000_traces.jsonl"
        lns = load_lines(p)
        p.write_text("\n".join(lns[:-1]) + "\n", encoding="utf-8")

    def m_del_same_trace_all(td):
        for plat in PLATFORMS:
            p = td / f"{plat}_2000_traces.jsonl"
            lns = load_lines(p)
            p.write_text("\n".join(lns[:-1]) + "\n", encoding="utf-8")

    def m_extra_unknown_trace(td):
        extra = trace_line(99, 3, 1, "m0")
        for plat in PLATFORMS:
            p = td / f"{plat}_2000_traces.jsonl"
            lns = load_lines(p)
            p.write_text("\n".join(lns + [extra]) + "\n", encoding="utf-8")

    def m_reorder_trace(td):
        p = td / "win32_2000_traces.jsonl"
        lns = load_lines(p)
        lns[1], lns[2] = lns[2], lns[1]
        p.write_text("\n".join(lns) + "\n", encoding="utf-8")

    def m_dup_lane(td):
        p = td / "win64_s19a_lanes.jsonl"
        lns = load_lines(p)
        p.write_text("\n".join(lns + [lns[1]]) + "\n", encoding="utf-8")

    def m_bad_arch(td):
        p = td / "win64_s19a_lanes.jsonl"
        lns = load_lines(p)
        h = json.loads(lns[0])
        h["arch"] = "x86"
        p.write_text("\n".join([json.dumps(h)] + lns[1:]) + "\n", encoding="utf-8")

    def m_bad_checks(td):
        p = td / "win32_s19a_lanes.jsonl"
        lns = load_lines(p)
        h = json.loads(lns[0])
        h["commonChecks"] = 25
        p.write_text("\n".join([json.dumps(h)] + lns[1:]) + "\n", encoding="utf-8")

    def m_non_m0_diff(td):
        p = td / "lx86_2000_traces.jsonl"
        lns = load_lines(p)
        lns[3] = lns[3].replace("rf=1076547941", "rf=1076547942").replace(":1076547941", ":1076547942")
        p.write_text("\n".join(lns) + "\n", encoding="utf-8")

    def m_m0_int_diff(td):
        p = td / "lx86_2000_traces.jsonl"
        lns = load_lines(p)
        lns[1] = lns[1].replace("gs=83", "gs=84")
        p.write_text("\n".join(lns) + "\n", encoding="utf-8")

    def m_m0_2ulp(td):
        p = td / "lx86_2000_traces.jsonl"
        lns = load_lines(p)
        lns[1] = lns[1].replace("rf=1076547942", "rf=1076547943").replace(":1076547942", ":1076547943")
        p.write_text("\n".join(lns) + "\n", encoding="utf-8")

    def m_m0_wrong_family(td):
        for plat, rf in (("win32", 1076547941), ("lx86", 1076547942)):
            mp = td / f"{plat}_2000_manifest.jsonl"
            ml = [json.loads(x) for x in load_lines(mp)]
            ml[1]["family"] = 0
            ml[1]["subcase"] = 0
            mp.write_text("\n".join(json.dumps(x) for x in ml) + "\n", encoding="utf-8")
            tp = td / f"{plat}_2000_traces.jsonl"
            tl = load_lines(tp)
            tl[1] = tl[1].replace("|3|1|", "|0|0|")
            tp.write_text("\n".join(tl) + "\n", encoding="utf-8")

    negative_controls = (
        ("deleted_last_path_record", edit_paths("win64", m_del_last_path)),
        ("bail_site_id_999999", edit_paths("win64", m_bail_site_999999)),
        ("extra_unknown_path_record", edit_paths("win64", m_extra_unknown_path)),
        ("duplicate_path_record", edit_paths("win64", m_dup_path)),
        ("bail_wrong_opcode", edit_paths("win64", m_bail_wrong_opcode)),
        ("bail_wrong_reason", edit_paths("win64", m_bail_wrong_reason)),
        ("bail_unknown_reason", edit_paths("win64", m_bail_unknown_reason)),
        ("missing_required_bail", edit_paths("win64", m_missing_required_bail)),
        ("forbidden_bail_present", edit_paths("win64", m_forbidden_bail)),
        ("t2stale_nonzero", edit_paths("win64", m_t2stale_nonzero)),
        ("missing_required_t2live", edit_paths("win64", m_missing_required_t2live)),
        ("spec_hit_missing", edit_paths("win64", m_spec_hit_missing)),
        ("spec_hit_wrong_site", edit_paths("win64", m_spec_hit_wrong_site)),
        ("spec_hit_wrong_opcode", edit_paths("win64", m_spec_hit_wrong_opcode)),
        ("spec_miss_missing", edit_paths("win64", m_spec_miss_missing)),
        ("spec_miss_wrong_site", edit_paths("win64", m_spec_miss_wrong_site)),
        ("unauthorized_demotion", edit_paths("win64", m_unauthorized_demotion)),
        ("m0_jit_entry", edit_paths("win64", m_m0_jit_entry)),
        ("m3_prepromo_t2_entry", edit_paths("win64", m_m3_prepromo_t2_entry)),
        ("bad_generation_negative", edit_paths("win64", m_bad_gen_negative)),
        ("bad_m3_promoted_gen0", edit_paths("win64", m_bad_m3_promoted_gen0)),
        ("bad_m3_prepromo_gen1", edit_paths("win64", m_bad_m3_prepromo_gen1)),
        ("bad_m2_active_tier1", edit_paths("win64", m_bad_m2_active_tier1)),
        ("deleted_trace_single_platform", m_del_trace_single),
        ("deleted_same_trace_all_platforms", m_del_same_trace_all),
        ("extra_unknown_trace", m_extra_unknown_trace),
        ("reordered_trace", m_reorder_trace),
        ("duplicate_lane", m_dup_lane),
        ("bad_arch_header", m_bad_arch),
        ("bad_checks_count", m_bad_checks),
        ("non_m0_diff", m_non_m0_diff),
        ("m0_int_diff", m_m0_int_diff),
        ("m0_2ulp_diff", m_m0_2ulp),
        ("m0_wrong_family", m_m0_wrong_family),
    )

    for name, fn in negative_controls:
        assert run_case(fn) != 0, f"negative control {name} must fail"

    print(f"[verify_cross_platform_fuzz] SELF_TEST PASS ({len(negative_controls)} negative controls rejected)")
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
