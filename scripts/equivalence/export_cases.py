"""Decode exported files independently; finite authored evidence, no game capture."""
import argparse
import hashlib
import io
import json
from pathlib import Path
import struct
import subprocess
import tempfile
import zlib
from PIL import Image

from .contracts import canonical_digest, read_json, require
from .ds1_probe import ROOT, probe_identity, source_digest
from .baseline import file_digest

SOURCE_MANIFEST=ROOT/"test/equivalence/export-probe-sources.json"


def verify_export(path:Path,expected_frames:list[dict],expected_delays:list[tuple[int,int]]) -> dict:
    require(expected_frames,isinstance(expected_frames,list) and bool(expected_frames),"empty frame expectations")
    require(expected_delays,isinstance(expected_delays,list) and all(isinstance(pair,(tuple,list)) and len(pair)==2 and
        all(type(value) is int and 0<=value<=65535 for value in pair) for pair in expected_delays),"invalid delay expectations")
    data=Path(path).read_bytes()
    require(data,data[:8]==b"\x89PNG\r\n\x1a\n","not a PNG")
    position=8; controls=[]; sequences=[]; declared=None; chunk_index=0; ended=False; saw_image=False
    while position<len(data):
        require(data,position+12<=len(data),"truncated chunk header")
        length,=struct.unpack_from(">I",data,position); kind=data[position+4:position+8]
        require(data,length<=len(data)-position-12,"truncated chunk payload")
        payload=data[position+8:position+8+length]; crc,=struct.unpack_from(">I",data,position+8+length)
        require(data,zlib.crc32(kind+payload)&0xffffffff==crc,"PNG CRC mismatch")
        require(kind,chunk_index!=0 or (kind==b"IHDR" and length==13),"missing IHDR")
        if kind==b"acTL":
            require(kind,length==8 and declared is None and not saw_image,"invalid animation header")
            declared,=struct.unpack_from(">I",payload)
        elif kind==b"fcTL":
            require(kind,length==26 and declared is not None,"invalid frame control")
            sequence,=struct.unpack_from(">I",payload); sequences.append(sequence)
            controls.append(list(struct.unpack_from(">HH",payload,20)))
        elif kind==b"fdAT":
            require(kind,length>=4,"short frame data")
            sequence,=struct.unpack_from(">I",payload); sequences.append(sequence)
        elif kind==b"IDAT": saw_image=True
        position+=12+length; chunk_index+=1
        if kind==b"IEND":
            require(kind,length==0 and position==len(data),"invalid IEND or trailing data")
            ended=True; break
    require(data,ended and saw_image,"missing image data or IEND")
    require(controls,controls==[list(pair) for pair in expected_delays],"serialized frame delays differ")
    if declared is None: require(data,len(expected_frames)==1 and not controls,"still PNG expectation mismatch")
    else:
        require(data,declared==len(expected_frames)==len(controls),"declared frame count mismatch")
        require(sequences,sequences==list(range(len(sequences))),"APNG sequence order mismatch")
    with Image.open(io.BytesIO(data)) as image:
        require(image,image.format=="PNG" and image.n_frames==len(expected_frames) and
                not image.info.get("default_image",False),"decoded frame count/default image mismatch")
        for index,frame in enumerate(expected_frames):
            require(frame,isinstance(frame,dict) and set(frame)=={"width","height","rgba_hex"} and
                    all(type(frame[k]) is int and frame[k]>0 for k in ("width","height")),"invalid frame expectation")
            pixels=bytes.fromhex(frame["rgba_hex"])
            require(frame,len(pixels)==frame["width"]*frame["height"]*4,"invalid expected pixel count")
            image.seek(index); image.load()
            require(image,image.size==(frame["width"],frame["height"]),"decoded frame dimensions differ")
            require(image,image.convert("RGBA").tobytes()==pixels,f"frame {index} RGBA differs")
            if controls:
                numerator,denominator=expected_delays[index]
                milliseconds=1000*numerator/(denominator or 100)
                require(image,abs(image.info.get("duration",-1)-milliseconds)<1e-7,"decoded frame timing differs")
    return {"frame_count":len(expected_frames),"serialized_delays":controls,
            "file_sha256":hashlib.sha256(data).hexdigest(),"bytes":len(data)}


