"""Performance evidence for the release gate: ``perf.*`` as ``ds1edit.case/1``.

``release-core.json`` requires five performance cases on every platform
(requirement R9). This turns what was measured on the candidate into them:

    python -m scripts.equivalence.perf_cases \\
        --manifest candidate-macos-arm64.json \\
        --records tmp/perf-run --fps-summary tmp/fps-run/summary.json \\
        --switch-summary tmp/switch-run/summary.json --out tmp/perf-cases

``--records`` is a ``benchmarks.py run`` output directory, ``--fps-summary``
an ``fps_test.py`` summary and ``--switch-summary`` a ``switch_test.py`` one, all run against the candidate's own package.

=================  ==========================================================
Case               Evidence
=================  ==========================================================
perf.first-open    benchmark ``map-open-headless:*``: process start, archive
                   open, palette and tile load, headless render, exit
perf.decode-repeat benchmark ``export-raw-*``: the editor decoding real DT1
                   and DCC assets. The ``decode-*-probe`` workloads run a test
                   probe that is not in the package, so they cannot be bound
                   to the candidate and are left out.
perf.export-repeat benchmark ``export-compose-*``: layered composition and APNG
perf.shutdown      ``fps_test`` windowed selftests: the editor's own
                   ``selftest: shutdown N ms`` line, every run
perf.map-switch    ``switch_test``: the editor's own time for each area-browser
                   switch, several per session, every run
=================  ==========================================================

An entry with nothing measured gets **no** case file, only a printed reason,
so the gate sees it as ``missing``. A waiver excuses ``missing`` cleanly; a
written ``not_run`` case would also carry consequences of having measured
nothing (no executable, no comparison) that a waiver does not excuse.

Nothing here decides that a time is good. ``coverage.comparison`` is:

* ``baseline`` when no baseline exists for the platform: this run is the
  first record, and it is the baseline from now on.
* ``unreviewed`` when one exists and every workload compares like for like.
  The gate then needs a maintainer's ``performance`` disposition for the case.
* ``incomparable`` when any workload does not compare. That also needs a
  disposition, or a run that does compare.

``within_budget`` is never emitted: no reviewed budget exists.

Every record must have measured an executable the candidate manifest names
(the ``bin/`` builds or, through ``qualify.packaged_executables``, the binaries
inside the package). Anything else is refused and nothing is written: a
measurement of some other binary is not evidence about this candidate.

Exit status: 0 every entry has a ``pass`` case, 1 some case is not ``pass`` or
some entry has none (what was measured is still written), 2 invalid or
unbindable inputs (nothing is written).
"""

from __future__ import annotations

import argparse
import json
import re
import statistics
import sys
from pathlib import Path

try:
    from . import contracts as C
    from . import benchmarks as B
    from . import qualify as Q
    from ..perf import switch_test as SW
except ImportError:  # pragma: no cover - run as a plain script
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    from scripts.equivalence import contracts as C  # type: ignore
    from scripts.equivalence import benchmarks as B  # type: ignore
    from scripts.equivalence import qualify as Q  # type: ignore
    from scripts.perf import switch_test as SW  # type: ignore

TOOL = "perf_cases/1"
LANE = "performance"
REPO = Path(__file__).resolve().parents[2]
BASELINES = REPO / "test" / "equivalence" / "performance-baselines"
FPS_BASELINES = REPO / "test" / "equivalence" / "profiles"

#: case name -> benchmark workload ids it is made of
BENCHMARK_CASES = {
    "first-open": re.compile(r"^map-open-headless:"),
    "decode-repeat": re.compile(r"^export-raw-"),
    "export-repeat": re.compile(r"^export-compose-"),
}
CASE_NAMES = ("first-open", "map-switch", "decode-repeat", "export-repeat", "shutdown")


class PerfCaseError(Exception):
    """Inputs that cannot become evidence about this candidate."""


# ---------------------------------------------------------------------------
# Inputs
# ---------------------------------------------------------------------------

