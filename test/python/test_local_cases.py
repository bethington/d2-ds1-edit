"""Tests for scripts/equivalence/local_cases.py: what the local corpus and live
tools report becomes evidence the release gate accepts, and nothing short of a
complete run of the candidate's own binaries does.

No game, MPQ, fleet member or probe is used; every report is authored here.

    python -m unittest -v test.python.test_local_cases
"""

import contextlib
import copy
import io
import json
import shutil
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

REPO_ROOT = Path(__file__).resolve().parents[2]
if str(REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(REPO_ROOT))

from scripts.equivalence import baseline as B  # noqa: E402
from scripts.equivalence import contracts as C  # noqa: E402
from scripts.equivalence import ds1_reference as R  # noqa: E402
from scripts.equivalence import ds1_sweep as S  # noqa: E402
from scripts.equivalence import local_cases as L  # noqa: E402
from scripts.equivalence import qualify as Q  # noqa: E402
from scripts.equivalence import release_record as RR  # noqa: E402
from test.python import test_equivalence_replay as T  # noqa: E402

PROBE_SHA = "b" * 64
PROFILE = REPO_ROOT / "test" / "equivalence" / "profiles" / "release-core.json"
ENTRIES = {(e["id"], e["lane"]): e for e in Q.expand_profile(Q.load_profile(PROFILE))
           if e["platform"] == "windows-x86"}


def manifest(**exes):
    return {"schema": Q.PLATFORM_MANIFEST_SCHEMA, "platform": "windows-x86",
            "source": {"commit": "c" * 40, "source_state_digest": "d" * 64, "dirty": False},
            "build": {"config": "Release"}, "package": {"name": "p.zip", "sha256": "e" * 64},
            "executables": dict({"test_ds1_reference_probe": PROBE_SHA}, **exes)}


def gate(case, cand, reference=None):
    """The reason codes the real gate gives for *case*."""
    ref = reference or RR.build_reference(REPO_ROOT)
    whole = {"platforms": {"windows-x86": cand}, "source": cand["source"], "reference": ref}
    return [r["code"] for r in Q._evaluate(ENTRIES[case["id"], case["lane"]], case, whole, [], [])]


