import copy
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch

from scripts.equivalence import adversarial as campaign
from scripts.equivalence.ds1_probe import ROOT


class AdversarialTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory(); self.addCleanup(self.temp.cleanup)
        self.root=Path(self.temp.name); self.exe=self.root/"probe with spaces"; self.exe.write_bytes(b"authored fake executable")
        self.fixture=ROOT/"test/fixtures/ds1/v18.ds1"; self.valid=self.fixture.read_bytes()
        self.profile={"schema":"ds1edit.adversarial/1","seed":113,"timeout_s":10,"max_payload":1048576,
            "case_budget":None,"fixtures":[{"id":"ds1-v18","kind":"ds1","input":"test/fixtures/ds1/v18.ds1",
            "sha256":hashlib.sha256(self.valid).hexdigest(),"expected_path":"test/fixtures/ds1/v18.json"}]}
        self.provenance={"source_digest":"a"*64,"executable_sha256":hashlib.sha256(self.exe.read_bytes()).hexdigest(),
            "platform":"authored-fake","build":{"compiler":"authored","configuration":"Release"}}

    def child(self,command,**kwargs):
        self.assertFalse(kwargs["shell"]); self.assertEqual(10,kwargs["timeout"])
        data=Path(command[2]).read_bytes()
        if data==self.valid:
            Path(command[-1]).write_bytes((ROOT/"test/fixtures/ds1/v18.json").read_bytes())
            return subprocess.CompletedProcess(command,0,b"actual valid route",b"")
        return subprocess.CompletedProcess(command,2,b"explicit rejection",b"")

    def run_campaign(self,child=None,**kwargs):
        with patch.object(campaign,"identity",return_value=self.provenance),patch.object(
                campaign.subprocess,"run",side_effect=child or self.child):
            return campaign.run_adversarial(self.profile,{"ds1":self.exe},self.root/"runs",**kwargs)

    def test_generator_is_deterministic_distinct_bounded_and_has_tail_controls(self):
        for kind in ("ds1","dt1","dcc","dc6","cof","animdata"):
            with self.subTest(kind=kind):
                values=list(campaign.mutations(kind,self.valid,113))
                self.assertEqual(values,list(campaign.mutations(kind,self.valid,113)))
                self.assertTrue(values)
                self.assertEqual(len(values),len({hashlib.sha256(data).digest() for _,data in values}))
                self.assertTrue(all(len(data)<=1048576 for _,data in values))
                for count in (1,2,3): self.assertIn(self.valid[:-count],[data for _,data in values])
                self.assertTrue(any(name.startswith("word@") for name,_ in values))

    def test_payload_and_kind_limits_are_rejected(self):
        with self.assertRaises(ValueError): list(campaign.mutations("unknown",self.valid,113))
        with self.assertRaises(ValueError): list(campaign.mutations("dc6",bytes(1048577),113))

    def test_real_probe_success_control_and_explicit_rejections_are_accounted(self):
        cases=self.run_campaign()
        self.assertTrue(all(case["status"]=="pass" for case in cases))
        self.assertEqual("control",cases[0]["mutation"])
        self.assertEqual(len(cases),len({case["input_sha256"] for case in cases}))
        self.assertTrue(all(Path(case["artifacts"]["directory"],"input.bin").is_file() for case in cases))

    def test_wrong_control_output_cannot_pass(self):
        def child(command,**kwargs):
            Path(command[-1]).write_text('{}')
            return subprocess.CompletedProcess(command,0,b"claimed",b"")
        self.profile["case_budget"]=1
        self.assertEqual("mismatch",self.run_campaign(child)[0]["status"])

    def test_crash_and_sanitizer_diagnostic_cannot_be_valid_rejections(self):
        self.profile["case_budget"]=1
        for code,stderr in ((-11,b"segfault"),(3221225477,b"access violation"),(2,b"ERROR: AddressSanitizer: overflow")):
            with self.subTest(code=code,stderr=stderr):
                result=self.run_campaign(lambda command,**_:subprocess.CompletedProcess(command,code,b"",stderr))
                self.assertEqual("mismatch",result[0]["status"])

    def test_timeout_keeps_reproduction_input_and_partial_diagnostics(self):
        self.profile["case_budget"]=1
        def timeout(command,**kwargs): raise subprocess.TimeoutExpired(command,10,output=b"partial",stderr=b"detail")
        case=self.run_campaign(timeout)[0]
        self.assertEqual("mismatch",case["status"])
        path=Path(case["artifacts"]["directory"])
        self.assertEqual(self.valid,(path/"input.bin").read_bytes())
        self.assertEqual(b"partial",(path/"stdout.txt").read_bytes())
        self.assertTrue((path/"reproduce.json").is_file())

    def test_budget_and_missing_probe_keep_every_selected_case_visible(self):
        self.profile["case_budget"]=2
        cases=self.run_campaign(); self.assertGreater(len(cases),2)
        self.assertTrue(all(case["status"]=="not_run" for case in cases[2:]))
        result=campaign.run_adversarial(self.profile,{},self.root/"missing")
        self.assertEqual(len(cases),len(result)); self.assertTrue(all(case["status"]=="unavailable" for case in result))

    def test_source_identity_change_invalidates_observations(self):
        self.profile["case_budget"]=1
        changed={**self.provenance,"source_digest":"b"*64}
        with patch.object(campaign,"identity",side_effect=[self.provenance,changed]),patch.object(
                campaign.subprocess,"run",side_effect=self.child):
            cases=campaign.run_adversarial(self.profile,{"ds1":self.exe},self.root/"runs")
        self.assertTrue(all(case["status"]=="unavailable" for case in cases))

    def test_wrong_fixture_hash_and_duplicate_ids_fail_before_execution(self):
        original=copy.deepcopy(self.profile)
        self.profile["fixtures"][0]["sha256"]="f"*64
        with self.assertRaises(ValueError): self.run_campaign()
        self.profile=original; self.profile["fixtures"]*=2
        with self.assertRaises(ValueError): self.run_campaign()

    def test_driver_dependency_change_invalidates_every_selected_case(self):
        self.profile["case_budget"]=1
        with patch.object(campaign,"driver_digest",side_effect=["a"*64,"b"*64],create=True):
            cases=self.run_campaign()
        self.assertTrue(all(case["status"]=="unavailable" for case in cases))

    def test_checked_in_authored_profile_and_cof_are_reproducible(self):
        from test.fixtures.make_adversarial_profile import cof_fixture,profile
        self.assertEqual(cof_fixture(),(ROOT/"test/equivalence/fixtures/cof-adversarial.bin").read_bytes())
        self.assertEqual(profile(),json.loads((ROOT/"test/equivalence/profiles/adversarial-core.json").read_text()))
