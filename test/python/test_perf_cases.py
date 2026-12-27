"""perf_cases: benchmark records and an fps summary become the gate's perf.* cases."""

from __future__ import annotations

import json
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))

from scripts.equivalence import benchmarks as B  # noqa: E402
from scripts.equivalence import contracts as C  # noqa: E402
from scripts.equivalence import perf_cases as P  # noqa: E402
from scripts.equivalence import qualify as Q  # noqa: E402

PLAT = "macos-arm64"
CLI = "c" * 64          # the packaged CLI binary
APP = "a" * 64
OTHER = "f" * 64        # some binary the candidate does not have
SOURCE = {"commit": "1" * 40, "source_state_digest": "2" * 64, "dirty": False,
          "dirty_sha256": None}


def manifest(exes=None):
    return C.seal({
        "schema": Q.PLATFORM_MANIFEST_SCHEMA, "platform": PLAT, "candidate_run_id": "1",
        "source": SOURCE, "build": {"config": "Release", "compiler": "unit"},
        "package": {"name": "p.tar.gz", "sha256": "9" * 64, "size": 1},
        "executables": exes or {"ds1edit": "b" * 64, "package:ds1edit": CLI,
                                "package:ds1edit.app/Contents/MacOS/ds1edit": APP},
    })


def record(wid, *, exe=CLI, status="pass", median=0.2, flags=(), host="macOS|arm64|arm"):
    stats = {"n": 10, "median": median, "mean": median, "min": median * 0.9,
             "max": median * 1.1, "stdev": 0.01, "p90": median * 1.05}
    build = {"exe_sha256": exe, "config": "Release", "compiler": "AppleClang 17"}
    return {
        "schema": B.SCHEMA, "workload_id": wid, "status": status, "flags": list(flags),
        "command": ["/x/ds1edit", "assets/a.ds1", "--out=/run/w"],
        "inputs": {"command_template": ["{exe}", "assets/a.ds1", "--out={out}"],
                   "game_data": None, "output_reference_digest": "d" * 64},
        "repetitions": 10, "warmups": 3, "stats": stats,
        "cold_stats": {"median": median * 1.2},
        "resources": {"observed": True,
                      "series": {"peak_phys_footprint_bytes": [100, 120, 110],
                                 "peak_fd_count": [10, 11, 10]}},
        "identity": {"before": {"host_class": host, "build": build}},
    }


def all_records(**kw):
    ids = ["map-open-headless:act1_town", "map-open-headless:act5_town",
           "export-raw-dt1-floor", "export-raw-dcc-necromancer",
           "export-compose-ne-wl-hth", "decode-dcc-probe"]
    out = {}
    for w in ids:
        r = record(w, **kw)
        if w == "decode-dcc-probe":
            # the probe is a test binary, not a candidate executable
            r["identity"]["before"]["build"]["exe_sha256"] = OTHER
        out[w] = r
    return out


def fps_summary(*, exe=CLI, shutdown=45, exit_code=0):
    runs = [{"exit_code": exit_code, "timed_out": False, "shutdown_ms": shutdown}
            for _ in range(3)]
    return {"exe_sha256": exe, "created": "2026-12-14T00:00:00",
            "host": {"host_class": "macOS|arm64|arm", "gpu": None},
            "cases": [{"key": "act1_town|opengl|1280x720",
                       "summary": {"build": "2.2.1 (Release)", "shutdown_ms": shutdown},
                       "runs_detail": runs}]}


def switch_summary(*, exe=CLI, first=300, rest=90, problems=()):
    s = {"runs": 3, "good_runs": 3, "switches": 12, "first_ms": first, "rest_ms": rest,
         "max_ms": first}
    if problems:
        s.update(good_runs=0, switches=0, first_ms=None, rest_ms=None, max_ms=None)
    return {"schema": "ds1edit.switch-summary/1", "exe_sha256": exe, "switches": 4,
            "created": "2026-12-27T00:00:00",
            "host": {"host_class": "macOS|arm64|arm", "gpu": None},
            "cases": [{"key": "act1_town>Act 1 - Town|opengl|1280x720", "summary": s,
                       "problems": list(problems)}]}


def build(*a, **kw):
    cases, _ = P.build_cases(*a, **kw)
    return cases


def by_id(cases):
    return {c["id"]: c for c in cases}