class Corpus(unittest.TestCase):
    def setUp(self):
        real = C.load_baseline(L.IDENTITY_BASELINE)
        paths = ["data\\global\\tiles\\act1\\a.ds1", "data\\global\\tiles\\act1\\b.ds1"]
        self.base = C.seal({k: v for k, v in dict(
            real, enumeration={"sources": [], "complete": False, "counts": {"ds1": 2},
                               "limits": ["Patch_D2.mpq: no readable (listfile)"]},
            assets=[{"path": p, "original_path": p, "archive": "D2Data.mpq", "size": 1,
                     "kind": "ds1", "sha256": str(i) * 64} for i, p in enumerate(paths, 1)],
            dependencies={"t": {"referenced": 3, "resolved": 2, "unresolved": ["x.dt1"]}},
        ).items() if k != "digest"})
        self.ref = dict(RR.build_reference(REPO_ROOT),
                        baseline_digest=B.identity_baseline(self.base)["digest"])
        self.cand = manifest()
        self.reviewed = self.base["digest"]
        self.cases = [{
            "id": S.case_id(a["path"]), "status": "pass", "baseline_digest": self.base["digest"],
            "input_sha256": a["sha256"], "actual_sha256": "a" * 64, "failures": [],
            "ds1": {"path": a["path"]},
            "required_inputs": {"keys": [{"key": "floor.dt1", "class": "resolved"}]},
            "provenance": {"candidate": {"executable": {"sha256": PROBE_SHA}}}}
            for a in self.base["assets"]]
        self.dir = Path(tempfile.mkdtemp(prefix="ds1edit lc "))
        self.addCleanup(shutil.rmtree, self.dir, True)

    def make(self, **kw):
        read, assets = L.sweep_cases(self.cand, self.base, self.cases, reviewed=self.reviewed, **kw)
        return read, assets

    def write_sweep(self):
        (self.dir / "cases").mkdir()
        for c in self.cases:
            (self.dir / "cases" / (S._slug(c["ds1"]["path"]) + ".json")).write_text(json.dumps(c))
        (self.dir / "aggregate.json").write_text(json.dumps(
            {"schema": "ds1edit.ds1-sweep/1", "baseline_digest": self.base["digest"]}))

    def test_a_complete_corpus_run_qualifies(self):
        case = L.baseline_case(self.cand, self.base, reviewed=self.reviewed)
        for c in (case, *self.make()):
            self.assertEqual("pass", c["status"], c["failures"])
            self.assertEqual([], gate(c, self.cand, self.ref), c["id"])
        self.assertIn("Patch_D2.mpq: no readable (listfile)", case["limitations"])

    def test_the_reviewed_digest_is_the_one_the_visual_profile_pins(self):
        self.assertRegex(L.reviewed_corpus_digest(), r"^[0-9a-f]{64}$")
        case = L.baseline_case(self.cand, self.base)
        self.assertEqual("unavailable", case["status"])
        with self.assertRaisesRegex(L.LocalCaseError, "not the reviewed one"):
            L.sweep_cases(self.cand, self.base, self.cases)

    def test_an_unreadable_member_fails_the_manifest(self):
        self.base["enumeration"]["limits"].append("D2Exp.mpq: listed 'x.ds1' is not readable")
        case = L.baseline_case(self.cand, self.base, reviewed=self.reviewed)
        self.assertEqual("mismatch", case["status"])
        self.assertIn("incomplete_accounting", gate(case, self.cand, self.ref))

    def test_one_bad_map_fails_read_all_and_is_named(self):
        self.cases[1].update(status="mismatch", failures=[{"kind": "rejected"}])
        read, _ = self.make()
        self.assertEqual("mismatch", read["status"])
        self.assertEqual("data\\global\\tiles\\act1\\b.ds1", read["failures"][0]["path"])

    def test_a_map_that_was_not_read_is_not_accounted(self):
        self.cases[1].update(status="unavailable")
        read, _ = self.make()
        self.assertEqual("unavailable", read["status"])
        self.assertEqual((2, 1), (read["coverage"]["inputs_enumerated"],
                                  read["coverage"]["inputs_accounted"]))

    def test_missing_tile_files_are_listed_not_hidden(self):
        self.cases[0]["required_inputs"]["keys"].append(
            {"key": "gone.dt1", "class": "dt1_missing_from_corpus"})
        _, assets = self.make()
        self.assertEqual("pass", assets["status"])
        self.assertEqual(["gone.dt1"], assets["coverage"]["unresolved_keys"])
        self.assertTrue(any("1 key(s)" in x for x in assets["limitations"]))

    def test_an_unknown_class_or_a_map_without_keys_does_not_pass(self):
        self.cases[0]["required_inputs"]["keys"].append({"key": "k", "class": "surprise"})
        _, assets = self.make()
        self.assertEqual("mismatch", assets["status"])
        self.assertIn("incomplete_accounting", gate(assets, self.cand, self.ref))
        self.cases[0]["required_inputs"] = {}
        self.assertEqual("unavailable", self.make()[1]["status"])

    def test_a_probe_the_candidate_does_not_name_is_refused(self):
        self.cand["executables"] = {"test_ds1_reference_probe": "f" * 64}
        with self.assertRaisesRegex(L.LocalCaseError, "not one of the candidate's"):
            self.make()

    def test_a_sweep_must_hold_every_map(self):
        self.write_sweep()
        self.assertEqual(2, len(L.load_sweep(self.dir, self.base)))
        next((self.dir / "cases").iterdir()).unlink()
        with self.assertRaisesRegex(L.LocalCaseError, "--limit"):
            L.load_sweep(self.dir, self.base)


class Loader(unittest.TestCase):
    def setUp(self):
        self.contract = C.load_contract(L.DS1_CONTRACT)
        capture = C.load_json_object(L.PALETTE_CAPTURE)
        self.adapter = R.approved_adapter(self.contract, capture["adapter"]["transport_sha256"])
        self.cand = manifest()
        self.dir = Path(tempfile.mkdtemp(prefix="ds1edit lc "))
        self.addCleanup(shutil.rmtree, self.dir, True)
        (self.dir / "cases").mkdir()
        axes = [a for a, v in self.contract["domain"]["axes"].items() if v["required"]]
        self.rows = [self.row("ds1-loader/%d" % i, feature=a) for i, a in enumerate(axes)]
        for cid in L.DS1_CONTROLS.values():
            self.rows.append(self.row(cid, status="mismatch", control=True,
                                      control_verdict="failed_as_required"))

    def row(self, cid, status="pass", **kw):
        return dict({"id": cid, "status": status, "contract_digest": self.contract["digest"],
                     "input_sha256": C.payload_sha256(cid), "actual_sha256": "a" * 64,
                     "failures": []}, **kw)

    def make(self, **summary):
        for r in self.rows:
            (self.dir / "cases" / (r["id"].replace("/", "_") + ".json")).write_text(json.dumps(r))
        doc = {"contract_digest": self.contract["digest"], "probe_sha256": PROBE_SHA,
               "adapter": self.adapter, "member": {"tier": "privileged"},
               "cases": [{"id": r["id"], "status": r["status"]} for r in self.rows]}
        doc.update(summary)
        (self.dir / "summary.json").write_text(json.dumps(doc))
        return {c["id"]: c for c in L.loader_cases(self.cand, self.dir, self.contract)}

    def test_a_full_matrix_and_its_controls_qualify(self):
        cases = self.make()
        self.assertEqual({"ds1-113c", *L.DS1_CONTROLS}, set(cases))
        for c in cases.values():
            self.assertEqual([], gate(c, self.cand), c["id"])

    def test_the_session_reports_the_adapter_the_gate_approves(self):
        s = R.LoaderSession.__new__(R.LoaderSession)
        s.recipe = self.contract["reference"]["abi_recipe"]
        s.transport_sha256 = self.adapter["transport_sha256"]
        self.assertEqual(self.adapter, s.adapter_record())

    def test_another_adapter_is_stale(self):
        cases = self.make(adapter=dict(self.adapter, transport_sha256="0" * 64))
        self.assertEqual(["stale_adapter"], gate(cases["ds1-113c"], self.cand))

    def test_a_missing_axis_is_partial(self):
        self.rows.pop(0)
        case = self.make()["ds1-113c"]
        self.assertEqual("partial", case["status"])
        self.assertTrue(gate(case, self.cand))

    def test_one_mismatch_fails_the_comparison(self):
        self.rows[0]["status"] = "mismatch"
        self.assertEqual("mismatch", self.make()["ds1-113c"]["status"])

    def test_a_control_that_passes_the_comparison_is_a_failure(self):
        cid, source = next(iter(L.DS1_CONTROLS.items()))
        for r in self.rows:
            if r["id"] == source:
                r.update(status="pass", control_verdict="control_not_detected")
        case = self.make()[cid]
        self.assertEqual("mismatch", case["status"])
        self.assertIn("control_not_detected", gate(case, self.cand))

    def test_a_run_without_the_game_is_refused(self):
        with self.assertRaisesRegex(L.LocalCaseError, "no fleet member"):
            self.make(adapter=None, unavailable_reason="no fleet member")

    def test_a_case_file_from_another_run_is_refused(self):
        with self.assertRaisesRegex(L.LocalCaseError, "not this run's"):
            self.make(cases=[{"id": self.rows[0]["id"], "status": "mismatch"}])


