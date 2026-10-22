import json
import io
from pathlib import Path
import sys
import subprocess
import tempfile
import unittest
from unittest.mock import patch
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "test/fixtures"))
from make_ds1_fixtures import make_fixture
from scripts.equivalence.ds1_save_cases import parse_v18
from scripts.equivalence import ds1_save_cases


class IndependentSavedMapTests(unittest.TestCase):
    def test_authored_complete_v18_layout(self):
        fixture = make_fixture(18)
        self.assertEqual(fixture["expected"], parse_v18(fixture["data"]))

    def test_missing_objects_and_paths(self):
        fixture = make_fixture(18, with_objects=False)
        self.assertEqual(fixture["expected"], parse_v18(fixture["data"]))

    def test_each_truncated_prefix_is_rejected(self):
        data = make_fixture(18)["data"]
        for end in range(len(data)):
            with self.subTest(end=end), self.assertRaises(ValueError):
                parse_v18(data[:end])

    def test_changed_nonfirst_layer_is_visible(self):
        fixture = make_fixture(18)
        data = bytearray(fixture["data"])
        data[fixture["offsets"]["tiles"] + 48 + 1] ^= 1
        self.assertNotEqual(fixture["expected"]["walls"], parse_v18(data)["walls"])

    def test_trailing_bytes_are_rejected(self):
        with self.assertRaisesRegex(ValueError, "unconsumed"):
            parse_v18(make_fixture(18)["data"] + b"extra")


class SaveRunnerTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.probe = self.root / "probe.exe"; self.probe.write_bytes(b"authored probe")
        self.fixtures = self.root / "fixtures"; self.fixtures.mkdir()
        self.fixture = make_fixture(18)
        (self.fixtures / "v18.ds1").write_bytes(self.fixture["data"])
        (self.fixtures / "v18.json").write_text(json.dumps(self.fixture["expected"]))
        self.failed_verb = None
        self.case_name = "v18"
        self.reject = False
        self.rejection_code = 3
        self.rejection_marker = b"DS1_SAVE_REJECTED legacy_tag_conversion_unverified\n"
        self.output_on_rejection = self.change_source = False

    def legacy_fixture(self):
        self.case_name = "v03"
        self.fixture = make_fixture(3)
        (self.fixtures / "v03.ds1").write_bytes(self.fixture["data"])
        (self.fixtures / "v03.json").write_text(json.dumps(self.fixture["expected"]))
        self.reject = True

    def child(self, args, **kwargs):
        self.assertFalse(kwargs.get("shell"))
        if self.reject and args[1] == "save":
            if self.output_on_rejection:
                Path(args[4]).write_bytes(self.fixture["data"])
            if self.change_source:
                Path(args[2]).write_bytes(b"unexpected change")
            return subprocess.CompletedProcess(args, self.rejection_code, self.rejection_marker, b"rejected")
        Path(args[4]).write_bytes(self.fixture["data"] if args[1] == "save" else
                                 json.dumps(self.fixture["expected"]).encode())
        return subprocess.CompletedProcess(args, 1 if args[1] == self.failed_verb else 0, b"out", b"err")

    def run_cases(self):
        with patch.object(ds1_save_cases, "AUTHORED_CASES", (self.case_name,)), patch.object(
                ds1_save_cases.subprocess, "run", side_effect=self.child):
            return ds1_save_cases.run_cases(self.probe, self.fixtures, self.root / "results")

    def test_success_retains_independent_and_actual_fields(self):
        report = self.run_cases()
        self.assertEqual("pass", report["status"])
        self.assertTrue((Path(report["run_dir"]) / "v18/independent.json").is_file())

    def test_failed_save_with_valid_file_is_unavailable(self):
        self.failed_verb = "save"
        self.assertEqual("unavailable", self.run_cases()["status"])

    def test_failed_reload_with_valid_snapshot_is_unavailable(self):
        self.failed_verb = "dump"
        self.assertEqual("unavailable", self.run_cases()["status"])

    def test_missing_expectation_is_unavailable(self):
        (self.fixtures / "v18.json").unlink()
        self.assertEqual("unavailable", self.run_cases()["status"])

    def test_safe_legacy_rejection_is_separate_from_preservation_pass(self):
        self.legacy_fixture()
        report = self.run_cases()
        self.assertEqual("rejected_expected", report["cases"][0]["status"])
        self.assertEqual("partial", report["status"])
        self.assertEqual(0, report["preserved"])
        self.assertEqual(1, report["rejected_expected"])
        self.assertFalse(report["required_ready"])

    def test_io_failure_cannot_be_accepted_as_legacy_guard(self):
        self.legacy_fixture(); self.rejection_code = 1
        self.assertEqual("unavailable", self.run_cases()["status"])

    def test_unidentified_exit_three_is_not_expected_rejection(self):
        self.legacy_fixture(); self.rejection_marker = b"unexpected failure"
        self.assertEqual("unavailable", self.run_cases()["status"])

    def test_rejection_after_producing_file_is_mismatch(self):
        self.legacy_fixture(); self.output_on_rejection = True
        self.assertEqual("mismatch", self.run_cases()["status"])

    def test_rejection_after_changing_source_is_mismatch(self):
        self.legacy_fixture(); self.change_source = True
        self.assertEqual("mismatch", self.run_cases()["status"])

    def test_rejecting_modern_map_is_unavailable(self):
        self.reject = True
        self.assertEqual("unavailable", self.run_cases()["status"])

    def test_complete_preservation_remains_ready(self):
        report = self.run_cases()
        self.assertEqual(1, report["preserved"])
        self.assertEqual(0, report["rejected_expected"])
        self.assertTrue(report["required_ready"])

    def test_unverified_legacy_save_cannot_be_accepted(self):
        self.legacy_fixture(); self.reject = False
        self.assertEqual("mismatch", self.run_cases()["status"])

    def test_empty_selection_cannot_be_ready(self):
        with patch.object(ds1_save_cases, "AUTHORED_CASES", ()):
            report = ds1_save_cases.run_cases(self.probe, self.fixtures, self.root / "empty")
        self.assertEqual("unavailable", report["status"])
        self.assertFalse(report["required_ready"])

    def test_partial_report_cli_cannot_qualify_release(self):
        report = {"preserved": 17, "selected": 19, "rejected_expected": 2,
                  "required_ready": False, "run_dir": "authored", "status": "partial"}
        with patch.object(sys, "argv", ["ds1_save_cases", "--probe", str(self.probe),
                "--fixtures", str(self.fixtures), "--out-dir", str(self.root / "cli")]), patch.object(
                ds1_save_cases, "run_cases", return_value=report), patch("sys.stdout", new_callable=io.StringIO) as out:
            self.assertEqual(1, ds1_save_cases.main())
            self.assertIn("required_ready=False", out.getvalue())


if __name__ == "__main__":
    unittest.main()