class Mapping(unittest.TestCase):
    def test_every_gate_entry_is_accounted_for_and_valid(self):
        cases, skipped = P.build_cases(manifest(), all_records(), fps_summary())
        profile = json.loads((ROOT / "test/equivalence/profiles/release-core.json").read_text())
        gate = {c["id"] for r in profile["requirements"] for c in r["cases"]
                if c["lane"] == "performance"}
        self.assertEqual({c["id"] for c in cases} | set(skipped), gate)
        self.assertEqual(set(skipped), {"perf.map-switch"})
        for c in cases:
            Q.validate_case(c)
            self.assertEqual(c["lane"], "performance")
            self.assertEqual(c["platform"], PLAT)

    def test_workloads_go_to_the_right_cases(self):
        c = by_id(build(manifest(), all_records(), fps_summary()))
        self.assertEqual(sorted(c["perf.first-open"]["coverage"]["workloads"]),
                         ["map-open-headless:act1_town", "map-open-headless:act5_town"])
        self.assertEqual(sorted(c["perf.decode-repeat"]["coverage"]["workloads"]),
                         ["export-raw-dcc-necromancer", "export-raw-dt1-floor"])
        self.assertEqual(sorted(c["perf.export-repeat"]["coverage"]["workloads"]),
                         ["export-compose-ne-wl-hth"])
        # the probe record is not counted anywhere, and does not stop the run
        for case in c.values():
            self.assertNotIn("decode-dcc-probe", case["coverage"].get("workloads", {}))

    def test_peaks_and_cold_starts_are_carried(self):
        w = by_id(build(manifest(), all_records(), fps_summary()))[
            "perf.first-open"]["coverage"]["workloads"]["map-open-headless:act1_town"]
        self.assertEqual(w["peak_resources"], {"peak_phys_footprint_bytes": 120,
                                               "peak_fd_count": 11})
        self.assertAlmostEqual(w["cold_median_s"], 0.24)

    def test_map_switch_is_not_claimed_without_a_summary(self):
        cases, skipped = P.build_cases(manifest(), all_records(), fps_summary())
        self.assertNotIn("perf.map-switch", by_id(cases))
        self.assertIn("switch_test", skipped["perf.map-switch"])


class MapSwitch(unittest.TestCase):
    def case(self, summary, baseline=None):
        return by_id(build(manifest(), all_records(), fps_summary(), switch_summary=summary,
                           switch_baseline=baseline))["perf.map-switch"]

    def test_a_first_clean_run_is_the_baseline(self):
        c = self.case(switch_summary())
        self.assertEqual(c["status"], "pass")
        self.assertEqual(c["coverage"]["comparison"], "baseline")
        self.assertEqual(c["coverage"]["distinct_inputs_compared"], 1)
        self.assertEqual(c["provenance"]["candidate"]["executable"]["sha256"], CLI)

    def test_a_failed_or_untimed_switch_is_a_mismatch(self):
        c = self.case(switch_summary(problems=["run 1: 2 of 4 switches completed"]))
        self.assertEqual(c["status"], "mismatch")
        silent = switch_summary()
        silent["cases"][0]["summary"]["switches"] = 0
        self.assertEqual(self.case(silent)["status"], "mismatch")

    def test_no_cases_is_not_run(self):
        self.assertEqual(self.case(dict(switch_summary(), cases=[]))["status"], "not_run")

    def test_another_binary_or_schema_is_refused(self):
        for bad in (switch_summary(exe=OTHER), switch_summary(exe=None),
                    dict(switch_summary(), schema="ds1edit.fps-summary/1")):
            with self.assertRaises(P.PerfCaseError):
                self.case(bad)

    def test_a_baseline_needs_review_and_the_same_host_and_shape(self):
        def comparison(base):
            return self.case(switch_summary(), base)["coverage"]["comparison"]
        self.assertEqual(comparison(switch_summary(first=100)), "unreviewed")
        self.assertEqual(comparison(dict(switch_summary(), switches=9)), "incomparable")
        self.assertEqual(comparison(dict(switch_summary(), cases=[])), "incomparable")
        other = dict(switch_summary(), host={"host_class": "else", "gpu": None})
        self.assertEqual(comparison(other), "incomparable")


class Binding(unittest.TestCase):
    def test_bound_to_the_packaged_binary_and_source(self):
        c = by_id(build(manifest(), all_records(), fps_summary()))["perf.first-open"]
        cand = c["provenance"]["candidate"]
        self.assertEqual(cand["executable"], {"name": "package:ds1edit", "sha256": CLI})
        self.assertEqual(cand["source_state"], SOURCE)

    def test_a_record_of_another_binary_is_refused(self):
        recs = all_records()
        recs["export-raw-dt1-floor"]["identity"]["before"]["build"]["exe_sha256"] = OTHER
        with self.assertRaises(P.PerfCaseError) as cm:
            build(manifest(), recs, fps_summary())
        self.assertIn("export-raw-dt1-floor", str(cm.exception))

    def test_an_fps_summary_of_another_binary_is_refused(self):
        with self.assertRaises(P.PerfCaseError):
            build(manifest(), all_records(), fps_summary(exe=OTHER))

    def test_an_fps_summary_without_a_hash_is_refused(self):
        with self.assertRaises(P.PerfCaseError):
            build(manifest(), all_records(), fps_summary(exe=None))

    def test_one_case_may_not_mix_binaries(self):
        recs = all_records()
        recs["map-open-headless:act5_town"]["identity"]["before"]["build"]["exe_sha256"] = APP
        with self.assertRaises(P.PerfCaseError):
            build(manifest(), recs, fps_summary())