def run_authored(profile,probe,out_dir):
    require(profile,isinstance(profile,dict) and profile.get("schema")=="ds1edit.export-authored/1" and
        isinstance(profile.get("outputs"),list) and bool(profile["outputs"]),"invalid/empty export profile")
    outputs=profile["outputs"]
    require(outputs,all(isinstance(item,dict) and set(item)=={"name","frames","delays"} and
        isinstance(item["name"],str) and item["name"] and not Path(item["name"]).is_absolute() and
        all(part not in ("",".","..") for part in item["name"].split("/")) and
        all(c not in item["name"] for c in "\\:") for item in outputs),"invalid export selection")
    require(outputs,len({item["name"] for item in outputs})==len(outputs),"duplicate export selection")
    out_dir=Path(out_dir).resolve(); out_dir.mkdir(parents=True,exist_ok=True)
    directory=Path(tempfile.mkdtemp(prefix="export-authored-",dir=out_dir))
    report={"schema":"ds1edit.export-results/1","scope":"finite authored PNG/APNG producer and independent decoding",
        "original_game_qualified":False,"profile_digest":canonical_digest(profile),
        "driver_sha256":file_digest(Path(__file__)),"cases":[{"id":item["name"],"status":"unavailable"} for item in outputs],
        "negative_controls":[]}
    try:
        identity=probe_identity(probe,directory/"build",SOURCE_MANIFEST); report["provenance"]=identity
        child=subprocess.run([str(Path(probe).resolve()),"emit",str(directory/"output")],cwd=directory,
            shell=False,capture_output=True,timeout=30)
        (directory/"stdout.txt").write_bytes(child.stdout); (directory/"stderr.txt").write_bytes(child.stderr)
        require(child,child.returncode==0,f"export producer exited {child.returncode}")
        for case,expected in zip(report["cases"],outputs):
            try:
                case["observation"]=verify_export(directory/"output"/expected["name"],expected["frames"],expected["delays"])
                case["status"]="pass"
            except (ValueError,OSError,KeyError,TypeError) as error:
                case.update(status="mismatch",error=str(error))
        # A real incomplete product file must be detected; a crashing/missing
        # producer is not a successful detector control.
        negative=subprocess.run([str(Path(probe).resolve()),"emit-underfill",str(directory/"underfill")],
            cwd=directory,shell=False,capture_output=True,timeout=30)
        (directory/"underfill-stdout.txt").write_bytes(negative.stdout)
        (directory/"underfill-stderr.txt").write_bytes(negative.stderr)
        partial=directory/"underfill"/"animation.png"
        require(negative,negative.returncode==1 and partial.is_file() and partial.stat().st_size>8,
                "underfill control did not produce the expected failed partial file")
        multi=next(item for item in outputs if item["name"]=="animation.png")
        try:
            verify_export(partial,multi["frames"],multi["delays"])
        except ValueError:
            report["negative_controls"].append({"id":"underfilled-native-animation","status":"pass"})
        else: raise ValueError("independent decoder accepted underfilled native animation")
        require(identity,source_digest(SOURCE_MANIFEST)==identity["source_digest"] and
                file_digest(Path(probe))==identity["executable_sha256"] and
                file_digest(Path(__file__))==report["driver_sha256"],"export source/executable/driver changed")
    except (ValueError,OSError,KeyError,TypeError,subprocess.SubprocessError) as error:
        report["error"]=str(error)
    report["authored_ready"]="error" not in report and all(c["status"]=="pass" for c in report["cases"])
    (directory/"results.json").write_text(json.dumps(report,indent=2)+"\n",encoding="utf-8")
    return report,directory


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--profile",required=True,type=Path); parser.add_argument("--probe",required=True,type=Path)
    parser.add_argument("--out-dir",required=True,type=Path); args=parser.parse_args()
    report,directory=run_authored(read_json(args.profile),args.probe,args.out_dir)
    print(json.dumps({"authored_ready":report["authored_ready"],"original_game_qualified":False,
        "cases":report["cases"],"results":str(directory/"results.json")}))
    return 0 if report["authored_ready"] else 1


if __name__=="__main__": raise SystemExit(main())
