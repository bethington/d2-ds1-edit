"""Record the original 1.13c game's answers for the decoder and lookup contracts.

Needs a d2-fleet checkout and a running, privileged lod-113c member that sits at
the title screen. The member's token is read from the D2FLEET_TOKEN variable;
it is never printed or stored.

    python -m scripts.equivalence.original_capture record \\
        --fleet-root PATH --host HOST --port PORT
        Asks the game for everything CI replays, and writes the recordings
        into this checkout. Commit them. Writes nothing unless all of it worked.

    python -m scripts.equivalence.original_capture capture --id ID \\
        --fleet-root PATH --host HOST --port PORT --out PATH
        One new capture under the committed contract, for the live lane.

The answers come only from the original's functions; nothing here calls the
editor. What is called, and how, is in ``original_cases.py`` (the recipes).

Exit 0 when written, 2 when refused or unavailable.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import struct
import sys
from pathlib import Path

if __package__ in (None, ""):  # pragma: no cover
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from scripts.equivalence import capture_palette as P  # noqa: E402
from scripts.equivalence import contracts as C  # noqa: E402
from scripts.equivalence import original_cases as O  # noqa: E402
from scripts.equivalence import visual_values as VV  # noqa: E402
from scripts.equivalence.fleet_adapter import (  # noqa: E402
    FleetReferenceSession, ReferenceRefused, ReferenceUnavailable)

TOKEN_ENV = P.TOKEN_ENV
BASELINE = O.EQ / "fixtures" / "palette-nearest-baseline.json"
PALETTE_CONTRACT = O.EQ / "contracts" / "palette-nearest-113c.json"
PALETTE_CAPTURE = O.EQ / "fixtures" / "palette-nearest-capture.json"
CHUNK = 2048            # bytes in one write: they travel in the query string
READ_CHUNK = 4096       # the route's limit
GUARD = 64
MAX_BLOCK = 1 << 20
SAFE_NAME = b"DS1EDIT"


def _u32(data: bytes, off=0) -> int:
    return struct.unpack_from("<I", data, off)[0]


class OriginalSession(FleetReferenceSession):
    """One member and the functions of one recipe, each verified before use."""

    def __init__(self, spec: O.Spec, *args, **kw):
        super().__init__(*args, **kw)
        self.spec = spec
        self.recipe = None
        self.bases = {}

    # -- identity ---------------------------------------------------------

    def connect(self) -> dict:
        """Check the member and its modules; hash the functions. -> name: sha256"""
        inst = self.member.instance()
        if not inst.get("ok"):
            raise ReferenceUnavailable("member did not answer /instance: %s"
                                       % str(inst.get("error"))[:160])
        if inst.get("tier") != "privileged":
            raise ReferenceUnavailable(
                "member tier is %r; calling the game needs the privileged tier (token %s)"
                % (inst.get("tier"), "supplied" if self._token_present else "absent"))
        self.member_info = {k: inst.get(k) for k in
                            ("slot", "version", "exeSha256", "tier", "pid")}
        mapped = {m.get("name", "").lower(): m
                  for m in self.member.modules().get("modules", [])}
        functions = self.spec.recipe["functions"]
        modules = {f["module"] for f in functions.values()}
        if self.spec.id == O.LOOKUPS:
            modules.add("D2CMP.dll")
        for name in sorted(modules):
            m = mapped.get(name.lower())
            if m is None:
                raise ReferenceUnavailable("%s is not mapped in the member" % name)
            base = int(m["base"], 16)
            binary = C.baseline_binary(self.baseline, name)
            if binary is None:
                raise ReferenceRefused("baseline does not identify %s" % name)
            # The whole code section has to be the identified file's.
            self._verify_module(name, binary, base, int(m.get("preferred_base") or "0", 16)
                                or base)
            self.bases[name] = base
        return {k: hashlib.sha256(self.read(self.addr(f["module"], f["rva"]), f["length"]))
                .hexdigest() for k, f in functions.items()}

    def open(self, contract: dict) -> dict:
        C.validate_contract(contract)
        if contract["id"] != self.spec.id:
            raise ReferenceRefused("contract is for %s, not %s" % (contract["id"], self.spec.id))
        if contract["baseline_digest"] != self.baseline["digest"]:
            raise ReferenceRefused("contract baseline is not this session's baseline")
        live = self.connect()
        want = O.build_contract(self.spec, self.baseline, live)
        if want["digest"] != contract["digest"]:
            raise ReferenceRefused(
                "the contract is not the one this checkout and this game give (functions %s); "
                "record again" % ("differ" if live != O.function_hashes(contract) else "agree"))
        self.contract, self.recipe = contract, contract["reference"]["abi_recipe"]
        module = contract["reference"]["module"]
        self.prepare()
        return {"module_base": "0x%08x" % self.bases[module], "relocated": False,
                "member": dict(self.member_info)}

    def prepare(self):
        raise NotImplementedError

    def answer(self, inputs: dict) -> dict:
        """vector id -> output, for every vector."""
        raise NotImplementedError

    # -- memory and calls -------------------------------------------------

    def addr(self, module: str, rva) -> int:
        return self.bases[module] + (int(rva, 16) if isinstance(rva, str) else rva)

    def read(self, addr: int, n: int) -> bytes:
        return b"".join(self._req(self.member.read, addr + o, min(READ_CHUNK, n - o))
                        for o in range(0, n, READ_CHUNK))

    def write(self, addr: int, data: bytes):
        for o in range(0, len(data), CHUNK):
            self._req(self.member.write, addr + o, data[o:o + CHUNK])

    def alloc(self, n: int) -> int:
        return self._req(self.member.alloc, n)

    def place(self, data: bytes) -> int:
        at = self.alloc(max(len(data), 16))
        self.write(at, data)
        return at

    def call(self, what: str, module: str, rva: str, **kw) -> int:
        """Call the game; -> eax. Anything but a clean return raises."""
        try:
            d = self.member.call(module, int(rva, 16), cdecl=False,
                                 timeout_ms=int(self.recipe["timeout_ms"]), **kw)
        except self._refused as exc:
            alive = self.member.instance().get("ok")
            raise ReferenceUnavailable("%s: %s: %s" % (
                what, "call refused" if alive else "the member died", str(exc)[:160]))
        self.calls += 1
        if d.get("seh") or d.get("faulted") or d.get("timedOut") or d.get("timed_out"):
            raise ReferenceUnavailable("%s: the call faulted or timed out" % what)
        fn = d.get("fn")
        if fn is not None and (int(fn, 16) if isinstance(fn, str) else int(fn)) \
                != self.addr(module, rva):
            raise ReferenceRefused("%s: the route called %s" % (what, fn))
        if "eax" not in d:
            raise ReferenceUnavailable("%s: the reply carries no eax" % what)
        eax = d["eax"]
        return (int(eax, 16) if isinstance(eax, str) else int(eax)) & 0xFFFFFFFF

    def function(self, name: str, what: str, **kw) -> int:
        f = self.recipe["functions"][name]
        return self.call(what, f["module"], f["rva"], **kw)


# ---------------------------------------------------------------------------
# Sprites: decode in the game, then let the game draw each frame
# ---------------------------------------------------------------------------

class SpriteSession(OriginalSession):
    MODULE = "D2CMP.dll"

    def prepare(self):
        g = self.recipe["globals"]
        entry = _u32(self.read(self.addr(self.MODULE, g["draw_table"]), 4))
        if entry != self.addr(self.MODULE, g["draw_table_entry"]):
            raise ReferenceRefused("the game's drawing table holds 0x%08x" % entry)
        self.pool = _u32(self.read(self.addr(self.MODULE, g["pool"]), 4))
        if self.pool:
            raise ReferenceUnavailable("the member is in a game; it must be at the title screen")
        self.control = self.alloc(0x1000)       # sprite record, total, frame offsets
        self.kind = self.place(struct.pack("<4I", 6, 0, 0, 0))
        self.context = self.alloc(0x40)
        self.write(self.context + 0x34, struct.pack("<I", self.kind))

    def answer(self, inputs):
        root = O.REPO / "test/equivalence/fixtures/decoders"
        groups, out = {}, {}
        for v in inputs["vectors"]:
            i = v["input"]
            groups.setdefault((i["file"], i["direction"]), []).append(v)
        for (name, direction), vectors in groups.items():
            data = (root / name).read_bytes()
            if hashlib.sha256(data).hexdigest() != vectors[0]["input"]["sha256"]:
                raise ReferenceRefused("%s is not the file the inputs name" % name)
            if vectors[0]["input"]["kind"] == "dcc":
                out.update(self.dcc(data, direction, vectors))
            else:
                out.update(self.dc6(data, direction, vectors))
        return out

    def dc6(self, data, direction, vectors):
        per_dir = _u32(data, 20)
        out = {}
        for v in vectors:
            off = _u32(data, 24 + 4 * (direction * per_dir + v["input"]["frame"]))
            frame = data[off:off + 32 + _u32(data, off + 28)]
            out[v["id"]] = self.draw(v, self.place(frame), frame[:32])
        return out

    def dcc(self, data, direction, vectors):
        dirs, per_dir = data[2], _u32(data, 3)
        offs = list(struct.unpack_from("<%dI" % dirs, data, 15)) + [len(data)]
        record = bytearray(0xC0)
        record[0] = 2
        struct.pack_into("<6I", record, 4, data[1], _u32(data, 7), 0, 0, dirs, per_dir)
        struct.pack_into("<%dI" % (dirs + 1), record, 0x1C, *offs)
        record[0xA0:0xA0 + len(SAFE_NAME)] = SAFE_NAME
        body = data[offs[direction]:offs[direction + 1]]
        total_at, offsets_at = self.control + 0x100, self.control + 0x200
        self.write(self.control, bytes(record))
        self.write(total_at, bytes(4))
        what = "decode %s" % vectors[0]["id"].rsplit("/", 1)[0]
        block = self.function(
            "dcc_decode", what, eax=total_at, ecx=self.control,
            edx=self.place(body + bytes(GUARD)),
            stack=[self.pool, len(body), offsets_at, direction, 1, self.control + 0xA0])
        if not block:
            raise ReferenceUnavailable("%s: the game returned nothing" % what)
        out = {}
        try:
            # frame 0 always has a record; a later one only if it has a surface
            shown = [i for i, (w, h) in enumerate(_dcc_sizes(body, per_dir)) if i == 0 or w * h]
            total = _u32(self.read(total_at, 4))
            if not 0 < total <= MAX_BLOCK:
                raise ReferenceRefused("%s: a block of %d bytes" % (what, total))
            at, records = 0, []
            while at < total:
                head = self.read(block + at, 32)
                records.append((block + at, head))
                at += 0x23 + _u32(head, 28)
            if at != total or len(records) != len(shown):
                raise ReferenceRefused("%s: %d records for %d frames" % (what, len(records),
                                                                         len(shown)))
            by_frame = dict(zip(shown, records))
            for v in vectors:
                where, head = by_frame.get(v["input"]["frame"], (0, bytes(32)))
                out[v["id"]] = self.draw(v, where, head)
        finally:
            g = self.recipe["globals"]
            self.call("free the block", self.MODULE, g["free"], ecx=block,
                      edx=self.addr(self.MODULE, g["free_file_name"]), stack=[0x56F, 0])
        return out

    def draw(self, vector, record_at: int, head: bytes) -> dict:
        """The frame as the game draws it, on the vector's region of sprite space."""
        x0, y0, w, h = vector["input"]["region"]
        flags, width, height, off_x, off_y = struct.unpack_from("<Iiiii", head)
        if width == 0 or height == 0:
            return {"pixels": bytes(w * h).hex()}
        bottom = off_y - y0
        if flags & 1 or not (0 <= off_x - x0 and off_x - x0 + width <= w
                             and 0 <= bottom - height and bottom < h):
            raise ReferenceRefused("%s: the game's frame (%d x %d at %d, %d) does not fit the "
                                   "compared region" % (vector["id"], width, height, off_x, off_y))
        canvas = self.alloc(w * h + 2 * GUARD)
        self.write(self.context + 0x3C, struct.pack("<I", record_at))
        self.function("draw_frame", "draw %s" % vector["id"], stack=[
            self.context, -x0 & 0xFFFFFFFF, -y0 & 0xFFFFFFFF, 0, 0, canvas + GUARD, h, w,
            0, 0, 0, height, 0])
        got = self.read(canvas, w * h + 2 * GUARD)
        if any(got[:GUARD]) or any(got[-GUARD:]):
            raise ReferenceRefused("%s: the game drew outside the buffer" % vector["id"])
        return {"pixels": got[GUARD:-GUARD].hex()}


