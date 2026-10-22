import copy
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT)); sys.path.insert(0, str(ROOT / "test/fixtures"))
from make_ds1_fixtures import make_fixture
from scripts.equivalence import ds1_reference
from scripts.equivalence.baseline import ARCHIVES, BINARIES, _ds1_metadata
from scripts.equivalence.contracts import canonical_digest
from scripts.equivalence.ds1_probe import source_digest


def digest(data):
    return hashlib.sha256(data).hexdigest()


class CorpusFixture(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(); self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.probe = self.root / "probe.exe"; self.probe.write_bytes(b"authored probe")
        self.fixture = make_fixture(18)
        self.map_name = r"data\global\tiles\authored.ds1"
        self.tile_name = r"data\global\tiles\authored.dt1"
        self.providers = {name: {} for name in ARCHIVES}
        self.providers[ARCHIVES[0]] = {self.map_name: self.fixture["data"], self.tile_name: b"authored DT1 payload"}
        identities = {}
        for name in (*ARCHIVES, *BINARIES):
            (self.root / name).write_bytes(name.encode())
            identities[name] = digest(name.encode())
        dims, deps = _ds1_metadata(self.fixture["data"])
        self.baseline = {"schema": "ds1edit.baseline/1", "build": "vanilla-113c",
            "binaries": {name: identities[name] for name in BINARIES},
            "archives": [{"name": name, "priority": i, "sha256": identities[name]} for i, name in enumerate(ARCHIVES)],
            "enumeration": {"sources": ["authored"], "limitations": [], "complete": True},
            "assets": {self.map_name: {"archive": ARCHIVES[0], "size": len(self.fixture["data"]),
                "sha256": digest(self.fixture["data"]), "dimensions": dims, "dependencies": deps},
                self.tile_name: {"archive": ARCHIVES[0], "size": len(b"authored DT1 payload"),
                                "sha256": digest(b"authored DT1 payload")}},
            "unresolved": [], "required_ready": True,
            "render": {"overlays": False, "preferences": False, "gamma": 1, "palette": "authored",
                       "zoom": "1:4", "frame": 0, "seed": 0}}
        self.seal()
        self.returncode = 0
        self.actual = copy.deepcopy(self.fixture["expected"])
        self.provenance = {"source_digest": source_digest(), "executable_sha256": digest(b"authored probe"),
            "build": {"configuration": "Release", "compiler": "authored"}, "platform": "authored-x86", "packages": {}}

    def seal(self):
        self.baseline["digest"] = canonical_digest(self.baseline)

    def reader(self):
        providers = self.providers
        class Archive:
            def __init__(self, path): self.files = providers[Path(path).name]
            def has(self, name): return name in self.files
            def read(self, name, required=False): return self.files[name]
            def close(self): pass
        return ds1_reference.VerifiedArchives(self.root, self.baseline, reader_factory=Archive)

    def child(self, args, **kwargs):
        self.assertEqual("dump", args[1]); self.assertEqual("input.ds1", args[2])
        self.assertFalse(kwargs.get("shell", False))
        self.assertEqual(self.fixture["data"], (Path(kwargs["cwd"]) / "input.ds1").read_bytes())
        (Path(kwargs["cwd"]) / args[4]).write_text(json.dumps(self.actual))
        return subprocess.CompletedProcess(args, self.returncode, b"out", b"err")

    def sweep(self, limit=None):
        with self.reader() as reader, patch.object(ds1_reference, "probe_identity", return_value=self.provenance), patch.object(
                ds1_reference.subprocess, "run", side_effect=self.child):
            return ds1_reference.sweep_catalogue(self.baseline, reader, self.probe, self.root / "results", limit=limit)

class CorpusTests(CorpusFixture):
    def test_complete_reader_sweep_checks_original_payload_and_dependency(self):
        report = self.sweep()
        self.assertEqual("pass", report["status"])
        self.assertEqual(1, report["selected"])
        self.assertTrue(report["required_ready"])
        case = report["cases"][0]
        self.assertEqual("ds1edit.case/1", case["schema"])
        self.assertEqual("corpus", case["lane"])
        self.assertEqual("pass", case["status"])
        self.assertEqual([self.tile_name], [v["path"] for v in case["dependencies"]])
        self.assertEqual(1, case["features"]["objects"])
        self.assertTrue(Path(report["run_dir"]).joinpath("results.json").is_file())

    def test_wrong_archive_file_is_rejected_before_read(self):
        (self.root / ARCHIVES[0]).write_bytes(b"changed archive")
        with self.assertRaisesRegex(ValueError, "identity"):
            self.reader()

    def test_wrong_effective_resource_hash_is_rejected(self):
        self.providers[ARCHIVES[0]][self.map_name] += b"wrong"
        with self.reader() as reader, self.assertRaisesRegex(ValueError, "payload"):
            reader.read_effective(self.map_name)

    def test_wrong_precedence_owner_is_rejected(self):
        self.baseline["assets"][self.map_name]["archive"] = ARCHIVES[1]; self.seal()
        with self.reader() as reader, self.assertRaisesRegex(ValueError, "owner"):
            reader.read_effective(self.map_name)

    def test_failed_child_with_valid_snapshot_is_unavailable(self):
        self.returncode = 2
        report = self.sweep()
        self.assertEqual("unavailable", report["status"])
        self.assertFalse(report["required_ready"])

    def test_wrong_parsed_version_is_mismatch(self):
        self.actual["version"] = 17
        self.assertEqual("mismatch", self.sweep()["status"])

    def test_missing_dependency_is_not_success(self):
        del self.baseline["assets"][self.tile_name]; self.seal()
        report = self.sweep()
        self.assertEqual("unavailable", report["status"])
        self.assertEqual("pass", report["cases"][0]["reader_status"])
        self.assertEqual({"pass": 1}, report["reader_counts"])
        self.assertIn(self.tile_name, report["cases"][0]["failures"][0]["reason"])

    def test_probe_replaced_during_run_invalidates_qualification(self):
        child = self.child
        def replacing_child(*args, **kwargs):
            result = child(*args, **kwargs)
            self.probe.write_bytes(b"replaced executable")
            return result
        with self.reader() as reader, patch.object(ds1_reference, "probe_identity", return_value=self.provenance), patch.object(
                ds1_reference.subprocess, "run", side_effect=replacing_child):
            report = ds1_reference.sweep_catalogue(self.baseline, reader, self.probe, self.root / "replaced")
        self.assertFalse(report["required_ready"])
        self.assertTrue(any("executable changed" in item for item in report["limitations"]))

    def test_incomplete_enumeration_is_partial_despite_passing_map(self):
        self.baseline["enumeration"].update(complete=False, limitations=["patch has no listfile"]); self.seal()
        report = self.sweep()
        self.assertEqual("pass", report["cases"][0]["status"])
        self.assertEqual("partial", report["status"])
        self.assertFalse(report["required_ready"])

    def test_limit_accounts_for_every_selected_path(self):
        second = r"data\global\tiles\second.ds1"
        self.baseline["assets"][second] = copy.deepcopy(self.baseline["assets"][self.map_name])
        self.providers[ARCHIVES[0]][second] = self.fixture["data"]; self.seal()
        report = self.sweep(limit=1)
        self.assertEqual(2, report["selected"])
        self.assertEqual(2, len(report["cases"]))
        self.assertEqual(["pass", "not_run"], [c["status"] for c in report["cases"]])
        self.assertEqual("partial", report["status"])

    def test_empty_map_selection_is_unavailable(self):
        del self.baseline["assets"][self.map_name]; self.seal()
        report = self.sweep()
        self.assertEqual(0, report["selected"])
        self.assertEqual("unavailable", report["status"])

    def test_archive_changes_during_run_invalidate_qualification(self):
        with self.reader() as reader:
            (self.root / ARCHIVES[0]).write_bytes(b"changed during run")
            with self.assertRaisesRegex(ValueError, "identity"):
                reader.verify_files()

    def test_stale_probe_leaves_all_selected_cases_unavailable(self):
        with self.reader() as reader, patch.object(ds1_reference, "probe_identity", side_effect=ValueError("rebuild required")):
            report = ds1_reference.sweep_catalogue(self.baseline, reader, self.probe, self.root / "stale")
        self.assertEqual("unavailable", report["status"])
        self.assertEqual(1, len(report["cases"]))
        self.assertFalse(report["required_ready"])


class OriginalObservationTests(CorpusFixture):
    """Authored transport observations test accounting, never game equivalence."""
    def setUp(self):
        super().setUp()
        self.saved = self.root / "saved.ds1"; self.saved.write_bytes(self.fixture["data"])
        self.contract = {"schema": "ds1edit.contract/1", "id": "authored-ds1-loader", "kind": "ds1-loader",
            "baseline_digest": self.baseline["digest"], "required": True,
            "reference": {"module": "D2Common.dll", "rva": 0xb560, "function_bytes_sha256": digest(b"authored routine"),
                          "abi_recipe_digest": "", "adapter_digest": digest(b"authored adapter")},
            "abi_recipe": {"verified": True, "complete_function_body": True, "required_state_known": True,
                           "processing_stage": "raw-ds1-before-id-remap"},
            "outputs": ["map"], "domain": {"axes": {"version": {"required": True, "values": [18]}}},
            "normalizations": [], "limitations": ["Authored transport unit fixture; no original binary executed."]}
        self.contract["reference"]["abi_recipe_digest"] = canonical_digest(self.contract["abi_recipe"])
        self.contract["digest"] = canonical_digest(self.contract)
        self.observed = {"baseline_digest": self.baseline["digest"], "module_sha256": self.baseline["binaries"]["D2Common.dll"],
            "function_bytes_sha256": self.contract["reference"]["function_bytes_sha256"],
            "adapter_digest": self.contract["reference"]["adapter_digest"], "verified_before_call": True,
            "processing_stage": "raw-ds1-before-id-remap", "input_sha256": digest(self.fixture["data"]),
            "accepted": True, "observed_fields": list(self.fixture["expected"]),
            "map": copy.deepcopy(self.fixture["expected"]), "evidence": ["authored observation"]}
        outer = self
        class Session:
            baseline = outer.baseline
            def observe_saved_map(self, contract, path):
                outer.assertEqual(outer.fixture["data"], Path(path).read_bytes())
                return outer.observed
        self.session = Session()

    def compare(self, session=True):
        with patch.object(ds1_reference, "probe_identity", return_value=self.provenance), patch.object(
                ds1_reference.subprocess, "run", side_effect=self.child):
            return ds1_reference.compare_saved_map(self.saved, self.fixture["expected"], self.contract,
                self.session if session else None, self.probe, self.root / "observations")

    def test_authored_complete_observation_compares_all_fields(self):
        result = self.compare()
        self.assertEqual("pass", result["status"])
        self.assertEqual("live", result["lane"])
        self.assertEqual(1, result["coverage"]["distinct_inputs"])

    def test_native_session_absence_is_unavailable(self):
        self.assertEqual("unavailable", self.compare(session=False)["status"])

    def test_wrong_original_function_bytes_are_unavailable(self):
        self.observed["function_bytes_sha256"] = "0" * 64
        self.assertEqual("unavailable", self.compare()["status"])

    def test_wrong_input_or_adapter_is_unavailable(self):
        for key in ("input_sha256", "adapter_digest", "module_sha256"):
            with self.subTest(key=key):
                before = self.observed[key]; self.observed[key] = "0" * 64
                self.assertEqual("unavailable", self.compare()["status"])
                self.observed[key] = before

    def test_wrong_baseline_is_unavailable(self):
        self.contract["baseline_digest"] = "0" * 64
        self.contract["digest"] = canonical_digest(self.contract)
        self.assertEqual("unavailable", self.compare()["status"])

    def test_unverified_recipe_never_invokes_session(self):
        self.contract["abi_recipe"]["verified"] = False
        self.contract["reference"]["abi_recipe_digest"] = canonical_digest(self.contract["abi_recipe"])
        self.contract["digest"] = canonical_digest(self.contract)
        with patch.object(self.session, "observe_saved_map", side_effect=AssertionError("must not call")):
            self.assertEqual("unavailable", self.compare()["status"])

    def test_missing_observation_fields_is_partial(self):
        self.observed["observed_fields"].remove("paths")
        del self.observed["map"]["paths"]
        self.assertEqual("partial", self.compare()["status"])

    def test_processed_object_ids_cannot_be_compared_as_raw(self):
        self.observed["processing_stage"] = "after-object-id-remap"
        self.assertEqual("unavailable", self.compare()["status"])

    def test_original_rejecting_expected_valid_tail_is_mismatch(self):
        self.observed["accepted"] = False
        self.assertEqual("mismatch", self.compare()["status"])

    def test_altered_object_path_and_tile_each_fail(self):
        for field in ("objects", "paths", "walls"):
            with self.subTest(field=field):
                self.observed["map"] = copy.deepcopy(self.fixture["expected"])
                if field == "objects": self.observed["map"][field][0]["id"] += 1
                elif field == "paths": self.observed["map"][field][0]["points"][0][2] += 1
                else: self.observed["map"][field][1][1] ^= 1
                result = self.compare()
                self.assertEqual("mismatch", result["status"])
                self.assertTrue(any(field in failure["path"] for failure in result["failures"]))

    def test_wrong_wall_layer_order_is_mismatch(self):
        self.observed["map"]["walls"][0], self.observed["map"]["walls"][1] = (
            self.observed["map"]["walls"][1], self.observed["map"]["walls"][0])
        result = self.compare()
        self.assertEqual("mismatch", result["status"])
        self.assertTrue(any("walls" in failure["path"] for failure in result["failures"]))

    def test_missing_declared_expectation_is_accounted_as_unavailable(self):
        expected = self.root / "expected.json"; expected.write_text(json.dumps(self.fixture["expected"]))
        cases = self.root / "cases.json"
        cases.write_text(json.dumps({"schema": "ds1edit.ds1-reference-cases/1", "cases": [
            {"id": "valid", "input": "saved.ds1", "expected": "expected.json"},
            {"id": "missing", "input": "saved.ds1", "expected": "missing.json"}]}))
        contract = self.root / "contract.json"; contract.write_text(json.dumps(self.contract))
        with patch.object(ds1_reference, "probe_identity", return_value=self.provenance), patch.object(
                ds1_reference.subprocess, "run", side_effect=self.child):
            report = ds1_reference.run_declared_references(self.baseline, cases, contract, self.probe,
                                                          self.root / "profile", self.session)
        self.assertEqual(["pass", "unavailable"], [case["status"] for case in report["cases"]])
        self.assertFalse(report["required_ready"])


if __name__ == "__main__":
    unittest.main()
