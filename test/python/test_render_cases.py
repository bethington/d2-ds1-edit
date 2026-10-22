"""Authored render transport: pin inputs/state and retain unavailable evidence."""
import copy
import hashlib
import json
import io
import os
from pathlib import Path
import struct
from unittest.mock import patch
from PIL import Image
from test_ds1_reference import CorpusFixture
from scripts.equivalence import render_cases as render
from scripts.equivalence.baseline import ARCHIVES,_ds1_metadata
from scripts.equivalence.contracts import canonical_digest
from scripts.equivalence.ds1_probe import source_digest
from scripts import run_golden_tests as golden


class RenderCasesTests(CorpusFixture):
    def setUp(self):
        super().setUp()
        def file(name,data):
            path=self.root/name; path.parent.mkdir(parents=True,exist_ok=True); path.write_bytes(data)
            return {"path":name,"sha256":hashlib.sha256(data).hexdigest()}
        self.profile={"schema":"ds1edit.visual-profile/1","id":"authored-transport",
            "configuration":{"overlays":False,"preferences":False,"gamma":1.2,"zoom":"1:4",
                "frame":0,"seed":20020101,"palette":"act-specific PL2 with declared gamma",
                "phase":"after-load-before-first-tick","prng":"host CRT"},
            "template":file("Ds1edit.ini.sample",b"mod_dir =\ngamma_correction = 1.2\n"),
            "runtime_assets":[file("assets/editor/obj.txt",b"authored object table"),
                file("assets/editor/ds1edit.dt1",b"authored editor tile")],
            "required_features":[*render.REQUIRED_FEATURES],"portable":[],"cases":[]}
        for kind,path,features,ids in render.PORTABLE_DEFINITIONS:
            data=(render.ROOT/path).read_bytes()
            self.profile["portable"].append({**file(path,data),"kind":kind,"features":list(features),"case_ids":list(ids)})
        for name,act in render.CORE_ACTS.items():
            data=bytearray(self.fixture["data"]); struct.pack_into("<i",data,12,act-1); data=bytes(data)
            virtual=rf"data\global\tiles\{name}.ds1"; palette=rf"data\global\palette\act{act}\pal.pl2"
            for key,payload in ((virtual,data),(palette,bytes(1024))):
                self.providers[ARCHIVES[0]][key]=payload
                self.baseline["assets"][key]={"archive":ARCHIVES[0],"size":len(payload),"sha256":hashlib.sha256(payload).hexdigest()}
            image=self.root/f"test/golden/{name}.png"; image.parent.mkdir(parents=True,exist_ok=True)
            Image.new("RGB",(2,2),(20,16,4)).save(image)
            self.profile["cases"].append({"id":name,"act":act,"lvltype":1,"lvlprest":1,
                "resource":{"path":virtual,"sha256":hashlib.sha256(data).hexdigest()},
                "palette":{"path":palette,"sha256":hashlib.sha256(bytes(1024)).hexdigest()},
                "features":[f"act{act}"],"reference":{"path":f"test/golden/{name}.png",
                    "sha256":hashlib.sha256(image.read_bytes()).hexdigest(),"input_binding":None}})
        self.baseline["render"]=copy.deepcopy(self.profile["configuration"]); self.seal()
        self.profile["baseline_digest"]=self.baseline["digest"]
        self.provenance["source_digest"]=source_digest(render.SOURCE_MANIFEST)
        self.provenance["build"]["recipe_digest"]="b"*64
        self.calls=0

    def child(self,exe,cwd,ids,map_path,output,**kwargs):
        self.calls+=1; cwd=Path(cwd)
        self.assertEqual("input.ds1",map_path); self.assertEqual("1:4",golden.GOLDEN_ZOOM)
        for key in ("APPDATA","LOCALAPPDATA","XDG_CONFIG_HOME"):
            self.assertTrue(Path(kwargs["env"][key]).resolve().is_relative_to(cwd.resolve()))
        self.assertNotIn("parent-prefs",kwargs["env"]["APPDATA"])
        config=(cwd/"Ds1edit.ini").read_text()
        self.assertRegex(config,r"(?m)^mod_dir[ \t]*=[ \t]*$")
        self.assertRegex(config,r"(?m)^gamma_correction = 1\.20$")
        self.assertEqual(18,struct.unpack_from("<i",(cwd/map_path).read_bytes())[0])
        Image.new("RGB",(2,2),(20,16,4)).save(output)
        return golden.RenderResult(True,"rendered",0,"gamma_correction        = 1.20\n","stderr")

    def run_profile(self,**kwargs):
        with self.reader() as reader,patch.object(render,"candidate_identity",return_value=self.provenance),patch.object(
                golden,"render_case",side_effect=self.child):
            return render.render_cases(self.profile,self.baseline,self.probe,self.root/"runs",reader=reader,
                runtime_root=self.root,**kwargs)

    def test_verified_inputs_and_child_preferences_are_pinned_but_old_references_stay_partial(self):
        with patch.dict(os.environ,{"APPDATA":"parent-prefs"}): result=self.run_profile()
        self.assertEqual(6,len(result)); self.assertEqual(12,self.calls)
        self.assertTrue(all(case["comparison_status"]=="pass" for case in result))
        self.assertTrue(all(case["status"]=="partial" for case in result))
        self.assertTrue(all(case["determinism_status"]=="pass" for case in result))

    def test_wrong_map_hash_is_rejected_before_any_renderer_runs(self):
        self.profile["cases"][0]["resource"]["sha256"]="f"*64
        with self.assertRaises(ValueError): self.run_profile()
        self.assertEqual(0,self.calls)

    def test_overlays_preferences_seed_or_unpinned_phase_cannot_be_blessed(self):
        original=copy.deepcopy(self.profile)
        for key,value in (("overlays",True),("preferences",True),("seed",0),("phase","wall-clock")):
            self.profile=copy.deepcopy(original); self.profile["configuration"][key]=value
            with self.subTest(key=key),self.assertRaises(ValueError): self.run_profile()

    def test_missing_core_case_or_feature_coverage_is_rejected(self):
        original=copy.deepcopy(self.profile)
        self.profile["cases"].pop()
        with self.assertRaises(ValueError): self.run_profile()
        self.profile=original; self.profile["portable"][0]["features"].remove("dcc")
        with self.assertRaises(ValueError): self.run_profile()

    def test_unavailable_identity_accounts_for_all_selected_unexecuted_maps(self):
        with self.reader() as reader,patch.object(render,"candidate_identity",side_effect=ValueError("stale binary")):
            result=render.render_cases(self.profile,self.baseline,self.probe,self.root/"runs",reader=reader,runtime_root=self.root)
        self.assertEqual(6,len(result)); self.assertTrue(all(case["status"]=="unavailable" for case in result))
        self.assertEqual(0,self.calls)

    def test_reference_identity_change_cannot_pass(self):
        (self.root/self.profile["cases"][0]["reference"]["path"]).write_bytes(b"changed reference")
        with self.assertRaises(ValueError): self.run_profile()

    def test_success_without_fresh_output_is_unavailable(self):
        with self.reader() as reader,patch.object(render,"candidate_identity",return_value=self.provenance),patch.object(
                golden,"render_case",return_value=golden.RenderResult(True,"claimed",0)):
            result=render.render_cases(self.profile,self.baseline,self.probe,self.root/"runs",reader=reader,runtime_root=self.root)
        self.assertTrue(all(case["status"]=="unavailable" for case in result))

    def test_wrong_or_missing_applied_gamma_cannot_reach_pixel_comparison(self):
        def wrong_gamma(*args,**kwargs):
            child=self.child(*args,**kwargs)
            return golden.RenderResult(True,"rendered",0,"gamma_correction = 0.60\n",child.stderr)
        with self.reader() as reader,patch.object(render,"candidate_identity",return_value=self.provenance),patch.object(
                golden,"render_case",side_effect=wrong_gamma):
            result=render.render_cases(self.profile,self.baseline,self.probe,self.root/"runs",reader=reader,runtime_root=self.root)
        self.assertTrue(all(case["status"]=="unavailable" for case in result))
        self.assertTrue(all(case["comparison_status"]=="not_run" for case in result))

    def test_driver_change_invalidates_all_observations(self):
        with patch.object(render,"driver_digest",side_effect=["a"*64,"b"*64],create=True):
            result=self.run_profile()
        self.assertTrue(all(case["status"]=="unavailable" for case in result))

    def test_cli_unavailable_originals_still_records_every_selected_case(self):
        original=render.render_cases
        def run(*args,**kwargs):
            return original(*args,runtime_root=self.root,**kwargs)
        arguments=["render_cases","--profile","profile.json","--baseline","baseline.json","--candidate",str(self.probe),
            "--game-dir",str(self.root/"missing"),"--out-dir",str(self.root/"runs")]
        with patch("sys.argv",arguments),patch.object(render,"read_json",side_effect=[self.baseline,self.profile]),patch.object(
                render,"VerifiedArchives",side_effect=OSError("original install unavailable")),patch.object(
                render,"candidate_identity",return_value=self.provenance),patch.object(render,"render_cases",side_effect=run),patch(
                "sys.stdout",new_callable=io.StringIO) as stdout:
            self.assertEqual(1,render.main())
        report=json.loads(Path(json.loads(stdout.getvalue())["results"]).read_text())
        self.assertEqual({"unavailable":6},report["counts"])
        self.assertIn("original install unavailable",report["error"])

    def test_cli_missing_archive_dependency_still_accounts_for_selected_cases(self):
        with patch("sys.argv",["render_cases","--profile","profile.json","--baseline","baseline.json",
                "--candidate",str(self.probe),"--game-dir",str(self.root),"--out-dir",str(self.root/"runs")]),patch.object(
                render,"read_json",side_effect=[self.baseline,self.profile]),patch.object(
                render,"VerifiedArchives",side_effect=ModuleNotFoundError("No module named 'mpyq'")),patch.object(
                render,"render_cases",return_value=[{"status":"unavailable","artifacts":{"directory":str(self.root/"run"/"c0")}}]) as run,patch(
                "sys.stdout",new_callable=io.StringIO):
            self.assertEqual(1,render.main())
        self.assertIn("mpyq",run.call_args.kwargs["reader_error"])