def _dcc_sizes(body: bytes, frames: int) -> list:
    """(width, height) of each frame from a DCC direction's frame headers."""
    bits, at = int.from_bytes(body, "little"), 0

    def get(n):
        nonlocal at
        v = (bits >> at) & ((1 << n) - 1)
        at += n
        return v

    get(34)                                     # size, compression flags
    n = [O.DC.WIDTH_TABLE[get(4)] for _ in range(7)]
    if n[5]:
        raise ReferenceRefused("optional frame data is not supported")
    out = []
    for _ in range(frames):
        get(n[0])
        out.append((get(n[1]), get(n[2])))
        get(n[3] + n[4] + n[6] + 1)
    return out


# ---------------------------------------------------------------------------
# Lookups: AnimData names and tile cells
# ---------------------------------------------------------------------------

class LookupSession(OriginalSession):
    MODULE = "D2Common.dll"
    MISS = 0x5A5A                               # frames/speed of our default record

    def prepare(self):
        g = self.recipe["globals"]
        self.pointer = self.addr(self.MODULE, g["animdata_pointer"])
        for name in ("animdata", "animdata_find"):
            f = self.recipe["functions"][name]
            code = self.read(self.addr(f["module"], f["rva"]), f["length"])
            if struct.pack("<I", self.pointer) not in code:
                raise ReferenceRefused("%s does not use the AnimData pointer" % name)
        # D2Common finds tiles through an import: it has to be the function the
        # authored tables are laid out for.
        jump = self.read(self.addr(self.MODULE, g["tile_find_import"]), 6)
        find = self.recipe["functions"]["tile_find"]
        target = _u32(self.read(_u32(jump, 2), 4)) if jump[:2] == b"\xff\x25" else 0
        if target != self.addr(find["module"], find["rva"]):
            raise ReferenceRefused("the game finds tiles with 0x%08x" % target)

    def answer(self, inputs):
        out = self.animdata(bytes.fromhex(inputs["tables"]["animdata"]),
                            [v for v in inputs["vectors"] if v["input"]["query"] == "animdata"])
        out.update(self.tiles(bytes.fromhex(inputs["tables"]["tiles"]),
                              [v for v in inputs["vectors"] if v["input"]["query"] == "tiles"]))
        return out

    # -- AnimData ---------------------------------------------------------

    def animdata(self, table: bytes, vectors: list) -> dict:
        file_at = self.place(table)
        buckets, at = [], 0
        for _ in range(VV.BUCKETS):
            buckets.append(file_at + at)
            at += 4 + VV.RECORD_SIZE * _u32(table, at)
        default = struct.pack("<8xII", self.MISS, self.MISS).ljust(VV.RECORD_SIZE, b"\0")
        ours = self.place(struct.pack("<257I", 0, *buckets) + default)
        args = self.alloc(0x40)                 # name, then the three results
        shipped = self.read(self.pointer, 4)
        out = {}
        try:
            self.write(self.pointer, struct.pack("<I", ours))
            for v in vectors:
                name = v["input"]["name"].encode("ascii")
                if len(name) > 8:               # the game stops on a longer one
                    raise ReferenceRefused("%s: name too long" % v["id"])
                self.write(args, name.ljust(16, b"\0") + bytes(16))
                found = self.function("animdata", v["id"],
                                      stack=[args, args + 16, args + 20, args + 24])
                frames, speed = struct.unpack("<2i", self.read(args + 16, 8))
                if found not in (0, 1) or (not found and (frames, speed) != (self.MISS,) * 2):
                    raise ReferenceRefused("%s: unexpected answer %d, %d, %d"
                                           % (v["id"], found, frames, speed))
                out[v["id"]] = {"answer": {"found": bool(found), "frames": frames if found else 0,
                                           "speed": speed if found else 0}}
        finally:
            self._restore(shipped)
        return out

    def _restore(self, shipped: bytes):
        try:
            self.write(self.pointer, shipped)
            back = self.read(self.pointer, 4)
        except ReferenceUnavailable:
            back = b""
        if back != shipped:
            raise ReferenceRefused("the game's AnimData pointer could not be put back; restart "
                                   "this member before using it for anything else")

    # -- tiles ------------------------------------------------------------

    def tiles(self, table: bytes, vectors: list) -> dict:
        keys = [struct.unpack_from("<3i", table, o) for o in range(0, len(table), 12)]
        if keys[0] != O.FALLBACK or len(set(keys)) != len(keys):
            raise ReferenceRefused("the authored tile table is malformed")
        # A tile's own bytes are never compared: 4 apart keeps them distinct.
        tiles = self.alloc(4 * len(keys) + 0x1000)
        refs = self.place(b"".join(struct.pack("<2I", tiles + 4 * i, 0)
                                   for i in range(len(keys))))
        nodes_at = self.alloc(20 * len(keys))
        heads, nodes = [0] * 128, bytearray()
        for i, (orientation, main, sub) in enumerate(keys):
            bucket = ((sub * 2 - orientation + main) & 0xFF) % 128
            nodes += struct.pack("<5I", main, sub, orientation, refs + 8 * i, heads[bucket])
            heads[bucket] = nodes_at + 20 * i
        self.write(nodes_at, bytes(nodes))
        context = self.alloc(0x200)             # the list at +0x68 ends with a NULL
        self.write(context + 0x68, struct.pack("<I", self.place(struct.pack("<128I", *heads))))
        out = {}
        for v in vectors:
            cells = bytes.fromhex(v["input"]["cells"])
            got = []
            for (cell,) in struct.iter_unpack("<I", cells):
                tile = self.function("tile", v["id"], ecx=context, edx=cell,
                                     stack=[v["input"]["orientation"]])
                number, rest = divmod(tile - tiles, 4)
                if rest or not 0 <= number < len(keys):
                    raise ReferenceRefused("%s: 0x%08x is no authored tile" % (v["id"], tile))
                got.append(number if number else O.NO_TILE)
            out[v["id"]] = {"answer": got}
        return out


