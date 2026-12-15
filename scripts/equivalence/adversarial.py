"""Finite authored parser safety campaign; accepted mutations are not game equivalence."""
import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import random
import struct
import subprocess
import tempfile

from .baseline import file_digest
from .compare import field_differences
from .contracts import canonical_digest,read_json,require
from .decoder_cases import read_frames
from .ds1_cases import canonical_map
from .ds1_probe import ROOT,probe_identity

MAX_PAYLOAD=1024*1024
MINIMUM={"ds1":12,"dt1":276,"dcc":15,"dc6":24,"cof":28,"animdata":1024}
MANIFESTS={"ds1":"ds1-probe-sources.json","dt1":"visual-probe-sources.json",
    "dcc":"visual-probe-sources.json","dc6":"visual-probe-sources.json",
    "cof":"data-probe-sources.json","animdata":"data-probe-sources.json"}


def mutations(kind,valid_bytes,seed):
    require(kind,kind in MINIMUM,"unsupported mutation kind")
    require(valid_bytes,isinstance(valid_bytes,bytes) and 0<len(valid_bytes)<=MAX_PAYLOAD,"authored payload limit exceeded")
    require(seed,type(seed) is int,"integer mutation seed required")
    seen={hashlib.sha256(valid_bytes).digest()}
    def emit(name,data):
        digest=hashlib.sha256(data).digest()
        if digest not in seen:
            seen.add(digest); return name,data
        return None
    # Every word boundary covers these small authored wire headers/records;
    # final byte tails exercise fields that do not end on a word boundary.
    for size in sorted(set(range(0,len(valid_bytes),4))|{max(0,len(valid_bytes)-n) for n in (1,2,3)}):
        item=emit(f"truncate@{size}",valid_bytes[:size])
        if item: yield item
    offsets={0,4,8,12,16,20}
    if kind=="dt1": offsets.update((268,272,276+72,276+76,276+80))
    if kind=="dc6" and len(valid_bytes)>=28:
        frame=struct.unpack_from("<I",valid_bytes,24)[0]
        offsets.update((24,frame,frame+4,frame+8,frame+28))
    if kind=="animdata":
        pos=0
        for _ in range(256):
            if pos+4>len(valid_bytes): break
            offsets.add(pos); count=struct.unpack_from("<I",valid_bytes,pos)[0]
            pos+=4+160*count
    for offset in sorted(offsets):
        if offset+4>len(valid_bytes): continue
        for value in (0,1,0x7fffffff,0x80000000,0xffffffff):
            changed=bytearray(valid_bytes); struct.pack_into("<I",changed,offset,value)
            item=emit(f"word@{offset}:{value:08x}",bytes(changed))
            if item: yield item
    if kind=="cof":
        for offset in range(min(3,len(valid_bytes))):
            changed=bytearray(valid_bytes); changed[offset]=255
            item=emit(f"dimension@{offset}:ff",bytes(changed))
            if item: yield item
    if kind=="ds1":
        changed=bytearray(valid_bytes)
        for offset in range(20,min(len(changed),128)):
            if changed[offset]==0: changed[offset]=65
        item=emit("missing-nul-header",bytes(changed))
        if item: yield item
    rng=random.Random(f"{kind}:{seed}")
    for index in range(16):
        offset=rng.randrange(len(valid_bytes)); bit=rng.randrange(8)
        changed=bytearray(valid_bytes); changed[offset]^=1<<bit
        item=emit(f"bit@{index}:{offset}:{bit}",bytes(changed))
        if item: yield item


def identity(probe,directory,kind):
    return probe_identity(probe,directory,ROOT/"test/equivalence"/MANIFESTS[kind])


def driver_digest():
    return canonical_digest({path.relative_to(ROOT).as_posix():file_digest(path)
        for path in sorted((ROOT/"scripts/equivalence").glob("*.py"))})


def _file(name):
    require(name,isinstance(name,str) and name.startswith(("test/fixtures/","test/equivalence/fixtures/")) and
        not Path(name).is_absolute() and ".." not in name.split("/") and "\\" not in name and ":" not in name,"unsafe authored fixture path")
    path=ROOT/name
    require(path,path.resolve().is_relative_to(ROOT.resolve()) and not path.is_symlink(),"authored fixture escapes root")
    return path


