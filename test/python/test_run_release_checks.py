"""Tests for scripts/run_release_checks.py: the parts that need no game or network.

    python -m unittest -v test.python.test_run_release_checks
"""

import json
import re
import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

REPO_ROOT = Path(__file__).resolve().parents[2]
if str(REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(REPO_ROOT))

from scripts import run_release_checks as K  # noqa: E402
from scripts.equivalence import original_cases as O  # noqa: E402


class Runner:
    """Records the commands; writes a result with *digest* for baseline."""

    def __init__(self, digest=None):
        self.digest, self.calls = digest, []

    def __call__(self, title, cmd, **kw):
        cmd = [str(c) for c in cmd]
        self.calls.append(cmd)
        if self.digest and "scripts.equivalence.baseline" in cmd:
            Path(cmd[cmd.index("--out") + 1]).write_text(json.dumps({"digest": self.digest}))
        return 0, ""


class Steps(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory(prefix="ds1edit rrc ")
        self.addCleanup(tmp.cleanup)
        self.out, self.notes = Path(tmp.name), []
        self.args = SimpleNamespace(baseline=None, extra_names=None, fleet_root=None,
                                    host=None, port=None)

    def baseline(self, digest):
        run = Runner(digest)
        return K.corpus_baseline(self.args, run, "py", REPO_ROOT, "game", self.out,
                                 self.notes), run

    def test_only_the_reviewed_game_files_are_used(self):
        want = json.loads((REPO_ROOT / "test/equivalence/profiles/visual-core.json")
                          .read_text("utf-8"))["baseline"]["digest"]
        got, run = self.baseline(want)
        self.assertEqual(self.out / "baseline.json", got)
        self.assertIn("--sibling-names", run.calls[0])
        got, _ = self.baseline("0" * 64)
        self.assertIsNone(got)
        self.assertIn("not the reviewed one", self.notes[0])

    def test_live_without_a_member_runs_nothing_and_says_why(self):
        run = Runner()
        K.live(self.args, run, "py", REPO_ROOT, self.out, "m", self.out, self.out, self.notes)
        self.assertEqual([], run.calls)
        self.assertIn("D2FLEET_TOKEN", self.notes[0])

    def test_live_asks_the_game_for_everything_that_has_a_recording(self):
        self.args.fleet_root, self.args.host, self.args.port = str(self.out), "h", 1
        fixtures = self.out / "src/test/equivalence/fixtures"
        fixtures.mkdir(parents=True)
        (fixtures / "decoders-capture.json").write_text("{}")
        run = Runner()
        with mock.patch.dict(K.os.environ, {"D2FLEET_TOKEN": "secret"}):
            K.live(self.args, run, "py", self.out / "src", self.out, "m", self.out, self.out,
                   self.notes)
        ids = [c[c.index("--id") + 1] for c in run.calls if "--id" in c]
        self.assertEqual(["palette-nearest-113c", "decoders-113c", "decoders-113c"], ids)
        self.assertIn("visual-values-113c has no recording", self.notes[0])
        self.assertNotIn("secret", json.dumps(run.calls))

    def test_the_recorded_comparisons_are_the_tools_own(self):
        self.assertEqual({(s.id, s.probe, s.capture_path.name) for s in O.SPECS.values()},
                         {(cid, probe, slug + "-capture.json")
                          for cid, slug, _, probe in K.RECORDED})

    def test_every_flag_it_passes_exists(self):
        text = Path(K.__file__).read_text("utf-8")
        tools = set(re.findall(r"scripts\.equivalence\.(\w+)\"", text))
        self.assertTrue({"baseline", "ds1_sweep", "ds1_reference", "capture_palette",
                         "render_cases", "native_smoke", "local_cases", "original_capture"} <= tools)
        sources = "".join((REPO_ROOT / "scripts/equivalence" / (t + ".py")).read_text("utf-8")
                          for t in tools)
        for flag in ("--sibling-names", "--manifest", "--probe", "--ci-evidence", "--sweep",
                     "--loader", "--capture", "--build-matrix", "--game-install", "--candidate"):
            self.assertIn('"%s"' % flag, text)
            self.assertIn(flag, sources)


if __name__ == "__main__":
    unittest.main()