SESSIONS = {O.DECODERS: SpriteSession, O.LOOKUPS: LookupSession}


# ---------------------------------------------------------------------------
# Captures
# ---------------------------------------------------------------------------

def capture(contract: dict, baseline: dict, session: OriginalSession) -> dict:
    """Ask the game every input of *contract*; a sealed, validated capture."""
    inputs = O.load_inputs(contract)
    opened = session.open(contract)
    got = session.answer(inputs)
    vectors = [{"id": v["id"], "input": v["input"], "output": got[v["id"]]}
               for v in inputs["vectors"]]
    ref, adapter = contract["reference"], session.adapter_record()
    cap = C.seal({
        "schema": C.CAPTURE_SCHEMA, "contract_id": contract["id"],
        "contract_digest": contract["digest"], "baseline_digest": baseline["digest"],
        "adapter": adapter, "adapter_digest": C.payload_sha256(adapter),
        "original": {
            "module": ref["module"], "rva": ref["rva"],
            "module_sha256": C.baseline_binary(baseline, ref["module"])["sha256"],
            "function_bytes_sha256": ref["function_bytes_sha256"],
            "live": {"module_base": opened["module_base"], "relocated": opened["relocated"],
                     "member_version": opened["member"].get("version"),
                     "member_exe_sha256": opened["member"].get("exeSha256"),
                     "text_section_verified": True}},
        "captured_at": C.utc_now(), "evidence": [], "vectors": vectors,
        "input_sha256": C.payload_sha256(C.vector_inputs_payload(vectors)),
        "output_sha256": C.payload_sha256(C.vector_outputs_payload(vectors)),
        "calls": session.calls, "limitations": []})
    C.validate_capture(cap, contract, baseline)
    return cap