class Status(unittest.TestCase):
    def test_all_measured_is_pass(self):
        c = by_id(build(manifest(), all_records(), fps_summary()))
        for name in ("first-open", "decode-repeat", "export-repeat", "shutdown"):
            self.assertEqual(c["perf." + name]["status"], "pass", name)

    def test_no_memory_observer_is_partial_not_pass(self):
        recs = all_records(status="partial", flags=["resource_observer_unavailable"])
        c = by_id(build(manifest(), recs, fps_summary()))["perf.first-open"]
        self.assertEqual(c["status"], "partial")
        self.assertIn("resource_observer_unavailable", c["failures"][0]["detail"])

    def test_a_failed_workload_is_mismatch(self):
        recs = all_records()
        recs["export-compose-ne-wl-hth"]["status"] = "output_mismatch"
        c = by_id(build(manifest(), recs, fps_summary()))["perf.export-repeat"]
        self.assertEqual(c["status"], "mismatch")

    def test_no_records_writes_no_case(self):
        cases, skipped = P.build_cases(manifest(), {}, fps_summary())
        for name in ("first-open", "decode-repeat", "export-repeat"):
            self.assertNotIn("perf." + name, by_id(cases))
            self.assertIn("perf." + name, skipped)

    def test_shutdown_without_summary_writes_no_case(self):
        cases, skipped = P.build_cases(manifest(), all_records(), None)
        self.assertNotIn("perf.shutdown", by_id(cases))
        self.assertIn("perf.shutdown", skipped)

    def test_shutdown_after_a_failed_exit_is_mismatch(self):
        c = by_id(build(manifest(), all_records(), fps_summary(exit_code=1)))
        self.assertEqual(c["perf.shutdown"]["status"], "mismatch")

    def test_shutdown_time_missing_is_partial(self):
        c = by_id(build(manifest(), all_records(), fps_summary(shutdown=None)))
        self.assertEqual(c["perf.shutdown"]["status"], "partial")


class Comparison(unittest.TestCase):
    def test_no_baseline_makes_this_the_baseline(self):
        with tempfile.TemporaryDirectory() as d:
            c = by_id(build(manifest(), all_records(), fps_summary(),
                                    baseline_dir=Path(d) / "none"))
        self.assertEqual(c["perf.first-open"]["coverage"]["comparison"], "baseline")
        self.assertEqual(c["perf.shutdown"]["coverage"]["comparison"], "baseline")

    def _baseline_dir(self, d, recs):
        for w, r in recs.items():
            (Path(d) / (w.replace(":", "_") + ".json")).write_text(json.dumps(r))
        return Path(d)

    def test_a_comparable_baseline_is_unreviewed_never_a_pass(self):
        with tempfile.TemporaryDirectory() as d:
            base = self._baseline_dir(d, all_records(median=0.1))
            c = by_id(build(manifest(), all_records(median=0.2), fps_summary(),
                                    baseline_dir=base))
        cov = c["perf.first-open"]["coverage"]
        self.assertEqual(cov["comparison"], "unreviewed")
        self.assertNotIn(cov["comparison"], Q.REVIEWED_PERFORMANCE)
        self.assertAlmostEqual(cov["comparison_detail"]["map-open-headless:act1_town"]
                               ["median_ratio"], 2.0)

    def test_another_host_is_incomparable(self):
        with tempfile.TemporaryDirectory() as d:
            base = self._baseline_dir(d, all_records(host="Linux|x86_64|x"))
            c = by_id(build(manifest(), all_records(), fps_summary(),
                                    baseline_dir=base))
        self.assertEqual(c["perf.first-open"]["coverage"]["comparison"], "incomparable")

    def test_a_workload_missing_from_the_baseline_is_incomparable(self):
        with tempfile.TemporaryDirectory() as d:
            recs = all_records()
            recs.pop("export-compose-ne-wl-hth")
            base = self._baseline_dir(d, recs)
            c = by_id(build(manifest(), all_records(), fps_summary(),
                                    baseline_dir=base))
        self.assertEqual(c["perf.export-repeat"]["coverage"]["comparison"], "incomparable")

    def test_shutdown_compares_with_an_fps_baseline_that_has_it(self):
        base = {"host": {"host_class": "macOS|arm64|arm", "gpu": None},
                "cases": {"act1_town|opengl|1280x720": {"build": "2.2.1 (Release)",
                                                         "shutdown_ms": 30}}}
        c = by_id(build(manifest(), all_records(), fps_summary(shutdown=45),
                                fps_baseline=base))["perf.shutdown"]["coverage"]
        self.assertEqual(c["comparison"], "unreviewed")
        self.assertAlmostEqual(c["comparison_detail"]["act1_town|opengl|1280x720"]
                               ["median_ratio"], 1.5)

    def test_an_fps_baseline_without_shutdown_times_leaves_this_the_baseline(self):
        base = {"host": {"host_class": "macOS|arm64|arm", "gpu": None},
                "cases": {"act1_town|opengl|1280x720": {"build": "2.2.1 (Release)"}}}
        c = by_id(build(manifest(), all_records(), fps_summary(),
                                fps_baseline=base))["perf.shutdown"]["coverage"]
        self.assertEqual(c["comparison"], "baseline")


