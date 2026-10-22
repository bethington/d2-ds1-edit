"""Decoder observation transport must reject missing, stale and malformed data."""
from pathlib import Path
import copy
import json
import sys
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT))
from scripts.equivalence.decoder_cases import read_frames, compare_frames, run_case, run_authored


class DecoderCasesTests(unittest.TestCase):
    def setUp(self):
        self.temporary=tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.folder=Path(self.temporary.name)
        self.document={"schema":"ds1edit.index-frames/1","kind":"dcc","rows":"top-down",
            "transparency":"index-0","origin_space":"source frame coordinates","frames":[{
            "width":2,"height":2,"stride":2,"origin_x":-2,"origin_y":-1,
            "frame":0,"direction":0,"source_flags":0,"pixels_len":4,
            "pixels":"frame.indices","write_mask":"frame.mask"}]}
        (self.folder/"frame.indices").write_bytes(bytes([11,0,22,33]))
        (self.folder/"frame.mask").write_bytes(bytes([1,1,1,1]))
        self.write()

    def write(self):
        (self.folder/"frames.json").write_text(json.dumps(self.document))

    def test_raw_pixels_and_mask_are_compared_without_rgb_conversion(self):
        reference=read_frames(self.folder,"dcc",0)
        self.assertEqual("0b001621",reference["frames"][0]["pixels_hex"])
        self.assertEqual([],compare_frames(reference,copy.deepcopy(reference)))
        mutant=copy.deepcopy(reference); mutant["frames"][0]["pixels_hex"]="0b000b21"
        self.assertTrue(compare_frames(reference,mutant))

    def test_wrong_origin_row_direction_delta_and_transparent_skip_each_fail(self):
        reference=read_frames(self.folder,"dcc",0)
        for field,value in [("origin_x",-1),("pixels_hex","16210b00"),
                            ("pixels_hex","00000000"),("write_mask_hex","01000101")]:
            with self.subTest(field=field,value=value):
                mutant=copy.deepcopy(reference); mutant["frames"][0][field]=value
                self.assertTrue(compare_frames(reference,mutant))

    def test_truncated_missing_and_nonbinary_mask_are_rejected(self):
        for value in [b"\x01",bytes([1,1,2,1])]:
            (self.folder/"frame.mask").write_bytes(value)
            with self.assertRaises(ValueError): read_frames(self.folder,"dcc",0)
        (self.folder/"frame.mask").unlink()
        with self.assertRaises((ValueError,OSError)): read_frames(self.folder,"dcc",0)

    def test_bad_geometry_direction_frame_order_and_missing_fields_are_rejected(self):
        original=copy.deepcopy(self.document)
        for field,value in [("width",-1),("stride",3),("pixels_len",5),("direction",1),
                            ("frame",1),("origin_x",2**31),("width",True)]:
            with self.subTest(field=field):
                self.document=copy.deepcopy(original); self.document["frames"][0][field]=value; self.write()
                with self.assertRaises(ValueError): read_frames(self.folder,"dcc",0)
        self.document=copy.deepcopy(original); del self.document["frames"][0]["source_flags"]; self.write()
        with self.assertRaises(ValueError): read_frames(self.folder,"dcc",0)

    def test_empty_manifest_and_payload_escape_are_rejected(self):
        original=copy.deepcopy(self.document)
        self.document["frames"]=[]; self.write()
        with self.assertRaises(ValueError): read_frames(self.folder,"dcc",0)
        self.document=original; self.document["frames"][0]["pixels"]="../frame.indices"; self.write()
        with self.assertRaises(ValueError): read_frames(self.folder,"dcc",0)

    def test_nonzero_child_cannot_pass_with_valid_output(self):
        import subprocess
        from unittest.mock import patch
        case={"id":"authored","kind":"dcc","direction":0,"input":"unused.dcc",
              "expected":read_frames(self.folder,"dcc",0)}
        with patch("scripts.equivalence.decoder_cases.subprocess.run",
                   return_value=subprocess.CompletedProcess([],7,b"",b"decoder failure")):
            result=run_case(case,ROOT/"missing-probe",self.folder/"case")
        self.assertNotEqual("pass",result["status"])
        self.assertIn("7",str(result["failures"]))

    def test_successful_child_without_fresh_output_cannot_pass(self):
        import subprocess
        from unittest.mock import patch
        case={"id":"authored","kind":"dcc","direction":0,"input":"unused.dcc",
              "expected":read_frames(self.folder,"dcc",0)}
        with patch("scripts.equivalence.decoder_cases.subprocess.run",
                   return_value=subprocess.CompletedProcess([],0,b"",b"")):
            result=run_case(case,ROOT/"missing-probe",self.folder/"case")
        self.assertNotEqual("pass",result["status"])

    def test_empty_and_duplicate_profiles_cannot_qualify(self):
        case={"id":"one","kind":"dcc","direction":0,"input":"a.dcc","expected":{}}
        for cases in ([],[case,copy.deepcopy(case)]):
            with self.assertRaises(ValueError):
                run_authored({"schema":"ds1edit.decoder-authored/1","cases":cases},"missing",self.folder/"runs")

    def test_unavailable_probe_accounts_for_every_selected_case(self):
        from unittest.mock import patch
        cases=[{"id":str(index),"kind":"dcc","direction":0,"input":"a.dcc","expected":{}} for index in (1,2)]
        with patch("scripts.equivalence.decoder_cases.probe_identity",side_effect=ValueError("stale source")):
            report,_=run_authored({"schema":"ds1edit.decoder-authored/1","cases":cases},"missing",self.folder/"runs")
        self.assertFalse(report["authored_ready"])
        self.assertFalse(report["original_game_qualified"])
        self.assertEqual({"unavailable":2},report["counts"])
        self.assertEqual(["1","2"],[case["id"] for case in report["cases"]])


if __name__=="__main__": unittest.main()
