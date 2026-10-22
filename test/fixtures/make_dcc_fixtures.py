"""Small authored DCC streams; expected indices are declared, never decoded."""
import json
from pathlib import Path
import struct


class Bits:
    def __init__(self):
        self.values = []

    def put(self, value, width):
        assert 0 <= width <= 32
        assert width or value == 0
        self.values.extend((value >> bit) & 1 for bit in range(width))

    def append(self, other):
        self.values.extend(other.values)

    def data(self):
        result = bytearray((len(self.values) + 7) // 8)
        for bit, value in enumerate(self.values):
            result[bit // 8] |= value << (bit % 8)
        return bytes(result)


def make_fixture(kind):
    equal, masks, encoding, raw, codes = (Bits() for _ in range(5))
    if kind == "dcc-flat-delta":
        flags, palette = 2, [11, 22]
        headers = [(4, 4, -3, -5)] * 3
        expected = [[11]*16, [11]*16, [22]*16]
        equal.put(1,1); equal.put(0,1); masks.put(15,4)
        codes.put(0,4)  # first flat cell uses compact palette index0
        codes.put(1,4); codes.put(0,4)  # changed cell table [1,0,0,0]
        codes.put(0,16)  # select slot0 for every changed-cell pixel
    elif kind == "dcc-raw-pixels":
        flags, palette = 1, [0,11,22,33]
        headers = [(2,2,1,2)]
        expected = [[0,11,22,33]]
        encoding.put(1,1)
        for code in [1,2,3,3]: raw.put(code,8)
        for selector in [3,2,1,0]: codes.put(selector,2)
    elif kind == "dcc-moving-equal":
        flags, palette = 2, [0,11,22,33]
        headers = [(2,2,-2,0), (2,2,-1,0), (2,2,-2,0)]
        expected = [[11,0,22,33]] * 3
        equal.put(1,1); equal.put(1,1)
        for delta in [1,1,1,0]: codes.put(delta,4)
        for selector in [2,3,1,0]: codes.put(selector,2)
    else:
        raise ValueError("unknown authored DCC kind")
    direction = Bits()
    direction.put(213,32)  # uninterpreted size hint, not used by candidate parser
    direction.put(flags,2)
    for width_code in [0,3,3,3,3,0,0]: direction.put(width_code,4)
    for width, height, x, y in headers:
        for value in [width,height,x,y]: direction.put(value,4)
        direction.put(0,1)  # bottomUp flag
    if flags & 2: direction.put(len(equal.values),20)
    direction.put(len(masks.values),20)
    if flags & 1:
        direction.put(len(encoding.values),20); direction.put(len(raw.values),20)
    for index in range(256): direction.put(int(index in palette),1)
    for stream in [equal,masks,encoding,raw,codes]: direction.append(stream)
    prefix = struct.pack("<BBBIII", 0x74,6,1,len(headers),1,213) + struct.pack("<I",19)
    assert len(prefix) == 19
    frames = [{"width":w,"height":h,"origin_x":x,"origin_y":y-h+1,
               "source_flags":0,"pixels":pixels} for (w,h,x,y),pixels in zip(headers,expected)]
    assert all(len(f["pixels"]) == f["width"]*f["height"] for f in frames)
    return prefix+direction.data(), {"schema":"ds1edit.authored-frames/1", "kind":"dcc",
        "limitations":["Authored candidate-format vectors; size hints and original-game acceptance are unverified."],
        "frames":frames}


if __name__ == "__main__":
    root = Path(__file__).resolve().parent / "visual"
    root.mkdir(exist_ok=True)
    for kind in ["dcc-flat-delta","dcc-raw-pixels","dcc-moving-equal"]:
        data, expected = make_fixture(kind)
        (root / (kind+".dcc")).write_bytes(data)
        (root / (kind+".json")).write_text(json.dumps(expected,indent=2)+"\n",encoding="utf-8")
