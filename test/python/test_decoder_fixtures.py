"""Committed decoder vectors have reproducible bytes and explicit limitations."""
from pathlib import Path
import json
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "test/fixtures"))
from make_dcc_fixtures import make_fixture
from make_visual_fixtures import build


class DecoderFixturesTests(unittest.TestCase):
    def test_all_replay_inputs_and_expectations_are_reproducible(self):
        files,profile=build()
        folder=ROOT/"test/fixtures/visual"
        for name,data in files.items():
            with self.subTest(name=name): self.assertEqual(data,(folder/name).read_bytes())
        self.assertEqual(profile,json.loads((folder/"authored-cases.json").read_text()))

    def test_authored_dcc_bytes_and_metadata_are_reproducible(self):
        for kind in ("dcc-flat-delta", "dcc-raw-pixels", "dcc-moving-equal"):
            with self.subTest(kind=kind):
                data, expected = make_fixture(kind)
                folder = ROOT / "test/fixtures/visual"
                self.assertEqual(data, (folder / (kind + ".dcc")).read_bytes())
                self.assertEqual(expected, json.loads((folder / (kind + ".json")).read_text()))
                self.assertTrue(expected["limitations"])
                self.assertEqual("ds1edit.authored-frames/1", expected["schema"])
                for frame in expected["frames"]:
                    self.assertEqual(frame["width"] * frame["height"], len(frame["pixels"]))


if __name__ == "__main__":
    unittest.main()