def _output(kind,directory):
    if kind in ("dt1","dcc","dc6"): return read_frames(directory/"frames",kind,0)
    document=read_json(directory/"actual.json")
    if kind=="ds1": return canonical_map(document,{})
    keys={"schema","kind","buckets","records"} if kind=="animdata" else {
        "schema","kind","layers","frames","directions","priority_len"}
    require(document,set(document)==keys and document["schema"]=="ds1edit.data-parse/1" and document["kind"]==kind and
        all(type(document[k]) is int and document[k]>=0 for k in keys-{"schema","kind"}),"invalid data parser observation")
    return document


def _expected(item):
    if "expected" in item: return item["expected"]
    document=read_json(_file(item["expected_path"]))
    if "expected_case" in item:
        matches=[case for case in document["cases"] if case["id"]==item["expected_case"]]
        require(matches,len(matches)==1,"missing/duplicate decoder success control")
        return matches[0]["expected"]
    return canonical_map(document,{}) if item["kind"]=="ds1" else document


def run_adversarial(profile,probes,out_dir):
    require(profile,profile.get("schema")=="ds1edit.adversarial/1" and type(profile.get("seed")) is int and
        profile.get("max_payload")==MAX_PAYLOAD and profile.get("timeout_s")==10 and
        (profile.get("case_budget") is None or type(profile["case_budget"]) is int and profile["case_budget"]>=0),"invalid campaign bounds")
    fixtures=profile["fixtures"]
    require(fixtures,fixtures and len({item["id"] for item in fixtures})==len(fixtures),"empty/duplicate campaign fixtures")
    prepared=[]
    for item in fixtures:
        kind=item["kind"]; require(kind,kind in MINIMUM,"unsupported parser kind")
        path=_file(item["input"])
        require(path,0<path.stat().st_size<=MAX_PAYLOAD and file_digest(path)==item["sha256"],"authored fixture identity/size differs")
        data=path.read_bytes(); expected=_expected(item)
        prepared.extend((item,name,payload,expected if name=="control" else None) for name,payload in
            [("control",data),*mutations(kind,data,profile["seed"])])
    out_dir=Path(out_dir).resolve(); out_dir.mkdir(parents=True,exist_ok=True)
    directory=Path(tempfile.mkdtemp(prefix="adversarial-",dir=out_dir))
    driver=driver_digest(); profile_digest=canonical_digest(profile)
    cases=[]; identities={}; errors={}
    for kind in sorted({item["kind"] for item in fixtures}):
        try:
            require(probes,kind in probes,f"{kind} production probe unavailable")
            identities[kind]=identity(probes[kind],directory/"build"/kind,kind)
        except (OSError,ValueError,KeyError,TypeError,subprocess.SubprocessError) as error: errors[kind]=str(error)
    for index,(item,name,payload,expected) in enumerate(prepared):
        path=directory/f"c{index:05d}"; path.mkdir(); (path/"input.bin").write_bytes(payload)
        cases.append({"schema":"ds1edit.case/1","id":f'{item["id"]}:{name}',"lane":"portable","required":True,
            "status":"not_run","kind":item["kind"],"mutation":name,"contract_digest":profile_digest,"baseline_digest":None,
            "input_sha256":hashlib.sha256(payload).hexdigest(),"expected_sha256":canonical_digest(expected) if expected is not None else None,
            "actual_sha256":None,"coverage":{"distinct_inputs":0},"failures":[],"provenance":identities.get(item["kind"]),
            "platform":identities.get(item["kind"],{}).get("platform"),"artifacts":{"directory":str(path)},
            "limitations":["Authored memory-safety/controlled-rejection evidence; accepted mutations are not semantic or original-game equivalence."]})
    report={"schema":"ds1edit.adversarial-results/1","profile_digest":profile_digest,"driver_sha256":driver,
        "seed":profile["seed"],"cases":cases,"authored_ready":False,"original_game_qualified":False}
    def save():
        report["counts"]=dict(Counter(case["status"] for case in cases))
        report["distinct_inputs"]=len({case["input_sha256"] for case in cases if case["coverage"]["distinct_inputs"]})
        report["authored_ready"]=bool(cases) and all(case["status"]=="pass" for case in cases)
        stage=directory/"results.json.stage"; stage.write_text(json.dumps(report,indent=2)+"\n"); stage.replace(directory/"results.json")
    save(); attempted=0
    for (item,name,payload,expected),case in zip(prepared,cases):
        kind=item["kind"]; path=Path(case["artifacts"]["directory"])
        if kind in errors:
            case.update(status="unavailable",failures=[{"error":errors[kind]}]); continue
        if profile["case_budget"] is not None and attempted>=profile["case_budget"]: continue
        attempted+=1; executable=str(Path(probes[kind]).resolve())
        if kind=="ds1": command=[executable,"dump",str(path/"input.bin"),"--out",str(path/"actual.json")]
        elif kind in ("cof","animdata"):
            command=[executable,"parse","--kind",kind,"--input",str(path/"input.bin"),"--out",str(path/"actual.json")]
        else:
            command=[executable,"decode","--kind",kind,"--input",str(path/"input.bin"),"--direction","0","--out-dir",str(path/"frames")]
        (path/"reproduce.json").write_text(json.dumps({"command":command,"cwd":str(path),"timeout_s":10,
            "input_sha256":case["input_sha256"],"seed":profile["seed"],"provenance":case["provenance"]},indent=2)+"\n")
        try:
            child=subprocess.run(command,cwd=path,shell=False,capture_output=True,timeout=10)
            (path/"stdout.txt").write_bytes(child.stdout); (path/"stderr.txt").write_bytes(child.stderr)
            case["returncode"]=child.returncode
            require(child,not any(marker in child.stderr for marker in (b"AddressSanitizer",b"UndefinedBehaviorSanitizer",
                b"runtime error:",b"LeakSanitizer")),"sanitizer diagnostic")
            require(child,child.returncode in ((0,2,255) if kind=="ds1" else (0,2)),f"unexpected exit/crash: {child.returncode}")
            if child.returncode==0:
                require(payload,len(payload)>=MINIMUM[kind],"accepted impossible short header")
                actual=_output(kind,path); case["actual_sha256"]=canonical_digest(actual)
                if expected is not None: require(actual,not field_differences(expected,actual),"valid control output differs")
                case["outcome"]="accepted"
            else:
                require(child,expected is None,"valid compatibility/success control rejected")
                require(child,child.stdout or child.stderr,"rejection has no diagnostic")
                case["outcome"]="rejected"
            require(path,file_digest(path/"input.bin")==case["input_sha256"],"parser modified input")
            case["status"]="pass"; case["coverage"]["distinct_inputs"]=1
        except subprocess.TimeoutExpired as error:
            (path/"stdout.txt").write_bytes(error.stdout or b""); (path/"stderr.txt").write_bytes(error.stderr or b"")
            case.update(status="mismatch",failures=[{"error":"parser timeout after 10s"}])
        except (OSError,ValueError,KeyError,TypeError,subprocess.SubprocessError) as error:
            case.update(status="mismatch",failures=[{"error":str(error)}])
        if attempted%50==0: save()
    for kind,original in identities.items():
        try:
            require(original,identity(probes[kind],directory/"build-final"/kind,kind)==original,
                "campaign source/executable identity changed")
        except (OSError,ValueError,KeyError,TypeError,subprocess.SubprocessError) as error:
            for case in cases:
                if case["kind"]==kind: case.update(status="unavailable",failures=[{"error":str(error)}])
    if driver_digest()!=driver:
        for case in cases: case.update(status="unavailable",failures=[{"error":"campaign driver dependencies changed"}])
    save(); return cases


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--profile",required=True,type=Path); parser.add_argument("--out-dir",required=True,type=Path)
    for kind in ("ds1","visual","data"): parser.add_argument("--"+kind+"-probe",type=Path)
    args=parser.parse_args(); probes={}
    for kind in MINIMUM:
        probe=args.ds1_probe if kind=="ds1" else args.data_probe if kind in ("cof","animdata") else args.visual_probe
        if probe: probes[kind]=probe
    cases=run_adversarial(read_json(args.profile),probes,args.out_dir)
    print(json.dumps({"counts":dict(Counter(case["status"] for case in cases)),
        "results":str(Path(cases[0]["artifacts"]["directory"]).parent/"results.json")}))
    return 0 if cases and all(case["status"]=="pass" for case in cases) else 1


if __name__=="__main__": raise SystemExit(main())
