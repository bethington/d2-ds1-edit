import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
from scripts.equivalence import ds1_probe


class DS1ProbeIdentityTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(); self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.probe = self.root / "probe.exe"; self.probe.write_bytes(b"authored probe")
        self.info = {"compiler": "authored", "configuration": "Release", "platform": "authored-x86",
                     "source_digest": ds1_probe.source_digest()}
        self.returncode = 0

    def process(self, args, **kwargs):
        self.assertEqual([str(self.probe), "--build-info"], args)
        self.assertFalse(kwargs.get("shell", False))
        return subprocess.CompletedProcess(args, self.returncode, json.dumps(self.info).encode(), b"diagnostic")

    def identity(self):
        with patch.object(ds1_probe.subprocess, "run", side_effect=self.process):
            return ds1_probe.probe_identity(self.probe, self.root)

    def test_identity_binds_embedded_source_and_executable(self):
        result = self.identity()
        self.assertEqual(self.info["source_digest"], result["source_digest"])
        self.assertEqual("Release", result["build"]["configuration"])
        self.assertEqual(ds1_probe.file_digest(self.probe), result["executable_sha256"])

    def test_stale_embedded_source_is_unavailable(self):
        self.info["source_digest"] = "0" * 64
        with self.assertRaisesRegex(ValueError, "rebuild"):
            self.identity()

    def test_failed_process_with_plausible_identity_is_unavailable(self):
        self.returncode = 2
        with self.assertRaisesRegex(ValueError, "build identity"):
            self.identity()

    def test_absent_compiler_is_unavailable(self):
        del self.info["compiler"]
        with self.assertRaisesRegex(ValueError, "incomplete"):
            self.identity()

    def test_source_manifest_includes_real_parser_growth_and_state(self):
        sources = ds1_probe.source_files()
        for name in ("src/core/ds1.c", "src/core/ds1_objects.c", "src/misc.c", "src/structs.h",
                     "test/support/editor_test_state.c", "test/test_ds1_reference_probe.c"):
            self.assertIn(name, sources)
        self.assertEqual(len(sources), len(set(sources)))

    def test_explicit_resource_manifest_uses_its_own_source_scope(self):
        manifest = self.root / "sources.json"
        manifest.write_text(json.dumps(["src/core/resource_resolution.c"]))
        self.info["source_digest"] = ds1_probe.source_digest(manifest)
        with patch.object(ds1_probe.subprocess, "run", side_effect=self.process):
            result = ds1_probe.probe_identity(self.probe, self.root, manifest)
        self.assertEqual(["src/core/resource_resolution.c"], result["source_scope"])


if __name__ == "__main__":
    unittest.main()