class Gate(unittest.TestCase):
    """The cases go through qualify's own per-entry evaluation."""

    def _evaluate(self, cases, disps=()):
        profile = json.loads((ROOT / "test/equivalence/profiles/release-core.json").read_text())
        entries = {e["id"]: e for e in Q.expand_profile(profile)
                   if e["lane"] == "performance" and e["platform"] == PLAT}
        m = manifest()
        candidate = {"platforms": {PLAT: {"package": m["package"],
                                          "executables": m["executables"]}},
                     "source": SOURCE,
                     "reference": {"contracts": {}, "adapters": {}, "baseline_digest": None}}
        out = {}
        for c in cases:
            out[c["id"]] = Q._evaluate(entries[c["id"]], c, candidate, list(disps), [])
        return out

    def test_a_first_baseline_passes_the_gate(self):
        with tempfile.TemporaryDirectory() as d:
            cases = build(manifest(), all_records(), fps_summary(),
                                  baseline_dir=Path(d) / "none",
                                  switch_summary=switch_summary())
        reasons = self._evaluate(cases)
        for name in P.CASE_NAMES:
            self.assertEqual(reasons["perf." + name], [], name)

    def test_an_unreviewed_comparison_needs_a_disposition(self):
        with tempfile.TemporaryDirectory() as d:
            for w, r in all_records(median=0.1).items():
                (Path(d) / (w.replace(":", "_") + ".json")).write_text(json.dumps(r))
            cases = build(manifest(), all_records(), fps_summary(),
                                  baseline_dir=Path(d))
        reasons = self._evaluate(cases)
        self.assertIn("unreviewed_performance",
                      [r["code"] for r in reasons["perf.first-open"]])
        disp = {"kind": "performance", "id": "perf.first-open", "platform": PLAT,
                "rationale": "2x slower, explained", "reviewer": "maintainer",
                "evidence": ["x"]}
        self.assertEqual(self._evaluate(cases, [disp])["perf.first-open"], [])


class CommandLine(unittest.TestCase):
    def test_writes_cases_and_refuses_unbindable_input(self):
        with tempfile.TemporaryDirectory() as d:
            d = Path(d)
            (d / "m.json").write_text(json.dumps(manifest()))
            rec_dir = d / "records"
            rec_dir.mkdir()
            for w, r in all_records().items():
                (rec_dir / (w.replace(":", "_") + ".json")).write_text(json.dumps(r))
            (d / "fps.json").write_text(json.dumps(fps_summary()))
            args = ["--manifest", str(d / "m.json"), "--records", str(rec_dir),
                    "--fps-summary", str(d / "fps.json"), "--baseline-dir", str(d / "none"),
                    "--out", str(d / "out")]
            import contextlib
            import io
            with contextlib.redirect_stdout(io.StringIO()):
                code = P.main(args)
            self.assertEqual(code, 1)  # map-switch has no case
            self.assertEqual(len(list((d / "out").glob("perf.*.json"))), 4)

            (d / "switch.json").write_text(json.dumps(switch_summary()))
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(P.main(args[:-1] + [
                    str(d / "all"), "--switch-summary", str(d / "switch.json")]), 0)
            self.assertEqual(len(list((d / "all").glob("perf.*.json"))), 5)

            (d / "fps.json").write_text(json.dumps(fps_summary(exe=OTHER)))
            with contextlib.redirect_stderr(io.StringIO()):
                self.assertEqual(P.main(args[:-1] + [str(d / "out2")]), 2)
            self.assertFalse((d / "out2").exists())


if __name__ == "__main__":
    unittest.main()
