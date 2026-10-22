"""Independent PNG/APNG pixel, order and rational timing verification."""
import copy
from pathlib import Path
import sys
import tempfile
import unittest
import struct
import zlib
from PIL import Image

ROOT=Path(__file__).resolve().parents[2]; sys.path.insert(0,str(ROOT))
from scripts.equivalence.export_cases import verify_export,run_authored


class ExportImageTests(unittest.TestCase):
    def setUp(self):
        self.temporary=tempfile.TemporaryDirectory(); self.addCleanup(self.temporary.cleanup)
        self.path=Path(self.temporary.name)/"animation.png"
        self.frames=[{"width":2,"height":1,"rgba_hex":bytes([240,3,9,255,0,0,0,0]).hex()},
                     {"width":2,"height":1,"rgba_hex":bytes([7,10,220,128,0,0,0,0]).hex()}]
        images=[Image.frombytes("RGBA",(2,1),bytes.fromhex(f["rgba_hex"])) for f in self.frames]
        images[0].save(self.path,save_all=True,append_images=images[1:],duration=[40,75],loop=0,blend=0,disposal=0)
        self.delays=[(40,1000),(75,1000)]
        # Pillow versions serialize equivalent delays differently. Make the
        # authored transport vector exact without relying on its encoder policy.
        data=bytearray(self.path.read_bytes()); position=8; frame=0
        while position<len(data):
            size,=struct.unpack_from(">I",data,position)
            if data[position+4:position+8]==b"fcTL":
                struct.pack_into(">HH",data,position+28,*self.delays[frame]); frame+=1
                struct.pack_into(">I",data,position+8+size,zlib.crc32(data[position+4:position+8+size])&0xffffffff)
            position+=12+size
        self.path.write_bytes(data)

    def test_independent_reader_checks_all_pixels_frames_and_serialized_delays(self):
        result=verify_export(self.path,self.frames,self.delays)
        self.assertEqual(2,result["frame_count"]); self.assertEqual([[40,1000],[75,1000]],result["serialized_delays"])

    def test_priority_reversal_and_dropped_alpha_fail_controls(self):
        for hex_value in ("0000ffff00000000","f00309ff000000ff"):
            expected=copy.deepcopy(self.frames); expected[0]["rgba_hex"]=hex_value
            with self.assertRaises(ValueError): verify_export(self.path,expected,self.delays)

    def test_swapped_frames_and_wrong_delay_fail_controls(self):
        with self.assertRaises(ValueError): verify_export(self.path,list(reversed(self.frames)),self.delays)
        with self.assertRaises(ValueError): verify_export(self.path,self.frames,[(41,1000),(75,1000)])

    def test_dimensions_count_and_equivalent_but_differently_serialized_delay_are_checked(self):
        expected=copy.deepcopy(self.frames); expected[0]["width"]=1
        with self.assertRaises(ValueError): verify_export(self.path,expected,self.delays)
        with self.assertRaises(ValueError): verify_export(self.path,self.frames[:1],self.delays[:1])
        with self.assertRaises(ValueError): verify_export(self.path,self.frames,[(1,25),(75,1000)])

    def test_truncation_and_crc_corruption_cannot_pass(self):
        original=self.path.read_bytes()
        for data in (original[:-12],original[:40]+bytes([original[40]^1])+original[41:]):
            self.path.write_bytes(data)
            with self.assertRaises((ValueError,OSError)): verify_export(self.path,self.frames,self.delays)

    def test_still_png_checks_pixels_without_inventing_a_frame_delay(self):
        Image.frombytes("RGBA",(2,1),bytes.fromhex(self.frames[0]["rgba_hex"])).save(self.path)
        result=verify_export(self.path,self.frames[:1],[])
        self.assertEqual([],result["serialized_delays"])
        with self.assertRaises(ValueError): verify_export(self.path,self.frames[:1],[(1,25)])

    def test_empty_expectations_cannot_pass(self):
        with self.assertRaises(ValueError): verify_export(self.path,[],[])

    def test_empty_duplicate_export_profiles_cannot_qualify(self):
        item={"name":"one.png","frames":self.frames,"delays":self.delays}
        for outputs in ([],[item,copy.deepcopy(item)]):
            with self.assertRaises(ValueError):
                run_authored({"schema":"ds1edit.export-authored/1","outputs":outputs},"missing",self.path.parent/"runs")

    def test_missing_producer_identity_accounts_for_all_outputs(self):
        from unittest.mock import patch
        profile={"schema":"ds1edit.export-authored/1","outputs":[{"name":"one.png","frames":self.frames,"delays":self.delays},
            {"name":"two.png","frames":self.frames,"delays":self.delays}]}
        with patch("scripts.equivalence.export_cases.probe_identity",side_effect=ValueError("stale source")):
            report,_=run_authored(profile,"missing",self.path.parent/"runs")
        self.assertFalse(report["authored_ready"]); self.assertEqual(2,len(report["cases"]))
        self.assertTrue(all(case["status"]=="unavailable" for case in report["cases"]))

    def test_nonzero_export_producer_cannot_pass(self):
        from unittest.mock import patch
        import subprocess
        profile={"schema":"ds1edit.export-authored/1","outputs":[{"name":"one.png","frames":self.frames,"delays":self.delays}]}
        with patch("scripts.equivalence.export_cases.probe_identity",return_value={}),patch(
            "scripts.equivalence.export_cases.subprocess.run",return_value=subprocess.CompletedProcess([],7,b"",b"write failed")):
            report,_=run_authored(profile,"missing",self.path.parent/"runs")
        self.assertFalse(report["authored_ready"]); self.assertIn("7",report["error"])


if __name__=="__main__": unittest.main()