def record(baseline: dict, session_for, palette_session) -> dict:
    """path -> object for every recording CI replays.

    The palette recording is made again with the others: the gate accepts live
    results only from the fleet transport the recordings were made with, and it
    needs all of them to name the same one.
    """
    out = {}
    contract = C.load_contract(PALETTE_CONTRACT)
    inputs = P.load_inputs(O.REPO / P.INPUTS_REL)
    out[PALETTE_CAPTURE] = P.capture(contract, baseline, inputs, palette_session())
    C.validate_capture(out[PALETTE_CAPTURE], contract, baseline)
    for cid, spec in O.SPECS.items():
        hashes = session_for(spec).connect()
        contract = O.build_contract(spec, baseline, hashes)
        out[spec.contract_path] = contract
        out[spec.capture_path] = capture(contract, baseline, session_for(spec))
        print("recorded %s: %d inputs" % (cid, len(out[spec.capture_path]["vectors"])))
    for path, new in out.items():
        if new["schema"] != C.CAPTURE_SCHEMA or not path.is_file():
            continue
        old = C.load_capture(path)
        if old["input_sha256"] == new["input_sha256"] \
                and old["output_sha256"] != new["output_sha256"]:
            raise ReferenceRefused("the game now answers %s otherwise than in the committed "
                                   "recording; find out why before replacing it"
                                   % new["contract_id"])
    return out


