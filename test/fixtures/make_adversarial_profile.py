"""Authored safety inputs and finite campaign selection; no game data."""
import hashlib
import json
from pathlib import Path

ROOT=Path(__file__).resolve().parents[2]


def cof_fixture():
    return bytes((1,2,2,20))+bytes(24)+bytes((0,0,0,0,0))+b"HTH "+bytes(2)+bytes(4)


def profile():
    selections=[("ds1-v18","ds1","test/fixtures/ds1/v18.ds1","test/fixtures/ds1/v18.json"),
        ("ds1-compatible-short-group","ds1","test/fixtures/ds1/v12-short-group-tail.ds1","test/fixtures/ds1/v12-short-group-tail.json"),
        ("dt1-variants","dt1","test/fixtures/visual/dt1-variants.dt1","dt1-variants"),
        ("dcc-moving","dcc","test/fixtures/visual/dcc-moving-equal.dcc","dcc-moving-equal"),
        ("dcc-raw","dcc","test/fixtures/visual/dcc-raw-pixels.dcc","dcc-raw-pixels"),
        ("dc6-multi","dc6","test/fixtures/visual/dc6-multi.dc6","dc6-multi-direction-0"),
        ("cof","cof","test/equivalence/fixtures/cof-adversarial.bin",None),
        ("animdata","animdata","test/equivalence/fixtures/animdata-authored.bin",None)]
    fixtures=[]
    for name,kind,path,expected in selections:
        item={"id":name,"kind":kind,"input":path,"sha256":hashlib.sha256((ROOT/path).read_bytes()).hexdigest()}
        if kind=="ds1": item["expected_path"]=expected
        elif kind in ("dt1","dcc","dc6"):
            item.update(expected_path="test/fixtures/visual/authored-cases.json",expected_case=expected)
        elif kind=="cof": item["expected"]={"schema":"ds1edit.data-parse/1","kind":kind,"layers":1,"frames":2,"directions":2,"priority_len":4}
        else: item["expected"]={"schema":"ds1edit.data-parse/1","kind":kind,"buckets":256,"records":3}
        fixtures.append(item)
    return {"schema":"ds1edit.adversarial/1","seed":113,"timeout_s":10,"max_payload":1048576,"case_budget":None,"fixtures":fixtures}


if __name__=="__main__":
    (ROOT/"test/equivalence/fixtures/cof-adversarial.bin").write_bytes(cof_fixture())
    (ROOT/"test/equivalence/profiles/adversarial-core.json").write_text(json.dumps(profile(),indent=2)+"\n",encoding="utf-8")
