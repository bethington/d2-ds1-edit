"""Pinned six-map diagnosis; historical PNG comparisons are not game truth."""
import argparse
from collections import Counter
from contextlib import nullcontext
import hashlib
import json
import math
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tempfile
from PIL import Image,ImageChops

from scripts import run_golden_tests as golden
from .baseline import ARCHIVES,_ds1_metadata,file_digest,normalize_virtual
from .contracts import canonical_digest,read_json,require,sha256,validate_baseline
from .ds1_probe import ROOT,probe_identity,source_digest,source_files
from .ds1_reference import VerifiedArchives

SOURCE_MANIFEST=ROOT/"test/equivalence/render-probe-sources.json"
CORE_ACTS=dict(zip(golden.CORE_MAPS,(1,1,2,3,4,5)))
REQUIRED_FEATURES=tuple([f"act{i}" for i in range(1,6)]+["dt1","dcc","dc6","composition","png","apng"])
COMPOSITION_CASES=("real_composition_changes_overlap_priority_by_frame_and_direction",
    "signed_layer_origins_create_exact_union_and_transparent_borders",
    "absent_optional_component_and_no_loadable_component_are_distinct",
    "current_palette_is_used_without_swapping_channels_or_dropping_alpha",
    "malformed_dc6_component_cannot_become_a_successful_empty_animation",
    "undeclared_components_are_not_loaded_or_allowed_to_expand_the_canvas")
PORTABLE_DEFINITIONS=(
    ("decoder","test/fixtures/visual/authored-cases.json",("dt1","dcc","dc6"),
        ("dcc-flat-delta","dcc-raw-pixels","dcc-moving-equal","dc6-multi-direction-0","dc6-multi-direction-1","dt1-variants")),
    ("exports","test/equivalence/fixtures/export-authored.json",("png","apng"),
        ("animation.png","single.png","tiny.png","multi/dir_00/frame_000.png","multi/dir_00/frame_001.png",
         "multi/dir_01/frame_000.png","multi/dir_01/frame_001.png","delta/frame_000.png","delta/frame_001.png","delta/frame_002.png")),
    ("composition","test/test_compose_render.c",("composition",),COMPOSITION_CASES))


def _file(item,root):
    name=item["path"]
    require(item,isinstance(name,str) and name and not Path(name).is_absolute() and
        all(part not in ("",".","..") for part in name.split("/")) and "\\" not in name and ":" not in name,
        "unsafe visual profile file")
    path=Path(root)/name
    require(path,not path.is_symlink() and path.resolve().is_relative_to(Path(root).resolve()) and
        sha256(item["sha256"]) and file_digest(path)==item["sha256"],f"visual file identity differs: {name}")
    return path


def validate_profile(profile,baseline,runtime_root=ROOT):
    validate_baseline(baseline)
    require(profile,isinstance(profile,dict) and profile.get("schema")=="ds1edit.visual-profile/1" and
        profile.get("baseline_digest")==baseline["digest"],"visual profile/baseline identity mismatch")
    config=profile["configuration"]
    require(config,config==baseline["render"] and config.get("overlays") is False and config.get("preferences") is False and
        type(config.get("seed")) is int and config["seed"]==20020101 and config.get("frame")==0 and
        config.get("phase")=="after-load-before-first-tick" and config.get("prng")=="host CRT" and
        config.get("zoom")==golden.GOLDEN_ZOOM=="1:4" and type(config.get("gamma")) in (int,float) and
        math.isfinite(config["gamma"]) and config["gamma"]>0,"unsupported/unpinned visual configuration")
    require(profile,set(profile["required_features"])==set(REQUIRED_FEATURES) and
        len(profile["required_features"])==len(REQUIRED_FEATURES),"missing/duplicate required visual features")
    cases=profile["cases"]
    require(cases,isinstance(cases,list) and len(cases)==6 and {case["id"] for case in cases}==set(CORE_ACTS),
        "all six core map identities are required exactly once")
    for case in cases:
        require(case,case["act"]==CORE_ACTS[case["id"]] and case["features"]==[f"act{case['act']}"] and
            all(type(case[k]) is int and case[k]>=0 for k in ("lvltype","lvlprest")),"invalid core-map selection")
        require(case,case["palette"]["path"]==rf"data\global\palette\act{case['act']}\pal.pl2","wrong Act palette")
        for item in (case["resource"],case["palette"]):
            key=item["path"]
            require(item,key==normalize_virtual(key) and key in baseline["assets"] and
                item["sha256"]==baseline["assets"][key]["sha256"],f"visual resource identity differs: {key}")
        _file(case["reference"],runtime_root)
        require(case,"input_binding" in case["reference"],"reference input binding must be explicit, including null")
    _file(profile["template"],runtime_root)
    names=[item["path"] for item in profile["runtime_assets"]]
    require(names,len(names)==len(set(names)) and {"assets/editor/obj.txt","assets/editor/ds1edit.dt1"}<=set(names),
        "required runtime editor assets missing/duplicated")
    for item in profile["runtime_assets"]:
        require(item,item["path"].startswith(("assets/editor/","assets/ui/")),"unexpected runtime asset scope")
        _file(item,runtime_root)
    require(profile,len(profile["portable"])==len(PORTABLE_DEFINITIONS),"missing portable visual features")
    for item,(kind,path,features,ids) in zip(profile["portable"],PORTABLE_DEFINITIONS):
        require(item,item["kind"]==kind and item["path"]==path and item["features"]==list(features) and
            item["case_ids"]==list(ids),"missing/changed portable feature-case coverage")
        _file(item,runtime_root)
    return profile