def differences(recordings: dict) -> dict:
    """contract id -> inputs the game answers otherwise than we authored."""
    out = {}
    for spec in O.SPECS.values():
        want = spec.authored_answers()
        out[spec.id] = [v["id"] for v in recordings[spec.capture_path]["vectors"]
                        if v["output"] != want[v["id"]]]
    return out


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(prog="python -m scripts.equivalence.original_capture",
                                 description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    r = sub.add_parser("record", help="write the recordings CI replays")
    c = sub.add_parser("capture", help="one new capture, for the live lane")
    c.add_argument("--id", required=True, choices=sorted(O.SPECS))
    c.add_argument("--out", required=True, type=Path)
    for p in (r, c):
        p.add_argument("--fleet-root", required=True, type=Path)
        p.add_argument("--host", required=True)
        p.add_argument("--port", required=True, type=int)
    a = ap.parse_args(argv)

    token = os.environ.get(TOKEN_ENV, "")
    try:
        baseline = C.load_baseline(BASELINE)
        where = (a.fleet_root, a.host, a.port, token, baseline)

        def session_for(spec):
            return SESSIONS[spec.id](spec, *where)

        if a.cmd == "record":
            files = record(baseline, session_for, lambda: FleetReferenceSession(*where))
        else:
            spec = O.SPECS[a.id]
            if not spec.recorded():
                raise ReferenceRefused("%s has no recording yet; run `record` first" % a.id)
            contract = C.load_contract(spec.contract_path)
            files = {a.out: capture(contract, baseline, session_for(spec))}
    except (C.ValidationError, ReferenceRefused, OSError) as exc:
        print("original_capture: REFUSED: %s" % exc, file=sys.stderr)
        return 2
    except ReferenceUnavailable as exc:
        print("original_capture: UNAVAILABLE: %s" % exc, file=sys.stderr)
        return 2
    for path, obj in files.items():
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(json.dumps(obj, indent=1, sort_keys=True) + "\n", encoding="utf-8",
                        newline="\n")
        print("wrote %s" % path)
    if a.cmd == "record":
        for cid, ids in differences(files).items():
            if ids:
                print("%s: the game answers %d input(s) otherwise than expected, so CI will "
                      "report them: %s" % (cid, len(ids), ", ".join(ids[:10])))
    return 0


if __name__ == "__main__":
    sys.exit(main())
