"""The two workflows stay parseable and keep the release gate wired together.

These are structural checks of .github/workflows/{build,release}.yml: the
steps that make evidence exist (build.yml) and consume it (release.yml) must
call the tools with flags those tools accept, name the artifacts the helper
downloads, and put the Waived checks into the draft release notes.
"""

from __future__ import annotations

import re
import shlex
import sys
import unittest
from pathlib import Path

import yaml

REPO = Path(__file__).resolve().parents[2]
if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))

from scripts.equivalence import ci_evidence as CI  # noqa: E402
from scripts.equivalence import release_record as RR  # noqa: E402

WORKFLOWS = REPO / ".github" / "workflows"


def load(name):
    return yaml.safe_load((WORKFLOWS / name).read_text(encoding="utf-8"))


def steps(job):
    return job["steps"]


def step(job, name_part):
    """The first step whose name starts with (or, failing that, contains) *name_part*."""
    for s in job["steps"]:
        if str(s.get("name", "")).lower().startswith(name_part.lower()):
            return s
    for s in job["steps"]:
        if name_part.lower() in str(s.get("name", "")).lower():
            return s
    raise KeyError(name_part)


def commands(run: str) -> list:
    """Shell commands of a run block, continuation lines joined."""
    text = re.sub(r"\\\r?\n\s*", " ", run)
    return [l.strip() for l in text.splitlines() if l.strip() and not l.strip().startswith("#")]


def ci_evidence_calls(run: str) -> list:
    out = []
    for cmd in commands(run):
        if "scripts.equivalence.ci_evidence" in cmd:
            out.append(shlex.split(cmd.split("||")[0]))
    return out


def accepted_flags(sub: str) -> set:
    parser = CI.build_parser()
    action = next(a for a in parser._actions if a.dest == "cmd")
    return {o for a in action.choices[sub]._actions for o in a.option_strings}


class Parse(unittest.TestCase):
    def test_both_workflows_parse(self):
        for name in ("build.yml", "release.yml"):
            wf = load(name)
            self.assertIsInstance(wf, dict, name)
            self.assertTrue(wf.get("jobs"), name)
            self.assertTrue(wf.get("on") or wf.get(True), name)


class Attributes(unittest.TestCase):
    """.gitattributes must never convert a file whose committed bytes are CRLF."""

    def test_no_crlf_blob_is_marked_text_eol_lf(self):
        import shutil
        import subprocess
        if not shutil.which("git") or not (REPO / ".git").exists():
            self.skipTest("not a git checkout")
        out = subprocess.run(["git", "-C", str(REPO), "ls-files", "--eol"],
                             capture_output=True, text=True, check=True).stdout
        bad = []
        for line in out.splitlines():
            meta, _, path = line.partition("\t")
            index, _, attr = meta.split()[0], meta.split()[1], meta.split(None, 2)[2]
            if index in ("i/crlf", "i/mixed") and "eol=lf" in attr:
                bad.append(path)
        self.assertEqual(bad, [], "a fresh clone would show these as modified")

    def test_preserved_archives_are_never_converted(self):
        text = (REPO / ".gitattributes").read_text(encoding="utf-8")
        self.assertIn("docs/preservation/** -text", text)
        self.assertLess(text.index("*.c "), text.index("docs/preservation/** -text"))