def load_manifest(path: Path) -> dict:
    m = C.load_json_object(Path(path))
    if m.get("schema") != Q.PLATFORM_MANIFEST_SCHEMA:
        raise PerfCaseError("%s is not a %s" % (path, Q.PLATFORM_MANIFEST_SCHEMA))
    try:
        C._check_digest(m, "manifest")
    except C.ValidationError as exc:
        raise PerfCaseError("manifest %s: %s" % (path, exc)) from exc
    for field in ("platform", "source", "build", "package", "executables"):
        if field not in m:
            raise PerfCaseError("manifest %s has no %r" % (path, field))
    return m


def load_records(directory: Path) -> dict:
    """``{workload_id: record}`` from a benchmarks run directory."""
    out = {}
    for f in sorted(Path(directory).glob("*.json")):
        try:
            rec = json.loads(f.read_text(encoding="utf-8"))
        except (OSError, ValueError) as exc:
            raise PerfCaseError("unreadable record %s: %s" % (f, exc)) from exc
        if not isinstance(rec, dict) or rec.get("schema") != B.SCHEMA:
            continue  # summary.json and the like
        wid = rec.get("workload_id")
        if not isinstance(wid, str) or not wid:
            raise PerfCaseError("record %s has no workload_id" % f)
        if wid in out:
            raise PerfCaseError("two records for workload %r" % wid)
        out[wid] = rec
    return out


def _record_exe(rec: dict):
    return ((((rec.get("identity") or {}).get("before") or {}).get("build") or {})
            .get("exe_sha256"))


def _bind(sha, manifest: dict, what: str) -> str:
    """The manifest name of executable ``sha``, or refuse."""
    names = [n for n, h in manifest["executables"].items() if h == sha]
    if not names:
        raise PerfCaseError(
            "%s measured executable %s, which is not one of the candidate's %s "
            "executables. Run it against the candidate's own package." %
            (what, sha, manifest["platform"]))
    return sorted(names)[0]


# ---------------------------------------------------------------------------
# Comparison
# ---------------------------------------------------------------------------

def _aggregate(per: dict) -> str:
    statuses = set(per.values())
    if not statuses:
        return "baseline"
    if "incomparable" in statuses:
        return "incomparable"
    return "unreviewed"


def compare_benchmarks(records: dict, baseline_dir) -> tuple:
    """(comparison, {workload: detail}) against ``baseline_dir``, if it exists."""
    if baseline_dir is None or not Path(baseline_dir).is_dir():
        return "baseline", {}
    base = load_records(Path(baseline_dir))
    per, detail = {}, {}
    for wid, rec in records.items():
        ref = base.get(wid)
        if ref is None:
            per[wid] = "incomparable"
            detail[wid] = {"status": "incomparable", "reasons": ["no baseline record"]}
            continue
        res = B.compare_records(ref, rec)
        per[wid] = res["status"]
        detail[wid] = {k: res[k] for k in ("status", "reasons", "median_ratio",
                                           "distributions_overlap") if k in res}
    return _aggregate(per), detail


def compare_shutdown(summary: dict, baseline) -> tuple:
    """Compare shutdown medians with an fps baseline of the same host and build."""
    if baseline is None:
        return "baseline", {}
    bh, h = baseline.get("host") or {}, summary.get("host") or {}
    same_host = bh.get("host_class") == h.get("host_class") and bh.get("gpu") == h.get("gpu")
    per, detail = {}, {}
    for c in summary["cases"]:
        ref = (baseline.get("cases") or {}).get(c["key"]) or {}
        old, cur = ref.get("shutdown_ms"), c["summary"].get("shutdown_ms")
        if not ref or old is None:
            # This case was never recorded with a shutdown time: nothing to compare.
            continue
        if not same_host or ref.get("build") != c["summary"].get("build") or cur is None:
            per[c["key"]] = "incomparable"
            detail[c["key"]] = {"status": "incomparable"}
            continue
        per[c["key"]] = "unreviewed"
        detail[c["key"]] = {"status": "unreviewed", "baseline_ms": old, "candidate_ms": cur,
                            "median_ratio": (cur / old) if old else None}
    return _aggregate(per), detail


# ---------------------------------------------------------------------------
# Cases
# ---------------------------------------------------------------------------

