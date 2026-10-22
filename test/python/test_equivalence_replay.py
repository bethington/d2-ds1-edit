"""Portable replay orchestration never imports fleet or MPQ implementations."""
import copy
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from scripts.equivalence import replay as replay_module
from scripts.equivalence.contracts import canonical_digest
from test_equivalence_contracts import evidence, reseal_capture, sealed


class ReplayTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix="replay paths with spaces ")
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.baseline, self.contract, self.capture, _ = evidence()
        self.probe = self.root / "probe executable.exe"
        self.probe.write_bytes(b"authored placeholder; execution mocked")
        self.vectors = [{"id": str(i), "input": {"palette_hex": bytes(1024).hex(),
                         "palette_kind": "authored", "rgb": [i, 2, 3]}} for i in (1, 2)]
        fixture = {"schema": "ds1edit.palette-inputs/1", "generator": "authored-unit", "seed": 0, "vectors": self.vectors}
        self.contract.update(kind="palette-nearest", outputs=["index", "writes"],
            domain={"vector_count": 2, "fixture_digest": canonical_digest(fixture),
                    "axes": {"palette_kind": {"required": True, "values": ["authored"]}}})
        sealed(self.contract)
        self.capture.update(contract_digest=self.contract["digest"],
            vectors=[{**v, "output": {"index": i, "writes": []}} for v, i in zip(self.vectors, (8, 9))])
        reseal_capture(self.capture)
        (self.root / "contracts").mkdir()
        (self.root / "fixtures").mkdir()
        self.contract_path = self.root / "contracts/contract.json"
        self.baseline_path = self.root / "fixtures/baseline.json"
        self.capture_path = self.root / "fixtures/reference.json"
        self.fixture_path = self.root / "fixtures/palette-nearest-inputs.json"
        for path, value in ((self.contract_path, self.contract), (self.baseline_path, self.baseline),
                            (self.capture_path, self.capture), (self.fixture_path, fixture)):
            path.write_text(json.dumps(value))
        self.returncode, self.indices, self.stale_source = 0, [8, 9], False

    def process(self, args, **kwargs):
        self.assertIsInstance(args, list)
        self.assertFalse(kwargs.get("shell", False))
        if args[-1] == "--build-info":
            info = {"compiler": "authored test", "configuration": "Release", "platform": "test-32",
                    "source_digest": ("9" if self.stale_source else "f") * 64}
            return subprocess.CompletedProcess(args, 0, json.dumps(info), "")
        output = Path(args[args.index("--out") + 1])
        self.assertFalse(output.exists())
        output.write_text(json.dumps({"indices": self.indices}))
        return subprocess.CompletedProcess(args, self.returncode, "child out", "child err")

    def run_replay(self):
        with patch.dict(sys.modules, {"mpyq": None, "tools.d2mpq": None,
                                     "scripts.equivalence.fleet_adapter": None}), \
             patch.object(replay_module, "source_digest", return_value="f" * 64), \
             patch.object(replay_module.subprocess, "run", side_effect=self.process):
            return replay_module.replay(self.contract_path, self.baseline_path,
                    self.capture_path, self.probe, self.root / "results")

    def test_replay_without_game_dependencies_and_with_spaces(self):
        result = self.run_replay()
        self.assertEqual("pass", result["status"])
        self.assertEqual(2, result["coverage"]["distinct_inputs"])
        self.assertEqual(hashlib.sha256(self.probe.read_bytes()).hexdigest(),
                         result["provenance"]["executable_sha256"])
        self.assertTrue(Path(result["artifacts"]["run_dir"]).joinpath("result.json").is_file())

    def test_missing_probe_is_unavailable(self):
        self.probe.unlink()
        self.assertEqual("unavailable", self.run_replay()["status"])

    def test_nonzero_probe_with_output_cannot_pass(self):
        self.returncode = 5
        result = self.run_replay()
        self.assertEqual("unavailable", result["status"])
        self.assertIn("5", result["failures"][0]["reason"])

    def test_changed_fixture_is_refused(self):
        fixture = json.loads(self.fixture_path.read_text())
        fixture["vectors"][0]["input"]["rgb"][0] = 255
        self.fixture_path.write_text(json.dumps(fixture))
        with self.assertRaises(ValueError):
            self.run_replay()

    def test_changed_capture_hash_is_refused(self):
        self.capture["vectors"][0]["output"]["index"] = 77
        self.capture_path.write_text(json.dumps(self.capture))
        with self.assertRaises(ValueError):
            self.run_replay()

    def test_reordered_reference_query_ids_are_refused(self):
        self.capture["vectors"].reverse()
        reseal_capture(self.capture)
        self.capture_path.write_text(json.dumps(self.capture))
        with self.assertRaises(ValueError):
            self.run_replay()

    def test_wrong_output_cardinality_is_unavailable(self):
        self.indices = [8]
        self.assertEqual("unavailable", self.run_replay()["status"])

    def test_wrong_indices_are_mismatch(self):
        self.indices = [8, 8]
        result = self.run_replay()
        self.assertEqual("mismatch", result["status"])
        self.assertEqual("2", result["failures"][0]["vector_id"])

    def test_stale_compiled_source_identity_is_unavailable(self):
        self.stale_source = True
        self.assertEqual("unavailable", self.run_replay()["status"])

    def test_missing_capture_provenance_is_refused(self):
        del self.capture["evidence"]
        sealed(self.capture)
        self.capture_path.write_text(json.dumps(self.capture))
        with self.assertRaises(ValueError):
            self.run_replay()


if __name__ == "__main__":
    unittest.main()