class Palette(unittest.TestCase):
    def setUp(self):
        self.dir = Path(tempfile.mkdtemp(prefix="ds1edit lc "))
        self.addCleanup(shutil.rmtree, self.dir, True)
        contract, base = C.load_contract(T.CONTRACT), C.load_baseline(T.BASELINE)
        doc = T.synthetic_capture(contract, base, C.load_json_object(T.INPUTS))
        self.capture = self.dir / "capture.json"
        self.capture.write_text(json.dumps(doc), encoding="utf-8")
        self.probe = self.dir / "probe.py"
        self.probe.write_text(T.FAKE_PROBE % "good", encoding="utf-8")
        self.cand = manifest(test_palette_reference_probe=Q.sha256_file(self.probe))
        self.ref = RR.build_reference(REPO_ROOT)
        self.ref["adapters"]["palette-nearest-113c"] = doc["adapter_digest"]

    def make(self, capture=None):
        return L.replay_case("palette-nearest-113c", self.cand, capture or self.capture,
                             self.probe, self.dir / "w", probe_prefix=[sys.executable])

    def test_a_new_capture_qualifies_in_the_live_lane(self):
        case = self.make()
        self.assertEqual(("live", "windows-x86", "pass"),
                         (case["lane"], case["platform"], case["status"]))
        self.assertEqual([], gate(case, self.cand, self.ref))

    def test_the_committed_capture_is_not_a_live_run(self):
        with self.assertRaisesRegex(L.LocalCaseError, "committed capture"):
            self.make(L.PALETTE_CAPTURE)

    def test_a_locally_built_probe_is_refused(self):
        self.cand["executables"]["test_palette_reference_probe"] = "0" * 64
        with self.assertRaisesRegex(L.LocalCaseError, "probes artifact"):
            self.make()


class Cli(unittest.TestCase):
    def setUp(self):
        self.dir = Path(tempfile.mkdtemp(prefix="ds1edit lc "))
        self.addCleanup(shutil.rmtree, self.dir, True)

    def test_a_checkout_of_other_source_is_refused_and_writes_nothing(self):
        f = self.dir / "candidate.json"
        f.write_text(json.dumps(C.seal(manifest())))
        err = io.StringIO()
        with mock.patch.object(Q, "source_state_digest", return_value="0" * 64), \
                contextlib.redirect_stderr(err):
            rc = L.main(["ds1", "--candidate", str(f), "--loader", str(self.dir),
                         "--out", str(self.dir / "out")])
        self.assertEqual(2, rc)
        self.assertIn("not the candidate's source", err.getvalue())
        self.assertFalse((self.dir / "out").exists())

    def test_an_edited_manifest_is_refused(self):
        doc = C.seal(manifest())
        doc = copy.deepcopy(doc)
        doc["executables"]["x"] = "1" * 64
        f = self.dir / "candidate.json"
        f.write_text(json.dumps(doc))
        with self.assertRaises(L.LocalCaseError):
            L.load_candidate(f)


if __name__ == "__main__":
    unittest.main()
