"""Authored replay inputs and declarative pixel expectations, no game assets."""
import json
from pathlib import Path
import struct
from make_dcc_fixtures import make_fixture


def frame(width,height,x,y,index,direction,pixels,mask,flags=0,dt1=None):
    result={"width":width,"height":height,"stride":width,"origin_x":x,"origin_y":y,
        "frame":index,"direction":direction,"source_flags":flags,"pixels_len":width*height,
        "pixels_hex":bytes(pixels).hex(),"write_mask_hex":None if mask is None else bytes(mask).hex()}
    assert len(pixels)==width*height and (mask is None or len(mask)==len(pixels))
    if dt1 is not None: result["dt1"]=dt1
    return result


def envelope(kind,frames):
    return {"schema":"ds1edit.index-frames/1","kind":kind,"rows":"top-down",
        "transparency":"index-0","origin_space":"subtile coordinates before bitmap y adjustment" if
        kind=="dt1" else "source frame coordinates","frames":frames}


def dc6_fixture():
    streams=[bytes([1,11,0x81,2,12,13,0x80,0x81,1,21,0x80]),bytes([0,2,31,0,0x80]),
        bytes([2,41,42,0x80,2,51,52,0x80]),bytes([1,61,0x80])]
    # width,height,x,y are on-disk values. Row bytes are explicitly bottom-up.
    headers=[(4,2,-3,-5),(2,1,1,2),(2,2,4,6),(1,1,-1,0)]
    data=bytearray(struct.pack("<6I",6,1,0,0,2,2)+bytes(16))
    for index,(stream,(width,height,x,y)) in enumerate(zip(streams,headers)):
        struct.pack_into("<I",data,24+index*4,len(data))
        data.extend(struct.pack("<IIIiiIII",int(index==2),width,height,x,y,0,0,len(stream)))
        data.extend(stream); data.extend(bytes([0xee,0xcd,0x91]))
    expected=[
        frame(4,2,-3,-6,0,0,[0,21,0,0,11,0,12,13],[0,1,0,0,1,0,1,1]),
        frame(2,1,1,2,1,0,[31,0],[1,1]),
        frame(2,2,4,5,0,1,[51,52,41,42],[1]*4,flags=1),
        frame(1,1,-1,0,1,1,[61],[1])]
    return bytes(data),expected


def dt1_fixture():
    data=bytearray(1392)
    def u32(offset,value): struct.pack_into("<I",data,offset,value&0xffffffff)
    def u16(offset,value): struct.pack_into("<H",data,offset,value)
    u32(0,7); u32(4,6); u32(268,3); u32(272,276)
    frames=[]
    for index in range(3):
        block,sub=276+96*index,564+276*index
        u16(block+4,65530); data[block+6]=17; data[block+7]=int(index==2)
        u32(block+8,-80); u32(block+12,32); u32(block+20,15 if index==1 else 0)
        u32(block+24,12); u32(block+28,34); u32(block+32,index+1)
        data[block+40]=1; data[block+64]=128
        u32(block+72,sub); u32(block+76,276); u32(block+80,1); u32(sub+16,20)
        u16(sub+8,1 if index==0 else 0x1001)
        pixels=[0]*(32*80)
        if index==0:
            u16(sub+10,256); data[sub+20:sub+276]=bytes([11])*256
            # Explicit independent diamond geometry, unrelated to decoded output.
            starts=[14,12,10,8,6,4,2,0,2,4,6,8,10,12,14]
            lengths=[4,8,12,16,20,24,28,32,28,24,20,16,12,8,4]
            for row,(start,length) in enumerate(zip(starts,lengths)):
                pixels[row*32+start:row*32+start+length]=[11]*length
        else:
            u16(sub+10,6); data[sub+20:sub+26]=bytes([1,2,11,22,0,0]); pixels[1:3]=[11,22]
        frames.append(frame(32,80,0,0,index,0,pixels,None,dt1={
            "orientation":15 if index==1 else 0,"main_index":12,"sub_index":34,
            "rarity":index+1,"animated":int(index==2),"roof_y":65530}))
    return bytes(data),frames


def build():
    files={}; cases=[]
    for name in ("dcc-flat-delta","dcc-raw-pixels","dcc-moving-equal"):
        data,declared=make_fixture(name); files[name+".dcc"]=data
        frames=[frame(f["width"],f["height"],f["origin_x"],f["origin_y"],index,0,
            f["pixels"],[1]*len(f["pixels"]),f["source_flags"]) for index,f in enumerate(declared["frames"])]
        cases.append({"id":name,"kind":"dcc","direction":0,"input":"test/fixtures/visual/"+name+".dcc",
            "expected":envelope("dcc",frames)})
    data,frames=dc6_fixture(); files["dc6-multi.dc6"]=data
    for direction in (0,1):
        cases.append({"id":f"dc6-multi-direction-{direction}","kind":"dc6","direction":direction,
            "input":"test/fixtures/visual/dc6-multi.dc6","expected":envelope("dc6",frames[direction*2:direction*2+2])})
    data,frames=dt1_fixture(); files["dt1-variants.dt1"]=data
    cases.append({"id":"dt1-variants","kind":"dt1","direction":0,"input":"test/fixtures/visual/dt1-variants.dt1",
        "expected":envelope("dt1",frames)})
    return files,{"schema":"ds1edit.decoder-authored/1","cases":cases}


if __name__=="__main__":
    folder=Path(__file__).resolve().parent/"visual"
    files,profile=build()
    for name,data in files.items(): (folder/name).write_bytes(data)
    (folder/"authored-cases.json").write_text(json.dumps(profile,indent=2)+"\n",encoding="utf-8")