def _provenance(manifest: dict, exe_name, extra: dict) -> dict:
    cand = {"source_state": dict(manifest["source"]), "build": dict(manifest["build"]),
            "packages": [manifest["package"]["sha256"]]}
    if exe_name is not None:
        cand["executable"] = {"name": exe_name,
                              "sha256": manifest["executables"][exe_name]}
    prov = {"candidate": cand, "tool": TOOL}
    prov.update(extra)
    return prov


def _case(name, manifest, status, *, coverage, failures=(), limitations=(),
          exe_name=None, evidence=None) -> dict:
    cov = {"distinct_inputs_compared": 0, "uncovered_required_axes": []}
    cov.update(coverage)
    return {
        "schema": C.CASE_SCHEMA, "id": "perf." + name, "lane": LANE,
        "platform": manifest["platform"], "required": True, "status": status,
        "success_outcome": "pass", "contract_digest": None, "baseline_digest": None,
        "input_sha256": None, "expected_sha256": None,
        "actual_sha256": C.canonical_digest({"v": evidence}) if evidence else None,
        "coverage": cov, "failures": list(failures),
        "provenance": _provenance(manifest, exe_name, {"evidence": evidence or {}}),
        "limitations": list(limitations),
    }


def _status_from_records(recs: list) -> tuple:
    """(case status, failures) from benchmark record statuses."""
    failures = []
    worst = "pass"
    for r in recs:
        st = r.get("status")
        if st == "pass":
            continue
        if st == "partial":
            worst = "partial" if worst == "pass" else worst
            failures.append({"kind": "partial", "detail": "%s: %s" % (
                r["workload_id"], ", ".join(r.get("flags") or []) or "partial")})
        else:
            worst = "mismatch"
            failures.append({"kind": st or "unknown", "detail": "%s: record status %r"
                             % (r["workload_id"], st)})
    return worst, failures


def benchmark_case(name: str, records: dict, manifest: dict, baseline_dir) -> dict:
    pick = {w: r for w, r in records.items() if BENCHMARK_CASES[name].match(w)}
    if not pick:
        raise _NotMeasured("no %s workload record" % BENCHMARK_CASES[name].pattern)
    exes = {}
    for w, r in pick.items():
        exes[w] = _bind(_record_exe(r), manifest, "workload %r" % w)
    if len(set(exes.values())) != 1:
        raise PerfCaseError("perf.%s mixes executables: %s" % (name, exes))
    exe_name = next(iter(exes.values()))
    status, failures = _status_from_records(list(pick.values()))
    comparison, detail = compare_benchmarks(pick, baseline_dir)
    workloads = {}
    for w, r in sorted(pick.items()):
        res = r.get("resources") or {}
        workloads[w] = {
            "median_s": (r.get("stats") or {}).get("median"),
            "p90_s": (r.get("stats") or {}).get("p90"),
            "n": (r.get("stats") or {}).get("n"),
            "cold_median_s": (r.get("cold_stats") or {}).get("median"),
            "status": r.get("status"),
            "peak_resources": {k: max(v) for k, v in (res.get("series") or {}).items() if v},
            "record_sha256": C.payload_sha256(r),
        }
    limitations = ["wall time of whole processes, one per run; host load is not controlled"]
    if name == "decode-repeat":
        limitations.append("decode is measured through export-raw, which also writes "
                           "PNGs; the probe-only decode workloads are not candidate "
                           "executables and are not counted")
    return _case(name, manifest, status, exe_name=exe_name, failures=failures,
                 limitations=limitations,
                 coverage={"distinct_inputs_compared": len(pick), "comparison": comparison,
                           "comparison_detail": detail, "workloads": workloads},
                 evidence={"workloads": sorted(pick)})


