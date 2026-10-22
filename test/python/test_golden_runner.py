"""Portable regression tests for the golden runner; never launch the editor."""

from pathlib import Path
import subprocess
import argparse
import contextlib
import io
import json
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

    def test_child_preferences_environment_is_isolated_without_changing_parent(self):
        import os
        child_env={"APPDATA":str(self.root/"child-prefs"),"XDG_CONFIG_HOME":str(self.root/"child-prefs")}
        with patch.dict(os.environ,{"APPDATA":"parent-prefs"}),patch.object(
                runner.subprocess,"run",side_effect=self.fresh_image()) as child:
            result=self.render(env=child_env)
            self.assertTrue(result.ok)
            self.assertEqual(child_env,child.call_args.kwargs["env"])
            self.assertEqual("parent-prefs",os.environ["APPDATA"])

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


class SuiteTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix="ds1 suite ")
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.assets = self.root / "assets"
        self.golden = self.root / "golden"
        self.assets.mkdir()
        self.golden.mkdir()
        self.exe = self.root / "editor executable.exe"
        self.exe.touch()
        self.names = ["one"]
        self.actual_color = (20, 16, 4)
        self.options = argparse.Namespace(exe=self.exe, assets_dir=self.assets,
                                          golden_dir=self.golden,
                                          artifacts_dir=self.root / "artifacts",
                                          tolerance=0, update=False)

    def make_map(self, name="one", ini="1 2 virtual map.ds1"):
        (self.assets / (name + ".ini")).write_text(ini, encoding="utf-8")
        Image.new("RGB", (2, 2), (20, 16, 4)).save(self.golden / (name + ".png"))

    def rendered(self, exe, cwd, ids, path, output, **kwargs):
        Image.new("RGB", (2, 2), self.actual_color).save(output)
        return runner.RenderResult(True, "rendered", 0, "out", "err")

    def main(self, extra=()):
        argv = ["--exe", str(self.exe), "--assets-dir", str(self.assets),
                "--golden-dir", str(self.golden), "--artifacts-dir",
                str(self.options.artifacts_dir), *extra]
        with patch.object(runner, "CORE_MAPS", self.names), \
             patch.object(runner, "render_case", side_effect=self.rendered,
                          create=True) as render, \
             contextlib.redirect_stdout(io.StringIO()), \
             contextlib.redirect_stderr(io.StringIO()):
            self.assertIn("argv", __import__("inspect").signature(runner.main).parameters,
                          "main must accept explicit CLI arguments")
            rc = runner.main(argv)
        return rc, render

    def suite(self, names):
        self.assertTrue(callable(getattr(runner, "run_suite", None)),
                        "run_suite must account for selected cases")
        with patch.object(runner, "render_case", side_effect=self.rendered) as render, \
             contextlib.redirect_stdout(io.StringIO()):
            result = runner.run_suite(names, self.options)
        return result, render

    def test_legacy_all_skipped_is_not_success(self):
        with patch.object(runner, "CORE_MAPS", self.names), \
             patch.object(runner, "GOLDEN_DIR", str(self.golden)), \
             patch.object(runner, "ASSETS_DIR", str(self.assets)), \
             patch.object(runner, "EXE", str(self.exe)), \
             patch.object(sys, "argv", ["run_golden_tests.py"]), \
             contextlib.redirect_stdout(io.StringIO()):
            self.assertNotEqual(0, runner.main())

    def test_all_missing_references_fails(self):
        rc, render = self.main()
        self.assertEqual(1, rc)
        render.assert_not_called()

    def test_missing_ini_among_passes_fails(self):
        self.make_map()
        self.make_map("two")
        (self.assets / "two.ini").unlink()
        self.names = ["one", "two"]
        rc, render = self.main()
        self.assertEqual(1, rc)
        self.assertEqual(1, render.call_count)
        result, _ = self.suite(self.names)
        self.assertEqual((2, 1, 0, 1),
                         tuple(result[k] for k in ("selected", "passed", "failed", "skipped")))
        self.assertEqual("ds1edit.golden/1", result["schema"])
        self.assertEqual(["one", "two"], [c["id"] for c in result["cases"]])

    def test_invalid_ini_fails(self):
        self.make_map(ini="not numeric map.ds1")
        rc, render = self.main()
        self.assertEqual(1, rc)
        render.assert_not_called()

    def test_parse_ini_validates_ids_and_preserves_path(self):
        self.make_map(ini="# comment\n; comment\n1 2 data\\global\\tiles\\map with spaces.ds1")
        self.assertEqual(("1", "2", "data\\global\\tiles\\map with spaces.ds1"),
                         runner.parse_ini_first_entry(self.assets / "one.ini"))
        for bad in ("no 2 map.ds1", "1 nope map.ds1", "1 2", "# only comments"):
            with self.subTest(bad=bad):
                (self.assets / "one.ini").write_text(bad)
                self.assertIsNone(runner.parse_ini_first_entry(self.assets / "one.ini"))

    def test_empty_full_selection_is_configuration_failure(self):
        rc, render = self.main(["--full"])
        self.assertEqual(2, rc)
        render.assert_not_called()

    def test_missing_assets_directory_is_configuration_failure(self):
        self.assets.rmdir()
        rc, render = self.main()
        self.assertEqual(2, rc)
        render.assert_not_called()

    def test_duplicate_names_run_once(self):
        self.make_map()
        result, render = self.suite(["one", "one"])
        self.assertEqual(1, result["selected"])
        self.assertEqual(1, len(result["cases"]))
        self.assertEqual(1, render.call_count)

    def test_invalid_arguments_do_not_launch(self):
        for extra in (["--tolerance", "-1"], ["--tolerance", "256"],
                      ["--tolerance", "nope"], ["--unknown"], ["--core", "--full"]):
            with self.subTest(extra=extra):
                rc, render = self.main(extra)
                self.assertEqual(2, rc)
                render.assert_not_called()

    def test_complete_matching_suite_passes(self):
        self.make_map()
        rc, render = self.main()
        self.assertEqual(0, rc)
        self.assertEqual(1, render.call_count)

    def test_pixel_difference_is_failure(self):
        self.make_map()
        self.actual_color = (21, 16, 4)
        rc, _ = self.main(["--tolerance", "0"])
        self.assertEqual(1, rc)

    def test_failure_artifacts_survive_and_totals_match(self):
        self.make_map()
        self.actual_color = (21, 16, 4)
        report, _ = self.suite(["one", "missing"])
        saved = json.loads(Path(report["run_dir"]).joinpath("results.json").read_text())
        self.assertEqual(report, saved)
        self.assertEqual((2, 0, 1, 1), tuple(saved[k] for k in
                         ("selected", "passed", "failed", "skipped")))
        artifacts = saved["cases"][0]["artifacts"]
        for key in ("actual", "expected", "stdout", "stderr"):
            self.assertTrue(Path(artifacts[key]).is_file(), key)
        self.assertEqual("out", Path(artifacts["stdout"]).read_text())
        self.assertEqual("err", Path(artifacts["stderr"]).read_text())

    def test_repeated_runs_preserve_prior_evidence(self):
        self.make_map()
        first, _ = self.suite(["one"])
        original = Path(first["run_dir"]).joinpath("results.json").read_bytes()
        second, _ = self.suite(["one"])
        self.assertNotEqual(first["run_dir"], second["run_dir"])
        self.assertEqual(original, Path(first["run_dir"]).joinpath("results.json").read_bytes())

    def test_artifact_directory_failure_is_nonzero(self):
        self.make_map()
        self.options.artifacts_dir.write_text("occupied")
        rc, render = self.main()
        self.assertNotEqual(0, rc)
        render.assert_not_called()

    def test_report_write_failure_is_nonzero(self):
        self.make_map()
        with patch.object(json, "dump", side_effect=OSError("disk full")):
            rc, _ = self.main()
        self.assertNotEqual(0, rc)

    def test_failed_atomic_update_preserves_reference(self):
        self.make_map()
        golden = self.golden / "one.png"
        before = golden.read_bytes()
        self.actual_color = (99, 88, 77)
        with patch.object(runner.os, "replace", side_effect=OSError("replace failed")):
            rc, _ = self.main(["--update"])
        self.assertNotEqual(0, rc)
        self.assertEqual(before, golden.read_bytes())
        self.assertEqual([golden], list(self.golden.iterdir()))

    def test_failed_update_save_preserves_reference(self):
        self.make_map()
        golden = self.golden / "one.png"
        before = golden.read_bytes()
        original_save = Image.Image.save
        def save(image, path, *args, **kwargs):
            if Path(path).parent == self.golden:
                Path(path).write_bytes(b"partial PNG")
                raise OSError("save failed")
            return original_save(image, path, *args, **kwargs)
        with patch.object(Image.Image, "save", save):
            rc, _ = self.main(["--update"])
        self.assertNotEqual(0, rc)
        self.assertEqual(before, golden.read_bytes())
        self.assertEqual([golden], list(self.golden.iterdir()))

    def test_explicit_update_is_distinct_from_equivalence_pass(self):
        self.make_map()
        self.actual_color = (99, 88, 77)
        self.options.update = True
        report, _ = self.suite(["one"])
        self.assertEqual("updated", report["cases"][0]["status"])
        self.assertEqual(0, report["passed"])
        self.assertEqual(1, report["updated"])
        with Image.open(self.golden / "one.png") as image:
            self.assertEqual(self.actual_color, image.getpixel((0, 0)))

    def test_ordinary_mismatch_preserves_reference(self):
        self.make_map()
        golden = self.golden / "one.png"
        before = golden.read_bytes()
        self.actual_color = (99, 88, 77)
        rc, _ = self.main()
        self.assertEqual(1, rc)
        self.assertEqual(before, golden.read_bytes())


if __name__ == "__main__":
    unittest.main()
