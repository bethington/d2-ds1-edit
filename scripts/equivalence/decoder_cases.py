"""Source-bound, finite authored decoder replay; no original-game execution."""
import argparse
from collections import Counter
import json
from pathlib import Path
import subprocess
import tempfile

from .compare import field_differences
from .contracts import canonical_digest, payload_digest, read_json, require
from .ds1_probe import ROOT, probe_identity, source_digest
from .baseline import file_digest

SOURCE_MANIFEST=ROOT/"test/equivalence/visual-probe-sources.json"
FRAME_FIELDS={"width","height","stride","origin_x","origin_y","frame","direction",
              "source_flags","pixels_len","pixels","write_mask"}


def read_frames(directory,kind,direction):
    directory=Path(directory).resolve()
    document=read_json(directory/"frames.json")
    require(document,isinstance(document,dict) and set(document)=={
        "schema","kind","rows","transparency","origin_space","frames"},"unexpected frame envelope")
    require(document,document["schema"]=="ds1edit.index-frames/1" and document["kind"]==kind and
        document["rows"]=="top-down" and document["transparency"]=="index-0" and
        document["origin_space"]==("subtile coordinates before bitmap y adjustment" if kind=="dt1" else
        "source frame coordinates"),"unexpected decoder interpretation")
    source=document["frames"]
    require(source,isinstance(source,list) and 0<len(source)<=16384,"empty/invalid frame count")
    result={key:value for key,value in document.items() if key!="frames"}; result["frames"]=[]
    total=0
    def buffer(name,length):
        require(name,isinstance(name,str) and name and Path(name).name==name and
                "/" not in name and "\\" not in name and ":" not in name,"unsafe frame payload name")
        path=directory/name
        require(path,not path.is_symlink() and path.resolve().parent==directory,"frame payload escapes output")
        require(path,path.stat().st_size==length,"frame payload size mismatch")
        return path.read_bytes()
    for index,frame in enumerate(source):
        require(frame,isinstance(frame,dict) and set(frame)==FRAME_FIELDS|({"dt1"} if kind=="dt1" else set()),
                "missing/unexpected frame fields")
        for key in FRAME_FIELDS-{"pixels","write_mask"}:
            require(frame,type(frame[key]) is int,"non-integer frame metadata")
        width,height=frame["width"],frame["height"]
        require(frame,0<=width<=2**31-1 and 0<=height<=2**31-1 and
                (kind=="dt1" or (width>0 and height>0)) and frame["stride"]==width and
                frame["pixels_len"]==width*height,"invalid frame geometry")
        require(frame,frame["frame"]==index and frame["direction"]==direction and
                0<=frame["source_flags"]<=2**32-1 and all(-2**31<=frame[k]<2**31 for k in
                ("origin_x","origin_y")),"invalid frame order/direction/origin")
        total+=width*height; require(total,total<=64*1024*1024,"frame budget exceeded")
        item={key:value for key,value in frame.items() if key not in ("pixels","write_mask")}
        item["pixels_hex"]=buffer(frame["pixels"],frame["pixels_len"]).hex()
        if frame["write_mask"] is None:
            require(frame,kind=="dt1","decoder write observation missing")
            item["write_mask_hex"]=None
        else:
            mask=buffer(frame["write_mask"],frame["pixels_len"])
            require(mask,all(value in (0,1) for value in mask),"invalid write mask")
            item["write_mask_hex"]=mask.hex()
        if kind=="dt1":
            require(frame,isinstance(frame["dt1"],dict) and set(frame["dt1"])=={
                "orientation","main_index","sub_index","rarity","animated","roof_y"} and
                all(type(value) is int for value in frame["dt1"].values()),"invalid DT1 metadata")
        result["frames"].append(item)
    return result


def compare_frames(expected,actual):
    return field_differences(expected,actual)


def run_case(case,probe,directory):
    directory=Path(directory); directory.mkdir(parents=True,exist_ok=False)
    result={"schema":"ds1edit.case/1","id":case["id"],"lane":"portable","required":True,
        "status":"unavailable","failures":[],"artifacts":{"directory":str(directory)},
        "coverage":{"distinct_inputs":0},"expected_sha256":payload_digest(case["expected"]),
        "actual_sha256":None,"input_sha256":None}
    try:
        input_path=(ROOT/case["input"]).resolve()
        # Compute before the child; byte identity is checked again after it exits.
        if input_path.is_file(): result["input_sha256"]=file_digest(input_path)
        child=subprocess.run([str(Path(probe).resolve()),"decode","--kind",case["kind"],
            "--input",str(input_path),"--direction",str(case["direction"]),"--out-dir",str((directory/"output").resolve())],
            cwd=directory,shell=False,capture_output=True,timeout=60)
        (directory/"stdout.txt").write_bytes(child.stdout); (directory/"stderr.txt").write_bytes(child.stderr)
        require(child,child.returncode==0,f"decoder exited {child.returncode}")
        require(input_path,result["input_sha256"] is not None and file_digest(input_path)==result["input_sha256"],
                "decoder input missing or changed")
        actual=read_frames(directory/"output",case["kind"],case["direction"])
        result["actual_sha256"]=payload_digest(actual)
        result["failures"]=compare_frames(case["expected"],actual)
        result["status"]="mismatch" if result["failures"] else "pass"
        result["coverage"]["distinct_inputs"]=1
        (directory/"actual.json").write_text(json.dumps(actual,indent=2)+"\n",encoding="utf-8")
    except (OSError,ValueError,KeyError,TypeError,subprocess.SubprocessError) as error:
        result["failures"].append({"error":str(error)})
    return result