def shutdown_case(summary, manifest: dict, fps_baseline) -> dict:
    if summary is None:
        raise _NotMeasured("no fps_test summary given")
    exe_name = _bind(summary.get("exe_sha256"), manifest, "fps_test summary")
    times, failures = [], []
    for c in summary.get("cases") or []:
        for i, r in enumerate(c.get("runs_detail") or []):
            if r.get("exit_code") != 0 or r.get("timed_out"):
                failures.append({"kind": "exit", "detail": "%s run %d: exit %r%s" % (
                    c["key"], i + 1, r.get("exit_code"),
                    ", timed out" if r.get("timed_out") else "")})
            elif r.get("shutdown_ms") is None:
                failures.append({"kind": "missing", "detail": "%s run %d printed no "
                                 "shutdown time" % (c["key"], i + 1)})
            else:
                times.append(r["shutdown_ms"])
    if not summary.get("cases"):
        status = "not_run"
        failures.append({"kind": "not_run", "detail": "the summary holds no cases"})
    elif any(f["kind"] == "exit" for f in failures):
        status = "mismatch"
    elif failures:
        status = "partial"
    else:
        status = "pass"
    comparison, detail = compare_shutdown(summary, fps_baseline)
    cases = {c["key"]: c["summary"].get("shutdown_ms") for c in summary.get("cases") or []}
    return _case("shutdown", manifest, status, exe_name=exe_name, failures=failures,
                 limitations=["windowed --selftest exit only: the quit dialog and the "
                              "window close button are not timed",
                              "fullscreen shutdown is not measured"],
                 coverage={"distinct_inputs_compared": len(cases), "comparison": comparison,
                           "comparison_detail": detail, "shutdown_ms_by_case": cases,
                           "shutdown_ms_median": statistics.median(times) if times else None,
                           "shutdown_ms_max": max(times) if times else None,
                           "runs": len(times)},
                 evidence={"fps_summary_created": summary.get("created"),
                           "fps_summary_sha256": C.payload_sha256(summary)})


def compare_switches(summary: dict, baseline) -> tuple:
    """Compare switch medians with an earlier switch_test summary of the same host."""
    if baseline is None:
        return "baseline", {}
    bh, h = baseline.get("host") or {}, summary.get("host") or {}
    same_host = bh.get("host_class") == h.get("host_class") and bh.get("gpu") == h.get("gpu")
    same_shape = baseline.get("switches") == summary.get("switches")
    refs = {c["key"]: c["summary"] for c in baseline.get("cases") or []}
    per, detail = {}, {}
    for c in summary["cases"]:
        ref = refs.get(c["key"]) or {}
        times = {k: {"baseline_ms": ref.get(k), "candidate_ms": c["summary"].get(k)}
                 for k in ("first_ms", "rest_ms")}
        known = all(v is not None for t in times.values() for v in t.values())
        per[c["key"]] = "unreviewed" if same_host and same_shape and known else "incomparable"
        detail[c["key"]] = {"status": per[c["key"]], **times}
    return _aggregate(per), detail


def map_switch_case(summary, manifest: dict, baseline) -> dict:
    if summary is None:
        raise _NotMeasured("no switch_test summary given")
    if summary.get("schema") != SW.SUMMARY_SCHEMA:
        raise PerfCaseError("the switch summary is not a %s" % SW.SUMMARY_SCHEMA)
    exe_name = _bind(summary.get("exe_sha256"), manifest, "switch_test summary")
    cases = summary.get("cases") or []
    failures = [{"kind": "switch", "detail": "%s: %s" % (c["key"], p)}
                for c in cases for p in c.get("problems") or []]
    failures += [{"kind": "switch", "detail": "%s: no switch was timed" % c["key"]}
                 for c in cases if not c["summary"].get("switches") and not c.get("problems")]
    status = "mismatch" if failures else "pass"
    if not cases:
        status = "not_run"
        failures.append({"kind": "not_run", "detail": "the summary holds no cases"})
    comparison, detail = compare_switches(summary, baseline)
    return _case("map-switch", manifest, status, exe_name=exe_name, failures=failures,
                 limitations=["loading time only: drawing the new map and filling the "
                              "properties panel are not timed",
                              "memory growth across switches is not observed"],
                 coverage={"distinct_inputs_compared": sum(1 for c in cases
                                                           if c["summary"].get("switches")),
                           "comparison": comparison, "comparison_detail": detail,
                           "switches_by_case": {c["key"]: c["summary"] for c in cases}},
                 evidence={"switch_summary_created": summary.get("created"),
                           "switch_summary_sha256": C.payload_sha256(summary)})


