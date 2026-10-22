"""Authored value vectors/negative controls; these are not game captures."""
from pathlib import Path
import struct
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT)); sys.path.insert(0, str(ROOT / "test/fixtures"))
from make_animdata_fixture import RECORDS, make_fixture
from make_ds1_fixtures import OLD_ORIENTATIONS
from scripts.equivalence.compare import field_differences


class AuthoredVisualValuesTests(unittest.TestCase):
    def test_committed_animdata_is_reproducible_and_has_all_256_buckets(self):
        data = (ROOT / "test/equivalence/fixtures/animdata-authored.bin").read_bytes()
        self.assertEqual(make_fixture(), data)
        position, records = 0, []
        for bucket in range(256):
            count, = struct.unpack_from("<I", data, position); position += 4
            for _ in range(count):
                name, frames, speed = struct.unpack_from("<8sii", data, position)
                self.assertEqual(bucket, sum(name) % 256)
                records.append((name, frames, speed)); position += 160
        self.assertEqual(len(data), position)
        self.assertEqual(sorted(RECORDS), sorted(records))

    def test_wrong_record_stride_is_detected_by_shared_comparator(self):
        data = make_fixture()
        start = data.index(b"ABCDEF12")
        reference = {"name": "BACDEF12", "frames": 31, "speed": 128}
        name, frames, speed = struct.unpack_from("<8sii", data, start + 164)
        mutant = {"name": name.decode("latin-1"), "frames": frames, "speed": speed}
        self.assertTrue(field_differences(reference, mutant))

    def test_case_sensitive_hash_control_fails(self):
        query = b"abcDEF12"
        reference = {"bucket": sum(query.upper()) % 256}
        self.assertTrue(field_differences(reference, {"bucket": sum(query) % 256}))

    def test_seven_bit_main_index_control_does_not_ignore_raw_flag(self):
        prop3, prop4 = 0x30, 0x04
        # Native tile_properties checks this independent prop4 flag for every
        # six-bit main/eight-bit sub key through the actual association code.
        self.assertTrue(field_differences({"main_index": 3},
            {"main_index": (prop3 >> 4) | ((prop4 & 7) << 4)}))

    def test_identity_orientation_table_is_detected(self):
        # The native legacy-reader case independently runs every raw input.
        differences = field_differences(list(OLD_ORIENTATIONS), list(range(25)))
        self.assertTrue(differences)
        self.assertTrue(any(difference["path"] == "$[3]" for difference in differences))


if __name__ == "__main__":
    unittest.main()
