"""Decoder and lookup comparisons with the original: inputs, contracts, replay.

``decoders-113c`` compares the DC6/DCC decoders with the pixels the game's own
code draws; ``visual-values-113c`` compares the AnimData and tile lookups with
the game's own answers. Everything here is portable: it needs no game and no
fleet. ``original_capture.py`` asks the game and writes the recordings.

    python -m scripts.equivalence.original_cases write-inputs
    python -m scripts.equivalence.original_cases check-inputs
    python -m scripts.equivalence.original_cases rehearse --id ID --probe EXE --work DIR

``rehearse`` replays the *authored* answers against the editor's probe. It
shows the comparison works before (and without) a recording. It is no evidence
about the game, and writes no gate case.

Standard library only.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import struct
import subprocess
import sys
from pathlib import Path

if __package__ in (None, ""):  # pragma: no cover
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from scripts.equivalence import contracts as C  # noqa: E402
from scripts.equivalence import decoder_cases as DC  # noqa: E402
from scripts.equivalence import visual_values as VV  # noqa: E402
from scripts.winproc import no_window as _no_window  # noqa: E402

REPO = Path(__file__).resolve().parents[2]
EQ = REPO / "test" / "equivalence"
DECODERS, LOOKUPS = "decoders-113c", "visual-values-113c"
INPUTS_SCHEMA = "ds1edit.original-inputs/1"
PROBE_TIMEOUT_S = 60

# ---------------------------------------------------------------------------
# What is called in the game. Addresses are RVAs in the identified 1.13c files;
# ``length`` is the function's size, so its live bytes can be hashed.
# ---------------------------------------------------------------------------

DECODER_RECIPE = {
    "kind": "d2cmp-sprites/1",
    "functions": {
        "dcc_decode": {"module": "D2CMP.dll", "rva": "0x140a0", "length": 3585},
        "draw_frame": {"module": "D2CMP.dll", "rva": "0x11780", "length": 259},
    },
    "calling": {
        "dcc_decode": "eax = int *total, ecx = sprite record, edx = the direction's bytes; "
                      "stack: pool, byte count, frame offsets out, first direction, direction "
                      "count, name; callee pops 0x18; eax = block of decoded frames",
        "draw_frame": "stdcall, 13 stack arguments (0x34): context, x, y, left, right, target, "
                      "target height, pitch, palette, blend, first row, row count, translation",
    },
    "sprite_record": "0xC0 bytes: byte 0 = 2, +4 version, +8 tag, +0x14 directions, +0x18 "
                     "frames per direction, +0x1C direction offsets then the file size, +0xA0 "
                     "name",
    "frame_record": "0x20 header (flags, width, height, x, y, 0, 0, length) and DC6 scanlines; "
                    "the next record starts 3 bytes after them",
    "globals": {"pool": "0x67240", "draw_table": "0x1d5c0", "draw_table_entry": "0x10270",
                "free": "0x8da8", "free_file_name": "0x2007c"},
    "drawing": "each decoded frame is drawn by the game on a cleared buffer, without palette, "
               "blending or translation, so the buffer holds palette indices",
    "timeout_ms": 10000,
}
LOOKUP_RECIPE = {
    "kind": "d2common-lookups/1",
    "functions": {
        "animdata": {"module": "D2Common.dll", "rva": "0x41ef0", "length": 127},
        "animdata_find": {"module": "D2Common.dll", "rva": "0x41dd0", "length": 114},
        "tile": {"module": "D2Common.dll", "rva": "0x68b90", "length": 309},
        "tile_find": {"module": "D2CMP.dll", "rva": "0x153a0", "length": 148},
    },
    "calling": {
        "animdata": "stdcall(name, int *frames, int *speed, int *lead); eax = found",
        "tile": "fastcall(ecx = context, edx = cell), stack: orientation; eax = tile",
    },
    "animdata_table": "dword, 256 bucket pointers (count, 160-byte records), default record; "
                      "the game's pointer is swapped for ours during the calls and put back",
    "tile_context": "+0x14 random seed, +0x68 list of tile tables",
    "tile_table": "128 chains of {main, sub, orientation, tiles, next}, bucket = "
                  "((sub * 2 - orientation + main) & 0xFF) % 128",
    "globals": {"animdata_pointer": "0xa0b4c", "tile_find_import": "0x9306"},
    "timeout_ms": 5000,
}

# ---------------------------------------------------------------------------
# Authored inputs: sprites
# ---------------------------------------------------------------------------

#: Broken on purpose (a copy run past the right edge). The game has no such
#: check and draws over the neighbouring pixels, so there is nothing to match.
SKIPPED_SPRITES = ("dc6.clip_and_zero_copy",)
MARGIN = 2


def decoder_inputs() -> dict:
    vectors, answers = [], {}
    for case in DC.build_cases():
        if case["id"] in SKIPPED_SPRITES:
            continue
        for fr in case["expected"]:
            vid = "%s/d%d/f%d" % (case["id"], fr.direction, fr.frame)
            # The frame with a blank edge, in sprite space: a picture that is
            # one pixel off still fits, and lands somewhere else in it.
            region = [fr.origin_x - MARGIN, fr.origin_y - MARGIN,
                      fr.width + 2 * MARGIN, fr.height + 2 * MARGIN]
            vectors.append({"id": vid, "input": {
                "file": case["file"], "kind": case["kind"],
                "sha256": hashlib.sha256(case["bytes"]).hexdigest(),
                "direction": fr.direction, "frame": fr.frame, "region": region}})
            answers[vid] = {"pixels": place(region, fr.meta(), fr.pixels).hex()}
    return _inputs(vectors, {}), answers


def place(region, frame: dict, pixels: bytes) -> bytes:
    """*frame*'s pixels on the *region* of sprite space, 0 elsewhere."""
    x0, y0, w, h = region
    out = bytearray(w * h)
    for y in range(frame["height"]):
        for x in range(frame["width"]):
            v = pixels[y * frame["stride"] + x]
            cx, cy = frame["origin_x"] + x - x0, frame["origin_y"] + y - y0
            if v and not (0 <= cx < w and 0 <= cy < h):
                raise ReplayFailure("a pixel at (%d, %d) is outside the compared region"
                                    % (cx + x0, cy + y0))
            if v:
                out[cy * w + cx] = v
    return bytes(out)