class _NotMeasured(Exception):
    """Nothing was measured for this entry: no case is written."""


def build_cases(manifest: dict, records: dict, fps_summary=None, *, baseline_dir=None,
                fps_baseline=None, switch_summary=None, switch_baseline=None) -> tuple:
    """(cases, {entry id: why no case was written})."""
    out, skipped = [], {}
    for name in CASE_NAMES:
        try:
            if name in BENCHMARK_CASES:
                out.append(benchmark_case(name, records, manifest, baseline_dir))
            elif name == "shutdown":
                out.append(shutdown_case(fps_summary, manifest, fps_baseline))
            else:
                out.append(map_switch_case(switch_summary, manifest, switch_baseline))
        except _NotMeasured as why:
            skipped["perf." + name] = str(why)
    for c in out:
        Q.validate_case(c, c["id"])
    return out, skipped


# ---------------------------------------------------------------------------
# CLI
# ---------------------------------------------------------------------------

def _default_fps_baseline(platform: str):
    p = FPS_BASELINES / ("fps-baseline-%s.json" % platform)
    if platform == "windows-x86" and not p.is_file():
        p = FPS_BASELINES / "fps-baseline.json"
    return p if p.is_file() else None


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--manifest", type=Path, required=True,
                    help="candidate-<platform>.json from the candidate's CI run")
    ap.add_argument("--records", type=Path, required=True,
                    help="a benchmarks.py run --out-dir")
    ap.add_argument("--fps-summary", type=Path, help="an fps_test.py summary.json")
    ap.add_argument("--switch-summary", type=Path, help="a switch_test.py summary.json")
    ap.add_argument("--baseline-dir", type=Path,
                    help="benchmark baseline records (default: "
                         "test/equivalence/performance-baselines/<platform>)")
    ap.add_argument("--fps-baseline", type=Path,
                    help="fps baseline (default: the platform's under profiles/)")
    ap.add_argument("--switch-baseline", type=Path,
                    help="an earlier switch_test summary (default: "
                         "profiles/switch-baseline-<platform>.json, if it exists)")
    ap.add_argument("--out", type=Path, required=True)
    args = ap.parse_args(argv)
    try:
        manifest = load_manifest(args.manifest)
        plat = manifest["platform"]
        records = load_records(args.records)
        summary = json.loads(args.fps_summary.read_text(encoding="utf-8")) \
            if args.fps_summary else None
        bdir = args.baseline_dir or (BASELINES / plat)
        fpath = args.fps_baseline or _default_fps_baseline(plat)
        fbase = json.loads(Path(fpath).read_text(encoding="utf-8")) if fpath else None
        switches = json.loads(args.switch_summary.read_text(encoding="utf-8")) \
            if args.switch_summary else None
        spath = args.switch_baseline or FPS_BASELINES / ("switch-baseline-%s.json" % plat)
        sbase = json.loads(spath.read_text(encoding="utf-8")) \
            if args.switch_baseline or spath.is_file() else None
        cases, skipped = build_cases(manifest, records, summary, baseline_dir=bdir,
                                     fps_baseline=fbase, switch_summary=switches,
                                     switch_baseline=sbase)
    except (PerfCaseError, C.ValidationError, OSError, ValueError) as exc:
        print("perf_cases: %s" % exc, file=sys.stderr)
        return 2
    args.out.mkdir(parents=True, exist_ok=True)
    for c in cases:
        (args.out / ("%s.%s.json" % (c["id"], c["platform"]))).write_text(
            json.dumps(c, indent=1, sort_keys=True) + "\n", encoding="utf-8")
        cov = c["coverage"]
        print("%-12s %-20s comparison=%-12s inputs=%s" % (
            c["status"], c["id"], cov.get("comparison", "-"),
            cov.get("distinct_inputs_compared")))
        for f in c["failures"]:
            print("    - %s" % f["detail"])
    for cid, why in skipped.items():
        print("%-12s %-20s no case written: %s" % ("missing", cid, why))
    return 0 if cases and not skipped and all(c["status"] == "pass" for c in cases) else 1


if __name__ == "__main__":  # pragma: no cover
    sys.exit(main())