def run_authored(profile,probe,out_dir):
    require(profile,isinstance(profile,dict) and profile.get("schema")=="ds1edit.decoder-authored/1" and
            isinstance(profile.get("cases"),list) and bool(profile["cases"]),"invalid/empty authored decoder profile")
    cases=profile["cases"]
    require(cases,all(isinstance(c,dict) and set(c)=={"id","kind","direction","input","expected"} and
        isinstance(c["id"],str) and c["id"] and c["kind"] in ("dc6","dcc","dt1") and
        type(c["direction"]) is int and 0<=c["direction"]<32 and isinstance(c["input"],str) and
        not Path(c["input"]).is_absolute() and ".." not in c["input"].split("/") and
        "\\" not in c["input"] and ":" not in c["input"] for c in cases),"invalid decoder case")
    require(cases,len({c["id"] for c in cases})==len(cases),"duplicate decoder case")
    out_dir=Path(out_dir).resolve(); out_dir.mkdir(parents=True,exist_ok=True)
    directory=Path(tempfile.mkdtemp(prefix="decoder-authored-",dir=out_dir))
    report={"schema":"ds1edit.decoder-results/1","scope":"finite authored candidate decoder regression",
        "original_game_qualified":False,"limitations":["No original-game decoder observations are present.",
        "DT1 cache indices expose no explicit literal-zero versus skip write mask."],
        "profile_digest":canonical_digest(profile),"driver_sha256":file_digest(Path(__file__)),
        "cases":[{"schema":"ds1edit.case/1","id":case["id"],"lane":"portable","required":True,
            "status":"not_run","failures":[],"coverage":{"distinct_inputs":0},
            "input_sha256":None,"expected_sha256":payload_digest(case["expected"]),"actual_sha256":None,
            "platform":None,"provenance":None,"contract_digest":canonical_digest(profile),
            "baseline_digest":None,"artifacts":{}} for case in cases]}
    try:
        provenance=probe_identity(probe,directory/"build",SOURCE_MANIFEST)
        for index,case in enumerate(cases):
            result=run_case(case,probe,directory/f"case-{index:04d}")
            result.update(provenance=provenance,platform=provenance["platform"],
                contract_digest=report["profile_digest"],baseline_digest=None)
            report["cases"][index]=result
        require(provenance,source_digest(SOURCE_MANIFEST)==provenance["source_digest"] and
                file_digest(Path(probe))==provenance["executable_sha256"] and
                file_digest(Path(__file__))==report["driver_sha256"],"decoder source/executable/driver changed during replay")
    except (OSError,ValueError,KeyError,TypeError,subprocess.SubprocessError) as error:
        report["identity_error"]=str(error)
        for case in report["cases"]:
            if case["status"]=="not_run":
                case["status"]="unavailable"; case["failures"].append({"error":str(error)})
    report["counts"]=dict(Counter(c["status"] for c in report["cases"]))
    report["authored_ready"]=(len(report["cases"])==len(cases) and
        all(c["status"]=="pass" for c in report["cases"]) and "identity_error" not in report)
    report["distinct_inputs"]=len({c["input_sha256"] for c in report["cases"] if c["status"]=="pass"})
    (directory/"results.json").write_text(json.dumps(report,indent=2)+"\n",encoding="utf-8")
    return report,directory


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--profile",type=Path,required=True)
    parser.add_argument("--probe",type=Path,required=True)
    parser.add_argument("--out-dir",type=Path,required=True)
    args=parser.parse_args()
    report,directory=run_authored(read_json(args.profile),args.probe,args.out_dir)
    print(json.dumps({"authored_ready":report["authored_ready"],"original_game_qualified":False,
        "counts":report["counts"],"results":str(directory/"results.json")}))
    return 0 if report["authored_ready"] else 1


if __name__=="__main__": raise SystemExit(main())
