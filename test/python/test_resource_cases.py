"""Authored native-transport accounting; no original archive is executed here."""
import hashlib
import subprocess
from pathlib import Path
from unittest.mock import patch
from test_ds1_reference import CorpusFixture
from scripts.equivalence import resource_cases
from scripts.equivalence.ds1_probe import source_digest


class ResourceCasesTests(CorpusFixture):
    def setUp(self):
        super().setUp()
        self.profile = {"schema": "ds1edit.resource-profile/1", "id": "authored-resource-profile",
                        "resources": [self.tile_name], "listfiles": []}
        self.slot = 0
        self.payload = b"authored DT1 payload"
        self.provenance["source_digest"] = source_digest(resource_cases.SOURCE_MANIFEST)

    def process(self, args, **kwargs):
        self.assertEqual("dump", args[1]); self.assertFalse(kwargs.get("shell", False))
        (Path(kwargs["cwd"]) / "actual.bin").write_bytes(self.payload)
        return subprocess.CompletedProcess(args, self.returncode,
            f"archive diagnostics\nRESOURCE_RESULT slot={self.slot} size={len(self.payload)}\n".encode(), b"")

    def run_profile(self):
        with self.reader() as reader, patch.object(resource_cases, "probe_identity", return_value=self.provenance), patch.object(
                resource_cases.subprocess, "run", side_effect=self.process):
            return resource_cases.run_resources(self.baseline, reader, self.profile, self.root,
                                               self.probe, self.root / "resources")

    def test_exact_bytes_and_owner_match_identified_manifest(self):
        report = self.run_profile()
        self.assertEqual({"pass": 1}, report["counts"])
        self.assertTrue(report["required_ready"])
        self.assertEqual("ds1edit.case/1", report["cases"][0]["schema"])
        self.assertEqual(hashlib.sha256(self.payload).hexdigest(), report["cases"][0]["actual_sha256"])

    def test_failed_child_with_plausible_payload_is_unavailable(self):
        self.returncode = 2
        self.assertEqual({"unavailable": 1}, self.run_profile()["counts"])

    def test_wrong_payload_is_mismatch(self):
        self.payload = b"changed bytes"
        self.assertEqual({"mismatch": 1}, self.run_profile()["counts"])

    def test_wrong_archive_owner_is_mismatch(self):
        self.slot = 2
        self.assertEqual({"mismatch": 1}, self.run_profile()["counts"])

    def test_missing_declared_resource_is_accounted(self):
        self.profile["resources"].append(r"data\missing.txt")
        report = self.run_profile()
        self.assertEqual(2, report["selected"])
        self.assertEqual({"pass": 1, "unavailable": 1}, report["counts"])
        self.assertFalse(report["required_ready"])

    def test_incomplete_patch_enumeration_stays_partial(self):
        self.baseline["enumeration"].update(complete=False, limitations=["patch has no listfile"])
        self.seal()
        report = self.run_profile()
        self.assertEqual({"pass": 1}, report["counts"])
        self.assertEqual("partial", report["status"])
        self.assertFalse(report["required_ready"])

    def test_empty_profile_cannot_pass(self):
        self.profile["resources"] = []
        report = self.run_profile()
        self.assertFalse(report["required_ready"])
        self.assertEqual("unavailable", report["status"])

    def test_missing_listfile_is_explicit_unavailable_not_empty_complete(self):
        self.profile["listfiles"] = ["patch_d2.mpq"]
        report = self.run_profile()
        self.assertEqual(2, report["selected"])
        self.assertEqual({"pass": 1, "unavailable": 1}, report["counts"])
        self.assertTrue(any("listfile" in f["reason"] for c in report["cases"] for f in c["failures"]))

    def test_present_listfile_matches_bytes_and_its_specific_archive(self):
        self.profile["resources"] = []
        self.profile["listfiles"] = ["d2data.mpq"]
        self.slot = 2
        self.providers["d2data.mpq"]["(listfile)"] = self.payload = b"data\\authored.txt\r\n"
        report = self.run_profile()
        self.assertEqual({"pass": 1}, report["counts"])
        self.assertEqual("d2data.mpq", report["cases"][0]["archive"])

    def test_empty_or_malformed_listfile_never_counts_as_complete(self):
        self.profile["resources"] = []
        self.profile["listfiles"] = ["d2data.mpq"]
        for payload in (b"", b"\x00raw compressed-looking bytes"):
            with self.subTest(payload=payload):
                self.providers["d2data.mpq"]["(listfile)"] = payload
                report = self.run_profile()
                self.assertEqual({"unavailable": 1}, report["counts"])
                self.assertFalse(report["required_ready"])

    def test_probe_replacement_during_profile_blocks_qualification(self):
        process = self.process
        def replaced(*args, **kwargs):
            result = process(*args, **kwargs)
            self.probe.write_bytes(b"changed probe")
            return result
        with self.reader() as reader, patch.object(resource_cases, "probe_identity", return_value=self.provenance), patch.object(
                resource_cases.subprocess, "run", side_effect=replaced):
            report = resource_cases.run_resources(self.baseline, reader, self.profile, self.root,
                                                  self.probe, self.root / "changed")
        self.assertFalse(report["required_ready"])
        self.assertTrue(any("executable changed" in line for line in report["limitations"]))