def candidate_identity(candidate,directory):
    expected={p.relative_to(ROOT).as_posix() for p in (ROOT/"src").rglob("*") if p.is_file() and
        p.suffix.lower() in (".c",".h",".rc",".manifest",".m",".mm",".s",".asm",".in")}
    expected.update(("CMakeLists.txt","test/CMakeLists.txt","test/equivalence/render-probe-sources.json",
        "test/test_compose_render.c","test/unity/unity.c","test/unity/unity.h","test/unity/unity_internals.h"))
    require(expected,set(source_files(SOURCE_MANIFEST))==expected,"native renderer source scope is incomplete")
    identity=probe_identity(candidate,directory,SOURCE_MANIFEST)
    build=read_json(Path(directory)/"build-stdout.txt")
    require(build,build["configuration"]=="Release" and sha256(build.get("build_recipe_digest")),
        "renderer Release build recipe is unavailable")
    identity["build"]["recipe_digest"]=build["build_recipe_digest"]
    identity["packages"]=build.get("packages",{})
    return identity


def _configuration(profile,reader,runtime_root):
    text=_file(profile["template"],runtime_root).read_text(encoding="utf-8")
    settings={"d2_install":str(reader.files[ARCHIVES[0]][0].parent),"mod_dir":"",
        "data_dir":"assets/editor/","gamma_correction":f'{profile["configuration"]["gamma"]:.2f}',
        "default_zoom":"1:4","full_screen":"NO","upscale_enabled":"NO"}
    settings.update({name.removesuffix(".mpq"):str(reader.files[name][0]) for name in ARCHIVES})
    for name,value in settings.items():
        pattern=rf"(?m)^{re.escape(name)}[ \t]*=.*$"
        require(text,len(re.findall(pattern,text))<=1,f"duplicate configuration setting: {name}")
        if re.search(pattern,text): text=re.sub(pattern,lambda _:f"{name} = {value}",text)
        else: text+=f"\n{name} = {value}\n"
    return text


def _pixels(path):
    with Image.open(path) as image:
        image.load(); image=image.convert("RGBA")
        return {"width":image.width,"height":image.height,
            "rgba_sha256":hashlib.sha256(struct.pack("<II",*image.size)+image.tobytes()).hexdigest()}


def _portable(profile,paths,directory,runtime_root):
    results=[]
    for item in profile["portable"]:
        kind=item["kind"]; result={"kind":kind,"features":item["features"],"status":"unavailable","case_ids":[]}
        try:
            require(paths,kind in paths,f"{kind} feature probe not supplied")
            if kind=="composition":
                identity=candidate_identity(paths[kind],directory/kind/"build")
                child=subprocess.run([str(Path(paths[kind]).resolve())],cwd=directory,shell=False,
                    capture_output=True,timeout=30)
                (directory/"composition-stdout.txt").write_bytes(child.stdout)
                (directory/"composition-stderr.txt").write_bytes(child.stderr)
                require(child,child.returncode==0,"composition feature probe failed")
                matches=re.findall(r":([^:\r\n]+):(PASS|FAIL|IGNORE)(?::[^\r\n]*)?",child.stdout.decode("utf-8",errors="replace"))
                require(matches,len(matches)==len(item["case_ids"]) and {name for name,status in matches}==set(item["case_ids"]) and
                    all(status=="PASS" for name,status in matches),"composition feature cases missing/failed")
                require(identity,source_digest(SOURCE_MANIFEST)==identity["source_digest"] and
                    file_digest(Path(paths[kind]))==identity["executable_sha256"],"composition identity changed")
                result.update(status="pass",case_ids=item["case_ids"],provenance=identity)
            else:
                if kind=="decoder": from .decoder_cases import run_authored
                else: from .export_cases import run_authored
                report,artifacts=run_authored(read_json(_file(item,runtime_root)),paths[kind],directory/kind)
                require(report,report["authored_ready"] and [case["id"] for case in report["cases"]]==item["case_ids"],
                    f"{kind} feature cases missing/failed")
                result.update(status="pass",case_ids=item["case_ids"],artifacts=str(artifacts/"results.json"))
        except (OSError,ValueError,KeyError,TypeError,subprocess.SubprocessError) as error:
            result["error"]=str(error)
        results.append(result)
    return results


