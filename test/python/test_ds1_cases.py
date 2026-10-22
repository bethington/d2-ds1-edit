"""Authored format layouts and explicit canonical save policy, independent of C."""
import copy
from pathlib import Path
import struct
import sys
import subprocess
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "test/fixtures"))
from make_ds1_fixtures import make_fixture, write_fixtures, VERSIONS
from scripts.equivalence.ds1_cases import canonical_map
from scripts.equivalence import ds1_cases


class DS1FixtureTests(unittest.TestCase):
    def test_matrix_includes_shipped_versions_and_boundary_cases(self):
        self.assertEqual((2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18), VERSIONS)
        for version in VERSIONS:
            with self.subTest(version=version):
                fixture = make_fixture(version)
                self.assertEqual((version, 2, 1), struct.unpack_from("<3i", fixture["data"]))
                expected = fixture["expected"]
                self.assertEqual((3, 2), (expected["width"], expected["height"]))
                self.assertEqual(len(fixture["data"]), fixture["offsets"]["end"])

    def test_act_and_file_list_thresholds_have_explicit_offsets(self):
        v2 = make_fixture(2)
        self.assertEqual(12, v2["offsets"]["tiles"])
        self.assertEqual([], v2["expected"]["files"])
        self.assertEqual(1, v2["expected"]["act"])
        v3 = make_fixture(3)
        self.assertEqual(2, struct.unpack_from("<i", v3["data"], 12)[0])
        self.assertEqual(3, make_fixture(8)["expected"]["act"])
        self.assertEqual(2, struct.unpack_from("<i", make_fixture(8)["data"], 12)[0])

    def test_stream_lengths_and_first_raw_property_bytes(self):
        for version, streams in ((2, 5), (3, 5), (4, 6), (9, 6), (10, 7), (16, 8), (18, 8)):
            fixture = make_fixture(version)
            offsets = fixture["offsets"]
            self.assertEqual(24 * streams, offsets["tiles_end"] - offsets["tiles"])
            self.assertEqual(bytes((1, 10, 32, 64)), fixture["data"][offsets["tiles"]:offsets["tiles"] + 4])

    def test_orientation_remap_stops_at_version_seven(self):
        self.assertEqual(1, make_fixture(6)["expected"]["walls"][4][4])
        self.assertEqual(3, make_fixture(7)["expected"]["walls"][4][4])

    def test_object_flags_threshold_and_zero_objects(self):
        self.assertEqual(0, make_fixture(5)["expected"]["objects"][0]["flags"])
        self.assertEqual(0x12345678, make_fixture(6)["expected"]["objects"][0]["flags"])
        self.assertEqual([], make_fixture(18, with_objects=False)["expected"]["objects"])
        self.assertEqual([], make_fixture(18, with_objects=False)["expected"]["paths"])

    def test_group_unknown_and_pre_group_word_thresholds(self):
        self.assertEqual([], make_fixture(10)["expected"]["groups"])
        self.assertEqual(0, make_fixture(12)["expected"]["groups"][0][4])
        self.assertEqual(0x23456789, make_fixture(13)["expected"]["groups"][0][4])
        v18 = make_fixture(18)
        group_offset = v18["offsets"]["groups"]
        self.assertEqual((0x13579, 1), struct.unpack_from("<2i", v18["data"], group_offset))

    def test_version_eleven_is_immediately_before_group_records(self):
        fixture = make_fixture(11)
        self.assertEqual(2, fixture["expected"]["tag_type"])
        self.assertEqual(1, fixture["expected"]["layer_counts"]["tag"])
        self.assertEqual([], fixture["expected"]["groups"])
        self.assertEqual(fixture["offsets"]["groups"], fixture["offsets"]["end"])

    def test_path_action_threshold(self):
        self.assertEqual([[6, 7, 1], [8, 9, 1]], make_fixture(14)["expected"]["paths"][0]["points"])
        self.assertEqual([[6, 7, 7], [8, 9, 8]], make_fixture(15)["expected"]["paths"][0]["points"])

    def test_named_short_group_tail_is_dword_aligned_and_zero_filled(self):
        fixture = make_fixture(12, short_group=True)
        self.assertEqual([[1, 0, 0, 0, 0]], fixture["expected"]["groups"])
        self.assertEqual(8, fixture["offsets"]["end"] - fixture["offsets"]["groups"])
        self.assertEqual([], fixture["expected"]["paths"])

    def test_snapshot_policy_is_explicit_and_does_not_mutate_input(self):
        original = make_fixture(3)["expected"]
        before = copy.deepcopy(original)
        self.assertEqual(original, canonical_map(original, {}))
        upgraded = canonical_map(original, {"normalizations": [{"name": "ds1_writer_upgrade_v18", "source_version": 3}]})
        self.assertEqual(18, upgraded["version"])
        self.assertEqual(before, original)
        upgraded["version"] = 3
        self.assertEqual(before, upgraded)

    def test_unknown_or_misapplied_policy_is_refused(self):
        snapshot = make_fixture(3)["expected"]
        for rule in ({"name": "ignore_everything"},
                     {"name": "ds1_writer_upgrade_v18", "source_version": 8}):
            with self.subTest(rule=rule), self.assertRaises(ValueError):
                canonical_map(snapshot, {"normalizations": [rule]})

    def test_snapshot_cell_cardinality_and_dimensions_are_checked(self):
        for change in (lambda s: s.update(width=-1), lambda s: s["walls"].pop()):
            snapshot = make_fixture(18)["expected"]
            change(snapshot)
            with self.assertRaises(ValueError):
                canonical_map(snapshot, {})


class AuthoredRunnerTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix="ds1 cases spaces ")
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.fixtures = self.root / "fixtures"
        write_fixtures(self.fixtures)
        self.probe = self.root / "candidate probe.exe"
        self.probe.write_bytes(b"mock executable")
        self.returncode = 0

    def process(self, args, **kwargs):
        self.assertIsInstance(args, list)
        self.assertFalse(kwargs.get("shell", False))
        source = Path(args[2]).with_suffix(".json")
        Path(args[4]).write_bytes(source.read_bytes())
        return subprocess.CompletedProcess(args, self.returncode, "out", "err")

    def run_cases(self):
        with patch.object(ds1_cases.subprocess, "run", side_effect=self.process):
            return ds1_cases.run_authored_cases(self.probe, self.fixtures, self.root / "results")

    def test_complete_authored_selection_passes_and_preserves_evidence(self):
        report = self.run_cases()
        self.assertEqual("pass", report["status"])
        self.assertEqual(19, len(report["cases"]))
        self.assertTrue(Path(report["run_dir"]).joinpath("results.json").is_file())

    def test_missing_matrix_case_cannot_be_dropped_from_selection(self):
        (self.fixtures / "v17.ds1").unlink()
        report = self.run_cases()
        self.assertEqual("unavailable", report["status"])
        self.assertEqual(19, len(report["cases"]))
        self.assertEqual("unavailable", next(c["status"] for c in report["cases"] if c["id"] == "v17"))

    def test_failed_probe_with_valid_output_is_not_success(self):
        self.returncode = 4
        report = self.run_cases()
        self.assertEqual("unavailable", report["status"])
        self.assertTrue(all(c["status"] == "unavailable" for c in report["cases"]))


if __name__ == "__main__":
    unittest.main()