# ---------------------------------------------------------------------------
# Authored inputs: AnimData names and tile cells
# ---------------------------------------------------------------------------

ANIMDATA_RECORDS = VV.ANIMDATA_RECORDS + [
    ("AMTNHTH", 99, 99, 0),         # a second one of that name: the first wins
    ("B1TNA2HS", 6, 200, 0),        # eight characters, digits
    ("SKa1HTH", 5, 100, 0),         # stored in lower case: no query reaches it
    ("SKA1HTH", 7, 300, 0),
]
ANIMDATA_QUERIES = [
    "AMTNHTH", "amtnhth", "AmTnHtH", "AMNTHTH", "TNMAHTH", "NUZZHTH", "OBOPHTH", "obophth",
    "B1TNA2HS", "b1tna2hs", "SKA1HTH", "ska1hth", "SKa1HTH",
    # not there: other names of a filled bucket, a prefix, an empty bucket
    "HTHAMTN", "AMTNHT", "AMTNHTHH", "ZZZZZZZ", "A", "",
]
ALL_MAINS, ALL_SUBS = range(64), range(256)
SOME_MAINS, SOME_SUBS = (0, 1, 15, 16, 47, 63), (0, 1, 63, 64, 127, 128, 255)
#: layer, orientation, cell byte 0
LAYERS = [("floor", 0, 0x80), ("shadow", 13, 0x80)] + [
    ("wall", o, 0x81) for o in (1, 2, 3, 5, 8, 15, 16)]
#: The tile the game falls back on when a cell names none it knows.
FALLBACK = (10, 0, 0)
NO_TILE = -1


def cell(prop1: int, main: int, sub: int) -> int:
    return prop1 | (sub << 8) | ((main & 0x0F) << 20) | ((main >> 4) << 24)


def animdata_bytes() -> bytes:
    return VV.build_animdata(ANIMDATA_RECORDS)


