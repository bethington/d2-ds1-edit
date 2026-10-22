"""Author small DS1s; expected states come from declared values, never the editor."""
import argparse
import json
from pathlib import Path
import struct

VERSIONS = (2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18)
FILES = [r"data\global\tiles\authored.dt1", "authored note"]
OLD_ORIENTATIONS = (0, 1, 2, 1, 2, 3, 3, 5, 5, 6, 6, 7, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 20)


def properties(kind, layer, cell):
    offset = {"wall": 0, "floor": 40, "shadow": 80}[kind]
    return [1, 10 + offset + 17 * layer + cell, 32 + offset + layer, 64 + cell]


def make_fixture(version, with_objects=True, short_group=False):
    if version not in VERSIONS or (short_group and version != 12):
        raise ValueError("unsupported authored fixture layout")
    data, offsets = bytearray(), {}
    def word(value):
        data.extend(struct.pack("<i", value))
    word(version); word(2); word(1)
    if version >= 8:
        word(2)
    tag_type = 2 if version >= 10 else 0
    if version >= 10:
        word(tag_type)
    files = FILES[:] if version >= 3 else []
    if version >= 3:
        word(len(files))
        for name in files:
            data.extend(name.encode("ascii") + b"\0")
    if 9 <= version <= 13:
        word(0x11223344); word(0x22334455)
    walls = 1 if version < 4 else 2
    floors = 2 if version >= 16 else 1
    tags = 1 if version < 4 or tag_type else 0
    if version >= 4:
        word(walls)
        if version >= 16:
            word(floors)
    offsets["tiles"] = len(data)
    streams = ([('wall', 0), ('floor', 0), ('orientation', 0), ('tag', 0), ('shadow', 0)]
        if version < 4 else [(kind, layer) for layer in range(walls) for kind in ('wall', 'orientation')]
        + [('floor', layer) for layer in range(floors)] + [('shadow', 0)] + ([('tag', 0)] if tags else []))
    for kind, layer in streams:
        for cell in range(6):
            if kind == "orientation":
                data.extend(bytes((cell + 1 + layer, 0x45, 0x56, 0x67)))
            elif kind == "tag":
                word(0x34560000 + cell)
            else:
                data.extend(properties(kind, layer, cell))
    offsets["tiles_end"] = len(data)
    assert offsets["tiles_end"] - offsets["tiles"] == 6 * 4 * len(streams)
    offsets["objects"] = len(data)
    word(1 if with_objects else 0)
    objects = []
    if with_objects:
        for value in (1, 23, 4, 5):
            word(value)
        flags = 0x12345678 if version > 5 else 0
        if version > 5:
            word(flags)
        objects = [{"type": 1, "id": 23, "x": 4, "y": 5, "flags": flags}]
    groups = []
    offsets["groups"] = len(data)
    if version >= 12 and tag_type:
        if version >= 18:
            word(0x13579)
        word(1)
        word(1)
        if short_group:
            groups = [[1, 0, 0, 0, 0]]
        else:
            for value in (0, 2, 1):
                word(value)
            unknown = 0x23456789 if version >= 13 else 0
            if version >= 13:
                word(unknown)
            groups = [[1, 0, 2, 1, unknown]]
    paths = []
    offsets["paths"] = len(data)
    if version >= 14:
        word(1 if with_objects else 0)
        if with_objects:
            word(2); word(4); word(5)
            for x, y, action in ((6, 7, 7), (8, 9, 8)):
                word(x); word(y)
                if version >= 15:
                    word(action)
            paths = [{"object_index": 0, "points": [[6, 7, 7 if version >= 15 else 1],
                                                     [8, 9, 8 if version >= 15 else 1]]}]
    offsets["end"] = len(data)
    wall_values = []
    for cell in range(6):
        for layer in range(walls):
            orientation = cell + 1 + layer
            if version < 7:
                orientation = OLD_ORIENTATIONS[orientation]
            wall_values.append(properties("wall", layer, cell) + [orientation])
    expected = {"schema": "ds1edit.map/1", "version": version, "width": 3, "height": 2,
        "act": 3 if version >= 8 else 1, "tag_type": tag_type, "files": files,
        "layer_counts": {"wall": walls, "floor": floors, "shadow": 1, "tag": tags},
        "walls": wall_values,
        "floors": [properties("floor", layer, cell) for cell in range(6) for layer in range(floors)],
        "shadows": [properties("shadow", 0, cell) for cell in range(6)],
        "tags": [0x34560000 + cell for cell in range(6)] if tags else [],
        "objects": objects, "groups": groups, "paths": paths}
    return {"data": bytes(data), "expected": expected, "offsets": offsets}


def write_fixtures(out_dir):
    out_dir = Path(out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)
    cases = [(f"v{v:02d}", make_fixture(v)) for v in VERSIONS]
    cases += [("v18-empty", make_fixture(18, with_objects=False)),
              ("v12-short-group-tail", make_fixture(12, short_group=True))]
    for name, fixture in cases:
        (out_dir / (name + ".ds1")).write_bytes(fixture["data"])
        (out_dir / (name + ".json")).write_text(json.dumps(fixture["expected"], indent=2) + "\n", encoding="utf-8")
    return len(cases)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out-dir", required=True, type=Path)
    args = parser.parse_args()
    print(f"Wrote {write_fixtures(args.out_dir)} authored DS1 cases")