class Build(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.wf = load("build.yml")
        cls.jobs = cls.wf["jobs"]

    PLATFORM_JOBS = {"windows": "windows-x86", "linux": "linux-x86_64",
                     "macos": "macos-arm64"}

    def test_each_platform_job_writes_junit_and_emits_evidence_into_the_candidate(self):
        for job_name, platform in self.PLATFORM_JOBS.items():
            with self.subTest(job=job_name):
                job = self.jobs[job_name]
                names = [s.get("name", "") for s in steps(job)]
                test = step(job, "Test")
                self.assertIn("--output-junit", test["run"])
                self.assertIn("ctest-junit.xml", test["run"])
                emit = step(job, "Emit CI evidence")
                calls = ci_evidence_calls(emit["run"])
                self.assertEqual(len(calls), 1)
                call = calls[0]
                self.assertEqual(call[call.index("--platform") + 1], platform)
                self.assertEqual(call[call.index("--out") + 1],
                                 "candidate/evidence/ci-%s.json" % platform)
                self.assertEqual(call[call.index("--manifest") + 1],
                                 "candidate/candidate-%s.json" % platform)
                self.assertEqual(call[call.index("--source-identity") + 1],
                                 "source-identity.json")
                # order: test -> assemble candidate (writes the manifest) -> evidence
                # -> upload
                i_test = names.index(test["name"])
                i_asm = names.index("Assemble the candidate artifact")
                i_emit = names.index("Emit CI evidence")
                self.assertLess(i_test, i_asm)
                self.assertLess(i_asm, i_emit)
                upload = steps(job)[-1]
                self.assertEqual(upload["with"]["name"], "candidate-%s" % platform)
                self.assertEqual(upload["with"]["path"], "candidate/*")
                self.assertGreater(len(steps(job)) - 1, i_emit)   # upload comes after

    def test_each_platform_job_smoke_tests_its_package_into_the_candidate(self):
        for job_name, platform in self.PLATFORM_JOBS.items():
            with self.subTest(job=job_name):
                job = self.jobs[job_name]
                names = [s.get("name", "") for s in steps(job)]
                run = step(job, "Smoke-test the packaged editor")["run"]
                call = next(c.split() for c in commands(run)
                            if "scripts.equivalence.native_smoke" in c)
                self.assertIn("--ci", call)
                self.assertEqual(call[call.index("--platform") + 1], platform)
                self.assertEqual(call[call.index("--extracted-root") + 1],
                                 "tmp/package-check/extracted")
                self.assertIn("cp tmp/native-smoke/results/*.json candidate/evidence/", run)
                self.assertLess(names.index("Emit CI evidence"),
                                names.index("Smoke-test the packaged editor"))

    def test_the_probes_of_the_local_lanes_are_uploaded_apart_from_the_candidate(self):
        job = self.jobs["windows"] if "windows" in self.jobs else self.jobs[next(
            j for j, p in self.PLATFORM_JOBS.items() if p == "windows-x86")]
        run = step(job, "Collect the probes")["run"]
        for name in ("test_ds1_reference_probe", "test_palette_reference_probe",
                     "test_visual_reference_probe", "test_lookup_reference_probe"):
            self.assertIn(name, run)
        self.assertNotIn("candidate/evidence", run)
        up = [s["with"] for s in steps(job) if "upload-artifact" in str(s.get("uses"))]
        self.assertIn({"name": "probes-windows-x86", "path": "probes/*",
                       "if-no-files-found": "error"}, up)

    def test_ci_evidence_flags_are_ones_the_tool_accepts(self):
        for job_name in list(self.PLATFORM_JOBS) + ["sanitizers", "coverage"]:
            for s in steps(self.jobs[job_name]):
                for call in ci_evidence_calls(s.get("run", "")):
                    sub = call[call.index("scripts.equivalence.ci_evidence") + 1]
                    flags = {t for t in call if t.startswith("--")}
                    self.assertTrue(flags <= accepted_flags(sub),
                                    (job_name, sub, flags - accepted_flags(sub)))
                    plat = call[call.index("--platform") + 1]
                    self.assertIn(plat, CI.ALL)

    def test_replay_case_paths_are_where_the_replays_write_them(self):
        cmake = (REPO / "test" / "cmake" / "equivalence.cmake").read_text(encoding="utf-8")
        self.assertIn('"${CMAKE_CURRENT_BINARY_DIR}/equivalence/palette-nearest-113c"', cmake)
        for job_name in self.PLATFORM_JOBS:
            call = ci_evidence_calls(step(self.jobs[job_name], "Emit CI evidence")["run"])[0]
            given = [call[i + 1] for i, t in enumerate(call) if t == "--replay-case"]
            self.assertEqual(given, ["build/test/equivalence/%s/case.json" % i for i in (
                "palette-nearest-113c", "decoders-113c", "visual-values-113c")])
        self.assertIn('"${CMAKE_CURRENT_BINARY_DIR}/equivalence/${id}"', cmake)

    def test_sanitizer_job_records_identity_and_uploads_its_evidence(self):
        job = self.jobs["sanitizers"]
        names = [s.get("name", "") for s in steps(job)]
        self.assertLess(names.index("Record source identity"),
                        names.index("Configure (Clang, Debug, ASan + UBSan)"))
        test = step(job, "Test")
        self.assertIn("--output-junit", test["run"])
        self.assertIn("-L portable", test["run"])
        self.assertEqual(test["id"], "test")
        emit = step(job, "Emit sanitizer evidence")
        self.assertIn("always()", emit["if"])
        call = ci_evidence_calls(emit["run"])[0]
        self.assertEqual(call[call.index("scripts.equivalence.ci_evidence") + 1], "sanitizer")
        up = steps(job)[-1]
        self.assertEqual(up["with"]["name"], "evidence-linux-sanitizers")
        self.assertEqual(up["with"]["path"], "evidence-out/*.json")
        self.assertEqual(call[call.index("--out") + 1], "evidence-out/ci-sanitizers.json")

    def test_coverage_job_emits_coverage_production_evidence(self):
        job = self.jobs["coverage"]
        names = [s.get("name", "") for s in steps(job)]
        self.assertLess(names.index("Record source identity"),
                        names.index("Configure (GCC, Debug, coverage)"))
        emit = step(job, "Emit coverage evidence")
        self.assertIn("||", emit["run"])          # unavailable evidence must not fail the job
        call = ci_evidence_calls(emit["run"])[0]
        self.assertEqual(call[call.index("--coverage") + 1], "coverage/coverage.json")
        self.assertEqual(call[call.index("--out") + 1], "evidence-out/ci-coverage.json")
        ups = [s for s in steps(job) if s.get("uses", "").startswith("actions/upload-artifact")]
        self.assertIn("evidence-linux-coverage", [u["with"]["name"] for u in ups])

    def test_evidence_artifact_names_are_the_ones_release_record_downloads(self):
        found = set()
        for job in self.jobs.values():
            for s in steps(job):
                n = (s.get("with") or {}).get("name", "")
                if n.startswith("evidence-"):
                    found.add(n)
        self.assertEqual(found, set(RR.EVIDENCE_ARTIFACTS))
        cands = {(s.get("with") or {}).get("name") for job in self.jobs.values()
                 for s in steps(job) if (s.get("with") or {}).get("name", "").startswith(
                     "candidate-")}
        self.assertEqual(cands, {"candidate-%s" % p for p in RR.PLATFORMS})

    def test_platform_jobs_keep_scratch_files_out_of_git_status_before_the_identity(self):
        # the palette replay records `git status`; CI's own scratch files must not
        # make it "dirty" (the evidence step refuses a dirty replay)
        for job_name in self.PLATFORM_JOBS:
            job = self.jobs[job_name]
            names = [s.get("name", "") for s in steps(job)]
            keep = step(job, "Keep CI scratch files out of git status")
            self.assertIn(".git/info/exclude", keep["run"])
            for f in ("source-identity.json", "ctest-junit.xml", "ctest-list.txt"):
                self.assertIn(f, keep["run"])
            self.assertLess(names.index(keep["name"]), names.index("Record source identity"))

    def test_coverage_evidence_step_only_tolerates_exit_one(self):
        run = step(self.jobs["coverage"], "Emit coverage evidence")["run"]
        self.assertIn('-eq 1', run)
        self.assertIn('exit "$rc"', run)
        self.assertNotIn("|| echo", run)

    def test_embedded_python_snippets_compile(self):
        for key in ("SOURCE_PY", "CANDIDATE_PY", "VERSION_PY"):
            compile(self.wf["env"][key], key, "exec")

    def test_candidate_executables_include_every_test_executable(self):
        self.assertIn('rglob("test_*")', self.wf["env"]["CANDIDATE_PY"])

    def test_ctest_output_is_not_truncated(self):
        # junit output feeds the Unity/unittest line parsing; CTest cuts passed
        # test output at 1 KiB unless told otherwise.
        cmake = (REPO / "test" / "CMakeLists.txt").read_text(encoding="utf-8")
        self.assertIn("CTEST_CUSTOM_MAXIMUM_PASSED_TEST_OUTPUT_SIZE", cmake)
        self.assertIn("CTestCustom.cmake", cmake)


class Release(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.wf = load("release.yml")
        cls.verify = cls.wf["jobs"]["verify"]
        cls.publish = cls.wf["jobs"]["publish"]

    def test_platforms_match_the_helper(self):
        self.assertEqual(self.wf["env"]["PLATFORMS"].split(), list(RR.PLATFORMS))

    def test_verification_is_the_shared_helper_not_inline_logic(self):
        runs = "\n".join(s.get("run", "") for s in steps(self.verify))
        for sub in ("find-record", "check-run", "verify-release"):
            self.assertIn("scripts.equivalence.release_record %s" % sub, runs)
        self.assertNotIn("verify_release_record", runs)

    def test_helper_flags_are_ones_the_helper_accepts(self):
        for s in steps(self.verify):
            for cmd in commands(s.get("run", "")):
                m = re.search(r"release_record (find-record|check-run|verify-release)\b(.*)",
                              cmd)
                if not m:
                    continue
                flags = set(re.findall(r"(--[a-z-]+)", m.group(2)))
                parser = RR._sub_parser(m.group(1))
                known = {o for a in parser._actions for o in a.option_strings}
                self.assertTrue(flags <= known, (m.group(1), flags - known))

    def test_notes_with_waived_checks_reach_the_draft_release(self):
        v = step(self.verify, "Verify identities")
        self.assertIn("--notes-out", v["run"])
        notes_path = re.search(r"--notes-out\s+(\S+)", v["run"]).group(1).strip('"')
        up = [s for s in steps(self.verify) if (s.get("with") or {}).get("name") ==
              "release-notes"]
        self.assertEqual(len(up), 1)
        self.assertEqual(up[0]["with"]["path"], notes_path)
        dl = [s for s in steps(self.publish) if (s.get("with") or {}).get("name") ==
              "release-notes"]
        self.assertEqual(len(dl), 1)
        pub = [s for s in steps(self.publish)
               if str(s.get("uses", "")).startswith("softprops/action-gh-release")][0]
        self.assertEqual(pub["with"]["body_path"],
                         "%s/%s" % (dl[0]["with"]["path"], Path(notes_path).name))
        self.assertTrue(pub["with"]["draft"])
        self.assertFalse(pub["with"]["generate_release_notes"])
        self.assertEqual(pub["with"]["files"], "dist/*")       # notes are not an asset

    def test_contents_write_is_scoped_to_the_publish_job(self):
        self.assertEqual(self.wf["permissions"]["contents"], "read")
        self.assertEqual(self.publish["permissions"]["contents"], "write")
        self.assertNotIn("permissions", self.verify)

    def test_the_instrumented_jobs_evidence_is_downloaded_and_verified(self):
        runs = "\n".join(s.get("run", "") for s in steps(self.verify))
        for n in RR.EVIDENCE_ARTIFACTS:
            self.assertIn(n, runs)
        v = step(self.verify, "Verify identities")
        self.assertIn("--evidence-dir evidence", v["run"])

    def test_candidate_artifacts_are_downloaded_without_rebuilding(self):
        runs = "\n".join(s.get("run", "") for s in steps(self.verify))
        self.assertIn('gh run download "$RUN_ID"', runs)
        self.assertNotIn("cmake --build", runs)

    def test_allowed_artifact_contents_are_enforced_by_the_helper(self):
        # evidence/ is allowed in the candidate artifact; the helper checks it
        text = (REPO / "scripts" / "equivalence" / "release_record.py").read_text(
            encoding="utf-8")
        self.assertIn('"evidence"}', text)
        self.assertIn("is not part of the reviewed record", text)


if __name__ == "__main__":
    unittest.main()