def tile_keys(orientation: int) -> list:
    """The (main, sub) keys the authored tables hold for *orientation*."""
    if orientation in (0, 13):
        keys = {(m, s) for m in ALL_MAINS for s in SOME_SUBS}
        keys |= {(m, s) for m in SOME_MAINS for s in ALL_SUBS}
    else:
        keys = {(m, s) for m in ALL_MAINS for s in (0, 255)}
        keys |= {(m, s) for m in (0, 63) for s in range(0, 256, 17)}
    return sorted(keys)


def tile_table() -> list:
    """(orientation, main, sub) of every authored tile; a tile's place is its number."""
    return [FALLBACK] + [(o, m, s) for _, o, _ in LAYERS for m, s in tile_keys(o)]


def lookup_inputs():
    table = animdata_bytes()
    vectors, answers = [], {}
    for i, name in enumerate(ANIMDATA_QUERIES):
        vid = "animdata/%02d-%s" % (i, name or "empty")
        got = VV.animdata_lookup(table, name)
        vectors.append({"id": vid, "input": {"query": "animdata", "name": name}})
        answers[vid] = {"answer": {"found": got is not None, "frames": got[0] if got else 0,
                                   "speed": got[1] if got else 0}}

    number = {k: i for i, k in enumerate(tile_table())}

    def tiles(vid, layer, orientation, cells):
        for n in range(0, len(cells), 256):
            part = cells[n:n + 256]
            pid = "tiles/%s-%d/%s/%d" % (layer, orientation, vid, n // 256)
            vectors.append({"id": pid, "input": {
                "query": "tiles", "layer": layer, "orientation": orientation,
                "cells": struct.pack("<%dI" % len(part), *part).hex()}})
            answers[pid] = {"answer": [
                number.get((orientation,) + VV.tile_key(*struct.pack("<I", c)), NO_TILE)
                for c in part]}

    for layer, o, p1 in LAYERS:
        keys = tile_keys(o)
        tiles("keys", layer, o, [cell(p1, m, s) for m, s in keys])
        # bits that are not part of the key, one at a time (byte 0's top bit
        # stays: without it the editor's cell holds no tile)
        spare = [*range(7), *range(16, 20), *range(26, 32)]
        tiles("other-bits", layer, o, [cell(p1, m, s) ^ (1 << b) for m in (0, 31, 63)
                                       for s in (0, 255) for b in spare])
        absent = [(m, s) for m in (2, 33, 62) for s in (2, 100, 254) if (m, s) not in keys]
        tiles("absent", layer, o, [cell(p1, m, s) for m, s in absent])
    return _inputs(vectors, {
        "animdata": table.hex(),
        "tiles": b"".join(struct.pack("<3i", *t) for t in tile_table()).hex()}), answers


def _inputs(vectors, tables) -> dict:
    return C.seal({"schema": INPUTS_SCHEMA, "generator": "scripts.equivalence.original_cases/1",
                   "tables": tables, "vectors": vectors})


# ---------------------------------------------------------------------------
# The two comparisons
# ---------------------------------------------------------------------------

class Spec:
    """Everything that differs between the two comparisons."""

    def __init__(self, cid, slug, kind, probe, recipe, primary, build, behavior, outputs,
                 domain, axes, limitations):
        self.id, self.kind, self.probe = cid, kind, probe
        self.recipe, self.primary, self._build = recipe, primary, build
        self.behavior, self.outputs, self.domain = behavior, outputs, domain
        self.axes, self.limitations = axes, limitations
        self.ctest = "equivalence_%s_replay" % slug.replace("-", "_")
        self.inputs_rel = "test/equivalence/fixtures/%s-inputs.json" % slug
        # ``<id>.json`` is taken by the portable contract of the same name
        self.contract_path = EQ / "contracts" / ("%s-original.json" % slug)
        self.capture_path = EQ / "fixtures" / ("%s-capture.json" % slug)

    def inputs(self) -> dict:
        return self._build()[0]

    def authored_answers(self) -> dict:
        return self._build()[1]

    def recorded(self) -> bool:
        return self.contract_path.is_file() and self.capture_path.is_file()


def _axis(coverage, note, required=True):
    return {"coverage": coverage, "required": required, "note": note}


SPECS = {s.id: s for s in (
    Spec(DECODERS, "decoders", "sprite-pixels", "test_visual_reference_probe",
         DECODER_RECIPE, "dcc_decode", decoder_inputs,
         "The picture of every DC6 and DCC frame, pixel for pixel and at its place: editor "
         "dc6_decode_indices/dcc_decode_indices vs D2CMP.dll 1.13c decoding and drawing it",
         [{"name": "pixels", "type": "bytes"}],
         "authored DC6 and DCC files, every direction and frame; no file of the game",
         {"dcc_streams": _axis("sampled", "compression flags 0, 1, 2 and 3; repeated, changed, "
                                          "raw and cleared cells"),
          "dcc_cell_layout": _axis("sampled", "unaligned boxes; a leftover pixel joins its "
                                              "neighbour"),
          "dcc_empty_frames": _axis("sampled", "first and middle frame, zero width"),
          "dc6_scanlines": _axis("sampled", "copies, skips, rows that end early, empty rows"),
          "frame_position": _axis("sampled", "signed offsets, compared in sprite space"),
          "directions": _axis("exhaustive", "every direction of every authored file"),
          "dt1": _axis("unknown", "the tile decoder is not compared here", False)},
         ["Authored files only. That the editor reads every file of the game is the corpus "
          "lane's claim.",
          "The DT1 tile decoder is not compared with the game.",
          "Frames stored bottom-up (DCC) or flipped (DC6), and a literal colour 0 in a DC6 "
          "row, are not compared.",
          "Malformed files are not compared: the game does not check them.",
          "A one-cell DCC frame right after an empty first frame is not compared: the game "
          "loses it."]),
    Spec(LOOKUPS, "visual-values", "table-lookups", "test_lookup_reference_probe",
         LOOKUP_RECIPE, "tile", lookup_inputs,
         "Which tile a map cell shows and how fast an animation runs: editor "
         "fprop/sprop/wprop_2_block and animdata_get_cof_info_quiet vs D2Common.dll 1.13c",
         [{"name": "answer", "type": "json"}],
         "authored tile tables, map cells and one AnimData table",
         {"tile_main_index": _axis("exhaustive", "all 64 for every layer"),
          "tile_sub_index": _axis("exhaustive", "all 256 for floors and shadows"),
          "tile_other_bits": _axis("exhaustive", "every other bit but bit 7, one at a time"),
          "tile_orientation": _axis("sampled", "floors, shadows and seven wall orientations"),
          "tile_missing": _axis("sampled", "cells whose tile is in no table"),
          "animdata_names": _axis("sampled", "case, shared buckets, prefixes, duplicates, "
                                             "eight characters, no match"),
          "shadow_level": _axis("unknown", "the light level a shadow is drawn at", False)},
         ["Only which tile is found is compared. For a cell without one the game shows "
          "tile 10/0/0 and the editor marks the cell; both count as 'no tile'.",
          "One tile for each key: the game's random choice between variants is not compared.",
          "The tables are authored in memory; how the game builds them from DT1 files and "
          "AnimData.d2 is not compared.",
          "How dark a shadow is drawn (SHADOW_LEVEL_FROM_SHADE) is not compared. Palette "
          "colours have their own contract, palette-nearest-113c."]),
)}


def function_hashes(contract: dict) -> dict:
    return {k: f["sha256"] for k, f in contract["reference"]["abi_recipe"]["functions"].items()}


def build_contract(spec: Spec, baseline: dict, hashes: dict) -> dict:
    """The contract for functions whose bytes hash to *hashes* (name -> sha256)."""
    C.validate_baseline(baseline)
    inputs = spec.inputs()
    recipe = json.loads(json.dumps(spec.recipe))
    for name, f in recipe["functions"].items():
        f["sha256"] = hashes[name]
    main = recipe["functions"][spec.primary]
    return C.validate_contract(C.seal({
        "schema": C.CONTRACT_SCHEMA, "id": spec.id, "kind": spec.kind,
        "behavior": spec.behavior, "baseline_digest": baseline["digest"],
        "reference": {"module": main["module"], "rva": main["rva"],
                      "function_bytes_sha256": main["sha256"],
                      "abi_recipe_digest": C.payload_sha256(recipe), "abi_recipe": recipe},
        "inputs": {"path": spec.inputs_rel, "digest": inputs["digest"]},
        "domain": {"description": "%d inputs: %s" % (len(inputs["vectors"]), spec.domain),
                   "axes": spec.axes},
        "outputs": spec.outputs, "normalizations": [], "limitations": spec.limitations,
        "required": True, "success_outcome": "pass"}))


def load_inputs(contract: dict, root: Path = REPO) -> dict:
    ref = contract.get("inputs") or {}
    rel = Path(ref.get("path", ""))
    if not rel.parts or rel.is_absolute() or ".." in rel.parts:
        raise C.ValidationError("contract input path must be repository-relative")
    inp = C.load_json_object(Path(root) / rel)
    if inp.get("schema") != INPUTS_SCHEMA:
        raise C.ValidationError("input fixture has schema %r" % inp.get("schema"))
    if C.canonical_digest(inp) != inp.get("digest") or inp["digest"] != ref.get("digest"):
        raise C.ValidationError("input fixture digest does not match the contract")
    return inp


# ---------------------------------------------------------------------------
# Asking the editor
# ---------------------------------------------------------------------------

class ReplayFailure(Exception):
    """The editor's probe gave no usable answer."""


def _probe(cmd, what):
    try:
        r = subprocess.run([str(c) for c in cmd], capture_output=True,
                           timeout=PROBE_TIMEOUT_S, **_no_window())
    except OSError as exc:
        raise ReplayFailure("probe cannot be started: %s" % exc)
    except subprocess.TimeoutExpired:
        raise ReplayFailure("probe timed out on %s" % what)
    if r.returncode != 0:
        raise ReplayFailure("probe exited %d on %s: %s" % (
            r.returncode, what, r.stderr.decode("utf-8", "replace")[:200]))


def editor_sprites(inputs: dict, probe_cmd, work: Path, root: Path) -> dict:
    out, decoded = {}, {}
    for v in inputs["vectors"]:
        i = v["input"]
        if i["file"] not in decoded:
            path = Path(root) / "test/equivalence/fixtures/decoders" / i["file"]
            if hashlib.sha256(path.read_bytes()).hexdigest() != i["sha256"]:
                raise C.ValidationError("%s is not the file the inputs name" % i["file"])
            to = Path(work) / Path(i["file"]).stem
            to.mkdir(parents=True, exist_ok=True)
            _probe([*probe_cmd, "decode", "--kind", i["kind"], "--input", path,
                    "--direction", DC.ALL_DIRECTIONS, "--out-dir", to], i["file"])
            try:
                doc = DC.read_probe_output(to)
            except (OSError, ValueError, KeyError) as exc:
                raise ReplayFailure("probe output unreadable: %s" % exc)
            decoded[i["file"]] = {(f["direction"], f["frame"]): f for f in doc["frames"]}
        f = decoded[i["file"]].get((i["direction"], i["frame"]))
        if f is None:
            raise ReplayFailure("probe returned no frame for %s" % v["id"])
        try:
            out[v["id"]] = {"pixels": place(i["region"], f, f["pixels"]).hex()}
        except ReplayFailure:       # drawn outside the region: a wrong answer, not a broken probe
            out[v["id"]] = {"pixels": ""}
    return out


def editor_lookups(inputs: dict, probe_cmd, work: Path, root: Path) -> dict:
    del root
    work = Path(work)
    work.mkdir(parents=True, exist_ok=True)

    def ask(what, table, queries):
        t, q, o = work / (what + "-table.bin"), work / (what + "-queries.bin"), \
            work / (what + "-out.json")
        t.write_bytes(table)
        q.write_bytes(queries)
        o.unlink(missing_ok=True)
        _probe([*probe_cmd, what, "--table", t, "--queries", q, "--out", o], what)
        try:
            return json.loads(o.read_text("utf-8"))["answers"]
        except (OSError, ValueError, KeyError) as exc:
            raise ReplayFailure("probe output unreadable: %s" % exc)

    out = {}
    names = [v for v in inputs["vectors"] if v["input"]["query"] == "animdata"]
    got = ask("animdata", bytes.fromhex(inputs["tables"]["animdata"]),
              b"".join(v["input"]["name"].encode("ascii").ljust(16, b"\0") for v in names))
    if len(got) != len(names):
        raise ReplayFailure("probe answered %d of %d names" % (len(got), len(names)))
    for v, (found, frames, speed) in zip(names, got):
        out[v["id"]] = {"answer": {"found": bool(found), "frames": frames, "speed": speed}}

    maps = [v for v in inputs["vectors"] if v["input"]["query"] == "tiles"]
    layers = {"floor": 0, "shadow": 1, "wall": 2}
    queries, sizes = bytearray(), []
    for v in maps:
        cells = bytes.fromhex(v["input"]["cells"])
        sizes.append(len(cells) // 4)
        for n in range(0, len(cells), 4):
            queries += cells[n:n + 4]
            queries += bytes((layers[v["input"]["layer"]], v["input"]["orientation"], 0, 0))
    got = ask("tiles", bytes.fromhex(inputs["tables"]["tiles"]), bytes(queries))
    if len(got) != sum(sizes):
        raise ReplayFailure("probe answered %d of %d cells" % (len(got), sum(sizes)))
    at = 0
    for v, n in zip(maps, sizes):
        out[v["id"]] = {"answer": got[at:at + n]}
        at += n
    return out


EDITOR = {DECODERS: editor_sprites, LOOKUPS: editor_lookups}


def replay_vectors(contract, capture, probe_cmd, out_dir: Path, inputs_root: Path) -> list:
    """The editor's answers to the inputs of *capture*, in its order."""
    inputs = load_inputs(contract, inputs_root)
    want = {v["id"]: v["input"] for v in inputs["vectors"]}
    if {v["id"]: v["input"] for v in capture["vectors"]} != want:
        raise C.ValidationError("capture does not cover exactly the contract's inputs")
    got = EDITOR[contract["id"]](inputs, probe_cmd, Path(out_dir) / "probe", Path(inputs_root))
    return [{"id": v["id"], "output": got[v["id"]]} for v in capture["vectors"]]


# ---------------------------------------------------------------------------
# CLI
# ---------------------------------------------------------------------------

def _text(obj) -> str:
    return json.dumps(obj, indent=1, sort_keys=True) + "\n"


def check_inputs() -> list:
    bad = []
    for s in SPECS.values():
        path = REPO / s.inputs_rel
        if not path.is_file() or path.read_text("utf-8") != _text(s.inputs()):
            bad.append("%s differs from the generator" % s.inputs_rel)
    return bad


def rehearse(spec: Spec, probe_cmd, work: Path) -> list:
    """Vectors the editor answers otherwise than the authored expectation."""
    want = spec.authored_answers()
    got = EDITOR[spec.id](spec.inputs(), probe_cmd, Path(work), REPO)
    return sorted(k for k in set(want) | set(got) if want.get(k) != got.get(k))


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(prog="python -m scripts.equivalence.original_cases",
                                 description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("write-inputs")
    sub.add_parser("check-inputs")
    p = sub.add_parser("rehearse")
    p.add_argument("--id", required=True, choices=sorted(SPECS))
    p.add_argument("--probe", required=True, type=Path)
    p.add_argument("--work", required=True, type=Path)
    a = ap.parse_args(argv)
    if a.cmd == "write-inputs":
        for s in SPECS.values():
            (REPO / s.inputs_rel).write_text(_text(s.inputs()), encoding="utf-8", newline="\n")
            print("wrote %s" % s.inputs_rel)
        return 0
    if a.cmd == "check-inputs":
        bad = check_inputs()
        print("\n".join(bad) or "inputs match the generator")
        return 1 if bad else 0
    try:
        bad = rehearse(SPECS[a.id], [a.probe], a.work)
    except (ReplayFailure, C.ValidationError, OSError) as exc:
        print("rehearsal failed: %s" % exc, file=sys.stderr)
        return 2
    for vid in bad[:10]:
        print("differs from the authored answer: %s" % vid)
    print("%s: %d inputs, %d differ (authored answers, not the game's)"
          % (a.id, len(SPECS[a.id].inputs()["vectors"]), len(bad)))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
