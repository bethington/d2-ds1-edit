"""Portable regression tests for the golden runner; never launch the editor."""

from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

from PIL import Image

SCRIPT_DIR = Path(__file__).resolve().parents[2] / "scripts"
sys.path.insert(0, str(SCRIPT_DIR))
import run_golden_tests as runner


class RenderCaseTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix="ds1 runner spaces ")
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.output = self.root / "actual frame.bmp"
        self.exe = self.root / "editor executable.exe"

    def render(self, **kwargs):
        self.assertTrue(callable(getattr(runner, "render_case", None)),
                        "render_case must expose process and image outcomes")
        return runner.render_case(self.exe, self.root, ("1", "2"),
                                  "virtual map with spaces.ds1", self.output,
                                  **kwargs)

    def fresh_image(self, returncode=0, stdout="render output", stderr="diagnostic"):
        def complete(*args, **kwargs):
            Image.new("RGB", (2, 2), (20, 16, 4)).save(self.output)
            return subprocess.CompletedProcess(args[0], returncode, stdout, stderr)
        return complete

    def test_nonzero_exit_with_nonempty_output_fails(self):
        with patch.object(runner.subprocess, "run", side_effect=self.fresh_image(9)):
            result = self.render()
        self.assertFalse(result.ok)
        self.assertEqual(9, result.returncode)
        self.assertIn("exit", result.reason.lower())
        self.assertEqual("render output", result.stdout)
        self.assertEqual("diagnostic", result.stderr)

    def test_zero_exit_without_output_fails(self):
        with patch.object(runner.subprocess, "run", return_value=
                          subprocess.CompletedProcess([], 0, "out", "err")):
            result = self.render()
        self.assertFalse(result.ok)
        self.assertIn("output", result.reason.lower())
        self.assertEqual(0, result.returncode)

    def test_stale_output_is_refused(self):
        self.output.write_bytes(b"previous output")
        with patch.object(runner.subprocess, "run") as process:
            result = self.render()
        self.assertFalse(result.ok)
        self.assertIn("exists", result.reason)
        process.assert_not_called()
        self.assertEqual(b"previous output", self.output.read_bytes())

    def test_invalid_image_fails(self):
        def complete(*args, **kwargs):
            self.output.write_bytes(b"not a bitmap")
            return subprocess.CompletedProcess([], 0, "out", "err")
        with patch.object(runner.subprocess, "run", side_effect=complete):
            result = self.render()
        self.assertFalse(result.ok)
        self.assertIn("image", result.reason)
        self.assertEqual("err", result.stderr)

    def test_timeout_and_oserror_are_reported(self):
        failures = [
            (subprocess.TimeoutExpired(["editor"], 3, output=b"partial",
                                       stderr=b"timeout detail"), "timeout"),
            (FileNotFoundError("missing executable"), "start"),
        ]
        for error, reason in failures:
            with self.subTest(error=error), patch.object(runner.subprocess, "run",
                                                       side_effect=error):
                result = self.render(timeout_s=3)
                self.assertFalse(result.ok)
                self.assertIn(reason, result.reason.lower())
                if isinstance(error, subprocess.TimeoutExpired):
                    self.assertEqual("partial", result.stdout)
                    self.assertEqual("timeout detail", result.stderr)

    def test_legacy_wrapper_rejects_nonzero_output(self):
        with patch.object(runner, "EXE", str(self.exe)), \
             patch.object(runner, "BIN_DIR", str(self.root)), \
             patch.object(runner.subprocess, "run", side_effect=self.fresh_image(9)):
            self.assertFalse(runner.render_headless("1", "2", "map.ds1",
                                                    str(self.output)))

    def test_valid_fresh_image_passes(self):
        with patch.object(runner.subprocess, "run", side_effect=self.fresh_image()):
            result = self.render()
        self.assertTrue(result.ok, result.reason)
        self.assertEqual(0, result.returncode)
        self.assertEqual("diagnostic", result.stderr)

    def test_executable_and_output_paths_with_spaces(self):
        with patch.object(runner.subprocess, "run", side_effect=self.fresh_image()) as process:
            result = self.render()
        self.assertTrue(result.ok)
        args, kwargs = process.call_args
        self.assertIsInstance(args[0], list)
        self.assertEqual(str(self.exe), args[0][0])
        self.assertEqual("virtual map with spaces.ds1", args[0][1])
        self.assertEqual(str(self.output), args[0][-1])
        self.assertFalse(kwargs.get("shell", False))
        self.assertEqual(self.root, Path(kwargs["cwd"]))


if __name__ == "__main__":
    unittest.main()
