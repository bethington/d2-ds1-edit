"""Optional real-editor write failure; use a pinned D4 case under this tree's tmp/."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
from PIL import Image

from scripts.equivalence.ds1_probe import ROOT


@unittest.skipUnless(os.environ.get("DS1EDIT_HEADLESS_CASE_DIR") and
    os.environ.get("DS1EDIT_HEADLESS_CANDIDATE"),"native pinned render case/candidate not configured")
class HeadlessWriteTests(unittest.TestCase):
    def test_failed_png_write_returns_failure_without_a_saved_message(self):
        case=Path(os.environ["DS1EDIT_HEADLESS_CASE_DIR"]).resolve()
        self.assertTrue(case.is_relative_to((ROOT/"tmp").resolve()),"use an owned D4 scratch case")
        expected=json.loads((ROOT/"test/equivalence/profiles/visual-core.json").read_text())["cases"][1]
        self.assertEqual(expected["id"],"act1_cave")
        self.assertEqual(expected["resource"]["sha256"],hashlib.sha256((case/"input.ds1").read_bytes()).hexdigest())
        candidate=Path(os.environ["DS1EDIT_HEADLESS_CANDIDATE"]).resolve()
        artifacts=Path(tempfile.mkdtemp(prefix="write-failure-",dir=case))
        blocked=artifacts/"blocked.png"; blocked.mkdir()
        prefs=artifacts/"preferences"; prefs.mkdir()
        environment=dict(os.environ)
        environment.update({key:str(prefs) for key in ("APPDATA","LOCALAPPDATA","XDG_CONFIG_HOME")})
        command=[str(candidate),"input.ds1",str(expected["lvltype"]),str(expected["lvlprest"]),
            "--zoom=1:4","--headless",str(blocked)]
        child=subprocess.run(command,cwd=case,env=environment,shell=False,capture_output=True,timeout=120)
        (artifacts/"stdout.txt").write_bytes(child.stdout); (artifacts/"stderr.txt").write_bytes(child.stderr)
        (artifacts/"result.json").write_text(json.dumps({"command":command,"returncode":child.returncode,
            "candidate_sha256":hashlib.sha256(candidate.read_bytes()).hexdigest()},indent=2)+"\n")
        self.assertNotEqual(0,child.returncode,f"PNG write failed but process reported success; {artifacts}")
        self.assertIn(b"headless mode : could not save screenshot",child.stderr)
        self.assertNotIn(b"headless mode : saved",child.stdout)
        self.assertTrue(blocked.is_dir()); self.assertEqual([],list(blocked.iterdir()))
        # A following successful write must still reach the real renderer.
        output=artifacts/"control.png"; command[-1]=str(output)
        control=subprocess.run(command,cwd=case,env=environment,shell=False,capture_output=True,timeout=120)
        (artifacts/"control-stdout.txt").write_bytes(control.stdout)
        (artifacts/"control-stderr.txt").write_bytes(control.stderr)
        self.assertEqual(0,control.returncode)
        self.assertIn(b"headless mode : saved",control.stdout)
        with Image.open(output) as image:
            image.load(); self.assertEqual((580,500),image.size)
        self.assertEqual(expected["resource"]["sha256"],hashlib.sha256((case/"input.ds1").read_bytes()).hexdigest())