def driver_digest():
    return canonical_digest({p.relative_to(ROOT).as_posix():file_digest(p) for p in
        [*sorted((ROOT/"scripts/equivalence").glob("*.py")),ROOT/"scripts/run_golden_tests.py",ROOT/"scripts/compare_golden.py",ROOT/"tools/d2mpq.py"]})


def render_cases(profile:dict,baseline:dict,candidate:Path,out_dir:Path,*,reader=None,runtime_root=ROOT,probes=None,reader_error=None)->list[dict]:
    validate_profile(profile,baseline,runtime_root)
    out_dir=Path(out_dir).resolve(); out_dir.mkdir(parents=True,exist_ok=True)
    directory=Path(tempfile.mkdtemp(prefix="r4-",dir=out_dir))
    driver=driver_digest()
    cases=[]
    for index,item in enumerate(profile["cases"]):
        path=directory/f"c{index}"; path.mkdir()
        cases.append({"schema":"ds1edit.case/1","id":item["id"],"lane":"corpus","required":True,
            "status":"not_run","comparison_status":"not_run","determinism_status":"not_run","platform":None,
            "provenance":None,"contract_digest":canonical_digest(profile),"baseline_digest":baseline["digest"],
            "input_sha256":None,"expected_sha256":item["reference"]["sha256"],"actual_sha256":None,
            "coverage":{"distinct_inputs":0},"failures":[],"limitations":[],"artifacts":{"directory":str(path)}})
    report={"schema":"ds1edit.visual-results/1","baseline_digest":baseline["digest"],"driver_digest":driver,
        "profile_digest":canonical_digest(profile),"cases":cases,"portable":[],"required_ready":False}
    try:
        identity=candidate_identity(candidate,directory/"build")
        require(reader,reader is not None and reader.baseline["digest"]==baseline["digest"],
            reader_error or "verified original reader unavailable")
        reader.verify_files()
        configuration=_configuration(profile,reader,runtime_root)
        for item,case in zip(profile["cases"],cases):
            path=Path(case["artifacts"]["directory"]); case.update(platform=identity["platform"],provenance=identity)
            try:
                data=reader.read_effective(item["resource"]["path"]); dims,deps=_ds1_metadata(data)
                require(data,file_digest(_file(item["reference"],runtime_root))==case["expected_sha256"],"reference changed")
                case["input_sha256"]=hashlib.sha256(data).hexdigest(); (path/"input.ds1").write_bytes(data)
                require(data,struct.unpack_from("<i",data,12)[0]==item["act"]-1 if dims["version"]>=8 else item["act"]==1,
                    "map Act differs from declared case")
                palette=reader.read_effective(item["palette"]["path"]); (path/"palette-source.pl2").write_bytes(palette)
                dependencies=[reader.verify_resource(name) for name in deps]
                (path/"inputs.json").write_text(json.dumps({"map":item["resource"],"dimensions":dims,
                    "dependencies":dependencies,"palette":item["palette"],"configuration":profile["configuration"]},indent=2)+"\n")
                for asset in profile["runtime_assets"]:
                    target=path/asset["path"]; target.parent.mkdir(parents=True,exist_ok=True)
                    shutil.copyfile(_file(asset,runtime_root),target)
                (path/"tmp").mkdir(); config_file=path/"Ds1edit.ini"; config_file.write_text(configuration,encoding="utf-8")
                config_hash=file_digest(config_file); observations=[]
                for repetition in range(2):
                    preferences=path/f"p{repetition}"; preferences.mkdir()
                    env=dict(os.environ); env.update({key:str(preferences) for key in ("APPDATA","LOCALAPPDATA","XDG_CONFIG_HOME")})
                    output=path/f"actual-{repetition}.png"
                    child=golden.render_case(Path(candidate).resolve(),path,(str(item["lvltype"]),str(item["lvlprest"])),
                        "input.ds1",output,env=env)
                    (path/f"stdout-{repetition}.txt").write_text(child.stdout,encoding="utf-8")
                    (path/f"stderr-{repetition}.txt").write_text(child.stderr,encoding="utf-8")
                    require(child,child.ok,child.reason)
                    applied_gamma=re.findall(r"(?m)^gamma_correction[ \t]*=[ \t]*([^\r\n]+)",child.stdout)
                    require(child,applied_gamma==[f'{profile["configuration"]["gamma"]:.2f}'],
                        "renderer applied gamma is absent or differs from the pinned configuration")
                    observations.append({**_pixels(output),"applied_gamma":applied_gamma[0]})
                    require(path,file_digest(path/"input.ds1")==case["input_sha256"] and file_digest(config_file)==config_hash,
                        "renderer modified its input/configuration")
                case["observations"]=observations
                case["determinism_status"]="pass" if observations[0]==observations[1] else "mismatch"
                reference=path/"reference.png"; shutil.copyfile(_file(item["reference"],runtime_root),reference)
                match,stats=golden.compare_images(reference,path/"actual-0.png",0)
                case["comparison_status"]="pass" if match else "mismatch"; case["statistics"]=stats
                case["actual_sha256"]=file_digest(path/"actual-0.png"); case["coverage"]["distinct_inputs"]=1
                if not match:
                    with Image.open(reference) as before,Image.open(path/"actual-0.png") as after:
                        before=before.convert("RGB"); after=after.convert("RGB")
                        if before.size==after.size:
                            diff=ImageChops.difference(before,after); diff.save(path/"difference.png")
                            case["difference_bbox"]=diff.getbbox()
                case["limitations"].extend(["Historical reference input/state binding is unverified; comparison is diagnostic.",
                    "Native tile-cache indices, applied palette and per-object chosen frames are not observed by this adapter."])
                case["status"]="mismatch" if not match or case["determinism_status"]!="pass" else "partial"
            except (OSError,ValueError,KeyError,TypeError,struct.error,subprocess.SubprocessError) as error:
                case["status"]="unavailable"; case["failures"].append({"error":str(error)})
        report["portable"]=_portable(profile,probes or {},directory,runtime_root)
        reader.verify_files()
        require(identity,source_digest(SOURCE_MANIFEST)==identity["source_digest"] and
            file_digest(Path(candidate))==identity["executable_sha256"],"renderer source/executable changed")
        validate_profile(profile,baseline,runtime_root)
        require(driver,driver_digest()==driver,"visual driver changed during the run")
    except (OSError,ValueError,KeyError,TypeError,subprocess.SubprocessError) as error:
        report["error"]=str(error)
        for case in cases:
            case["status"]="unavailable"; case["failures"].append({"error":str(error)})
    report["counts"]=dict(Counter(case["status"] for case in cases))
    report["comparison_counts"]=dict(Counter(case["comparison_status"] for case in cases))
    report["distinct_inputs"]=len({case["input_sha256"] for case in cases if case["coverage"]["distinct_inputs"]})
    (directory/"results.json").write_text(json.dumps(report,indent=2)+"\n",encoding="utf-8")
    return cases


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ("profile","baseline","candidate","game-dir","out-dir"):
        parser.add_argument("--"+name,required=True,type=Path)
    for kind in ("decoder","exports","composition"):
        parser.add_argument("--"+kind+"-probe",type=Path)
    args=parser.parse_args(); baseline=read_json(args.baseline); profile=read_json(args.profile)
    probes={kind:getattr(args,kind+"_probe") for kind in ("decoder","exports","composition") if getattr(args,kind+"_probe")}
    reader_error=None
    try:
        context=VerifiedArchives(args.game_dir,baseline)
    except (OSError,ValueError,KeyError,TypeError,RuntimeError,ImportError) as error:
        reader_error=str(error); context=nullcontext(None)
    with context as reader:
        results=render_cases(profile,baseline,args.candidate,args.out_dir,reader=reader,probes=probes,reader_error=reader_error)
    print(json.dumps({"counts":dict(Counter(case["status"] for case in results)),"required_ready":False,
        "results":str(Path(results[0]["artifacts"]["directory"]).parent/"results.json")}))
    return 1


if __name__=="__main__": raise SystemExit(main())
