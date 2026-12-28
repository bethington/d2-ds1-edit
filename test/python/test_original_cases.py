"""The decoder and lookup comparisons with the original, against a MOCKED game.

The mock keeps the calling rules of the original's functions (registers, stack,
table layouts) and answers from the authored pictures. That proves how the tool
asks, checks and files the answers. It is never evidence about the game. No
network, game or d2-fleet checkout is used.

    python -m unittest -v test.python.test_original_cases
"""

import copy
import hashlib
import json
import shutil
import struct
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

REPO_ROOT = Path(__file__).resolve().parents[2]
if str(REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(REPO_ROOT))

from scripts.equivalence import capture_palette as P  # noqa: E402
from scripts.equivalence import compare as CMP  # noqa: E402
from scripts.equivalence import contracts as C  # noqa: E402
from scripts.equivalence import decoder_cases as DC  # noqa: E402
from scripts.equivalence import fleet_adapter as F  # noqa: E402
from scripts.equivalence import original_capture as OC  # noqa: E402
from scripts.equivalence import original_cases as O  # noqa: E402

TOKEN = "secret-token-value-for-tests"
CMP_BASE, COMMON_BASE = 0x6FE10000, 0x6FD50000
TEXT_RVA = 0x1000
IMAGES = {"D2CMP.dll": (CMP_BASE, 0x1B000, 0x80000),
          "D2Common.dll": (COMMON_BASE, 0x88000, 0xA8000)}


class Refused(Exception):
    pass


def pack(*v):
    return struct.pack("<%dI" % len(v), *v)


class Game:
    """Sparse memory with two module images, and the original's functions."""

    def __init__(self, **modes):
        self.modes = modes
        self.regions = {}
        self.next = 0x10000000
        self.freed, self.blocks, self.calls = [], [], 0
        self.alive = True
        for name, (base, text, size) in IMAGES.items():
            img = bytearray(size)
            for i in range(TEXT_RVA, TEXT_RVA + text, 64):
                img[i:i + 4] = pack(i * 2654435761 & 0xFFFFFFFF)
            self.regions[base] = img
        self.poke(CMP_BASE + 0x1D5C0, pack(CMP_BASE + 0x10270))
        for rva in (0x41EF0 + 20, 0x41DD0 + 30):
            self.poke(COMMON_BASE + rva, pack(COMMON_BASE + 0xA0B4C))
        self.poke(COMMON_BASE + 0x9306, b"\xff\x25" + pack(COMMON_BASE + 0x89100))
        self.poke(COMMON_BASE + 0x89100, pack(CMP_BASE + 0x153A0))
        self.poke(COMMON_BASE + 0xA0B4C, pack(0x01234560))
        fb = bytes.fromhex(P.FUNCTION_BYTES)
        self.poke(CMP_BASE + 0x9D30, fb)
        self.sprites = {}
        for case in DC.build_cases():
            if case["kind"] != "dcc":
                continue
            b = case["bytes"]
            offs = list(struct.unpack_from("<%dI" % b[2], b, 15)) + [len(b)]
            for d in range(b[2]):
                self.sprites[b[offs[d]:offs[d + 1]]] = [
                    f for f in case["expected"] if f.direction == d]

    # -- memory --
    def _at(self, addr, n):
        base = max((b for b in self.regions if b <= addr), default=None)
        if base is None or addr + n > base + len(self.regions[base]):
            raise Refused("access violation at 0x%08x+%d" % (addr, n))
        return self.regions[base], addr - base

    def peek(self, addr, n):
        r, o = self._at(addr, n)
        return bytes(r[o:o + n])

    def poke(self, addr, data):
        r, o = self._at(addr, len(data))
        r[o:o + len(data)] = data

    def u32(self, addr):
        return struct.unpack("<I", self.peek(addr, 4))[0]

    # -- the member's routes --
    def instance(self):
        if not self.alive:
            return {"ok": False, "error": "connection refused"}
        return {"ok": True, "tier": self.modes.get("tier", "privileged"), "slot": 1,
                "version": "lod-113c", "exeSha256": "2" * 64, "pid": 1}

    def modules(self):
        return {"modules": [{"name": n, "base": hex(b), "preferred_base": hex(b)}
                            for n, (b, _, _) in IMAGES.items()
                            if n != self.modes.get("unmapped")]}

    def read(self, addr, n):
        assert n <= 4096
        return self.peek(addr, n)

    def read_rva(self, module, rva, n):
        return self.read(IMAGES[module][0] + rva, n)

    def alloc(self, n):
        assert 0 < n <= 1 << 20
        at = self.next
        self.regions[at] = bytearray(n)
        self.next += (n + 0x1FFFF) & ~0xFFFF
        return at

    def write(self, addr, data):
        assert len(data) <= 2048
        if self.modes.get("stuck") and addr == COMMON_BASE + 0xA0B4C and self.calls:
            raise Refused("write timed out")
        self.poke(addr, data)

    def call(self, module, rva, ecx=0, edx=0, eax=0, esi=0, edi=0, stack=(), cdecl=False,
             watch=(), restore=False, timeout_ms=0):
        self.calls += 1
        if self.calls == self.modes.get("die_at"):
            self.alive = False
            raise Refused("connection reset")
        if self.calls == self.modes.get("fault_at"):
            return {"ok": True, "eax": 0, "seh": {"code": "0xC0000005"}}
        assert not cdecl
        fn = {0x140A0: self.decode, 0x11780: self.draw, 0x8DA8: self.free, 0x9D30: self.nearest,
              0x41EF0: self.animdata, 0x68B90: self.tile}[rva]
        return {"ok": True, "fn": hex(IMAGES[module][0] + rva), "memdiff": [],
                "eax": fn(ecx, edx, eax, list(stack)) & 0xFFFFFFFF}

    # -- the original's functions --
    def decode(self, pal, data, total_at, stack):
        pool, n, _offsets, first, count, name = stack
        assert (pool, count, name) == (0, 1, pal + 0xA0)
        rec = self.peek(pal, 0xC0)
        dirs, per_dir = struct.unpack_from("<2I", rec, 0x14)
        assert rec[0] == 2 and first < dirs
        assert struct.unpack_from("<2I", rec, 0x1C + 4 * first)[1] \
            - self.u32(pal + 0x1C + 4 * first) == n
        body = self.peek(data, n)
        frames = self.sprites[body]
        assert len(frames) == per_dir
        # each frame at its own box, as its header says
        out = b""
        for i, (fr, box) in enumerate(zip(frames, header_boxes(body, per_dir))):
            w, h, x, y = box
            if i and not (w and h):
                continue
            rows = [fr.rows[y - h + 1 - fr.origin_y + r][x - fr.origin_x:x - fr.origin_x + w]
                    for r in range(h)]
            rle = DC.dc6_encode_rows(rows)
            out += struct.pack("<3I2i3I", 0, w, h, x, y + self.modes.get("off", 0), 0, 0,
                               len(rle)) + rle + b"\xcc" * 3
        assert len(out) == struct.unpack_from("<I", body)[0]
        if self.modes.get("short"):
            out = out[:-1]
        self.poke(total_at, pack(len(out)))
        at = self.alloc(len(out) + 64)
        self.poke(at, out)
        self.blocks.append(at)
        return at

    def free(self, ptr, name, _eax, stack):
        assert name == CMP_BASE + 0x2007C and stack == [0x56F, 0]
        self.freed.append(ptr)
        return 1

    def draw(self, _ecx, _edx, _eax, s):
        ctx, x, y, left, right, dst, clip, pitch, pal, blend, skip, rows, trans = s
        assert (left, right, pal, blend, skip, trans) == (0,) * 6
        assert struct.unpack("<3I", self.peek(self.u32(ctx + 0x34), 12)) == (6, 0, 0)
        spr = self.u32(ctx + 0x3C)
        w, h, ox, oy = struct.unpack("<2I2i", self.peek(spr + 4, 16))
        sx, sy = (struct.unpack("<i", pack(v))[0] for v in (x, y))
        bottom = sy + oy
        top = max(bottom - rows, 0)
        assert bottom < clip and pitch >= w and rows <= h
        src = spr + 32
        for r in range(bottom - top):
            at = dst + (bottom - r) * pitch + sx + ox
            while True:
                op = self.peek(src, 1)[0]
                src += 1
                if op == 0x80:
                    break
                if op < 0x80:
                    self.poke(at, self.peek(src, op))
                    src += op
                at += op & 0x7F
        return 0

    def nearest(self, _ecx, _edx, _eax, s):
        entries, count, *rgb = s
        pal = self.peek(entries, 4 * count)
        d = [sum((pal[4 * i + k] - rgb[k]) ** 2 for k in range(3)) for i in range(count)]
        return d.index(min(d))

    def animdata(self, _ecx, _edx, _eax, s):
        name_at, frames_at, speed_at, _lead = s
        name = self.peek(name_at, 16).split(b"\0")[0]
        if not self.modes.get("case_sensitive"):
            name = name.upper()
        table = self.u32(COMMON_BASE + 0xA0B4C)
        bucket = self.u32(table + 4 + 4 * (sum(name) & 0xFF))
        for i in range(self.u32(bucket)):
            rec = self.peek(bucket + 4 + 160 * i, 160)
            if rec[:8] == name.ljust(8, b"\0"):
                self.poke(frames_at, rec[8:12])
                self.poke(speed_at, rec[12:16])
                return 1
        self.poke(frames_at, self.peek(table + 0x40C, 4))
        self.poke(speed_at, self.peek(table + 0x410, 4))
        return 0

    def tile(self, ctx, cell, _eax, s):
        (kind,) = s
        main, sub = (cell >> 20) & self.modes.get("main_mask", 0x3F), (cell >> 8) & 0xFF

        def find(kind, main, sub):
            assert self.u32(ctx + 0x6C) == 0            # the end of the list
            node = self.u32(self.u32(ctx + 0x68)
                            + 4 * (((sub * 2 - kind + main) & 0xFF) % 128))
            while node:
                m, q, t, ref, nxt = struct.unpack("<5I", self.peek(node, 20))
                if (m, q, t) == (main, sub, kind):
                    tile, more = struct.unpack("<2I", self.peek(ref, 8))
                    assert more == 0
                    self.peek(tile, 0x60)
                    return tile
                node = nxt
            return 0
        return find(kind, main, sub) or find(10, 0, 0)


def header_boxes(body, frames):
    """(w, h, x, y) of each frame header; signed offsets."""
    bits, at = int.from_bytes(body, "little"), 0

    def get(n, signed=False):
        nonlocal at
        v = (bits >> at) & ((1 << n) - 1)
        at += n
        return v - (1 << n) if signed and n and v >> (n - 1) else v
    get(34)
    n = [DC.WIDTH_TABLE[get(4)] for _ in range(7)]
    out = []
    for _ in range(frames):
        get(n[0])
        out.append((get(n[1]), get(n[2]), get(n[3], True), get(n[4], True)))
        get(n[5] + n[6] + 1)
    return out


def baseline_of(game):
    return C.seal({
        "schema": C.BASELINE_SCHEMA, "build": C.BASELINE_BUILD,
        "binaries": [{"name": n, "sha256": str(i) * 64, "size": 1, "pe": {"sections": {".text": {
            "rva": hex(TEXT_RVA), "bytes": text, "sha256": hashlib.sha256(
                game.peek(base + TEXT_RVA, text)).hexdigest()}}}}
            for i, (n, (base, text, _)) in enumerate(IMAGES.items(), 1)],
        "archives": [], "render": {}, "assets": [],
        "enumeration": {"sources": [], "limits": [], "complete": False}})


class WithGame(unittest.TestCase):
    def session(self, cid, game, baseline=None):
        spec = O.SPECS[cid]
        return OC.SESSIONS[cid](
            spec, Path("unused"), "mock", 1, TOKEN, baseline or baseline_of(game),
            member_factory=lambda h, p, t: game,
            transport=(type("T", (), {"Refused": Refused}), "3" * 64))

    def capture(self, cid, game=None, **modes):
        game = game or Game(**modes)
        base = baseline_of(game)
        contract = O.build_contract(O.SPECS[cid], base, self.session(cid, game, base).connect())
        return OC.capture(contract, base, self.session(cid, game, base)), contract, base

    def answers(self, cap):
        return {v["id"]: v["output"] for v in cap["vectors"]}


class MockedGame(WithGame):
    """What the tool asks a game, and what it refuses."""

    def test_the_tool_gets_the_authored_answers_out_of_a_correct_game(self):
        for cid, spec in O.SPECS.items():
            game = Game()
            cap, contract, base = self.capture(cid, game)
            C.validate_capture(cap, contract, base)
            self.assertEqual(self.answers(cap), spec.authored_answers(), cid)
            self.assertNotIn(TOKEN, json.dumps(cap))
            self.assertEqual(sorted(game.freed), sorted(game.blocks))   # nothing leaked
            self.assertEqual(game.u32(COMMON_BASE + 0xA0B4C), 0x01234560)  # put back

    def test_a_game_that_works_otherwise_gives_other_answers(self):
        for cid, modes in ((O.DECODERS, {"off": -1}), (O.DECODERS, {"off": 1}),
                           (O.LOOKUPS, {"case_sensitive": True}),
                           (O.LOOKUPS, {"main_mask": 0x7F})):
            cap, contract, _ = self.capture(cid, **modes)
            want = O.SPECS[cid].authored_answers()
            self.assertNotEqual(self.answers(cap), want, modes)
            case = CMP.compare_case(contract, cap, {
                "lane": "portable", "platform": "p", "provenance": {
                    "source_state": {}, "executable": {"name": "x", "sha256": "0" * 64},
                    "build": {}, "packages": []},
                "vectors": [{"id": k, "output": want[k]} for k in want]})
            self.assertEqual(case["status"], "mismatch", modes)

    def test_other_code_is_never_called(self):
        for cid in O.SPECS:
            game = Game()
            base = baseline_of(game)
            game.poke(CMP_BASE + 0x5000, b"\x90")
            with self.assertRaisesRegex(F.ReferenceRefused, "does not match the baseline"):
                self.session(cid, game, base).connect()
            self.assertEqual(game.calls, 0)

    def test_the_guards_on_the_games_own_tables(self):
        for cid, at, value, why in (
                (O.DECODERS, CMP_BASE + 0x1D5C0, 1, "drawing table"),
                (O.LOOKUPS, COMMON_BASE + 0x89100, 1, "finds tiles with")):
            game = Game()
            game.poke(at, pack(value))
            with self.assertRaisesRegex(F.ReferenceRefused, why):
                self.capture(cid, game)
            self.assertEqual(game.calls, 0)
        game = Game()
        game.poke(CMP_BASE + 0x67240, pack(0x1000))
        with self.assertRaisesRegex(F.ReferenceUnavailable, "title screen"):
            self.capture(O.DECODERS, game)

    def test_an_unprivileged_or_incomplete_member_is_unavailable(self):
        for modes in ({"tier": "observe"}, {"unmapped": "D2Common.dll"}):
            with self.assertRaises(F.ReferenceUnavailable):
                self.capture(O.LOOKUPS, **modes)

    def test_faults_and_deaths_give_no_capture_and_leave_the_pointer_right(self):
        for cid in O.SPECS:
            with self.assertRaisesRegex(F.ReferenceUnavailable, "faulted"):
                game = Game(fault_at=3)
                self.capture(cid, game)
            self.assertEqual(game.u32(COMMON_BASE + 0xA0B4C), 0x01234560)
            with self.assertRaisesRegex(F.ReferenceUnavailable, "died"):
                self.capture(cid, die_at=3)

    def test_a_pointer_that_cannot_be_put_back_is_reported(self):
        with self.assertRaisesRegex(F.ReferenceRefused, "restart this member"):
            self.capture(O.LOOKUPS, stuck=True)

    def test_a_block_that_does_not_add_up_is_refused_and_freed(self):
        game = Game(short=True)
        with self.assertRaisesRegex(F.ReferenceRefused, "records for"):
            self.capture(O.DECODERS, game)
        self.assertEqual(game.freed, game.blocks)

    def test_a_contract_for_other_functions_is_refused(self):
        game = Game()
        base = baseline_of(game)
        s = self.session(O.LOOKUPS, game, base)
        hashes = dict(s.connect(), tile="4" * 64)
        with self.assertRaisesRegex(F.ReferenceRefused, "functions differ"):
            s.open(O.build_contract(O.SPECS[O.LOOKUPS], base, hashes))


class Record(WithGame):
    """``record`` writes the palette's and both new recordings, or nothing."""

    def setUp(self):
        self.dir = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.dir, True)
        self.game = Game()
        self.base = baseline_of(self.game)
        contract = P.build_contract(self.base, P.load_inputs(REPO_ROOT / P.INPUTS_REL))
        (self.dir / "p.json").write_text(json.dumps(contract), "utf-8")
        patches = [mock.patch.object(OC, "PALETTE_CONTRACT", self.dir / "p.json"),
                   mock.patch.object(OC, "PALETTE_CAPTURE", self.dir / "pc.json")]
        for s in O.SPECS.values():
            patches += [mock.patch.object(s, "contract_path", self.dir / (s.id + "-o.json")),
                        mock.patch.object(s, "capture_path", self.dir / (s.id + "-c.json"))]
        for p in patches:
            p.start()
            self.addCleanup(p.stop)

    def record(self):
        palette = F.FleetReferenceSession(
            Path("unused"), "mock", 1, TOKEN, self.base, member_factory=lambda h, p, t: self.game,
            transport=(type("T", (), {"Refused": Refused}), "3" * 64))
        with mock.patch("builtins.print"):
            return OC.record(self.base, lambda s: self.session(s.id, self.game, self.base),
                             lambda: palette)

    def test_all_recordings_share_one_transport(self):
        files = self.record()
        self.assertEqual(len(files), 5)
        caps = [f for f in files.values() if f["schema"] == C.CAPTURE_SCHEMA]
        self.assertEqual({c["adapter"]["transport_sha256"] for c in caps}, {"3" * 64})
        self.assertEqual(OC.differences(files), {k: [] for k in O.SPECS})

    def test_a_game_that_changed_its_answers_does_not_replace_a_recording(self):
        spec = O.SPECS[O.LOOKUPS]
        old = copy.deepcopy(self.record()[spec.capture_path])
        old["vectors"][0]["output"] = {"answer": "something else"}
        old["output_sha256"] = C.payload_sha256(C.vector_outputs_payload(old["vectors"]))
        old.pop("digest")
        spec.capture_path.write_text(json.dumps(C.seal(old)), "utf-8")
        with self.assertRaisesRegex(F.ReferenceRefused, "otherwise than in the committed"):
            self.record()


class Files(unittest.TestCase):
    def test_the_committed_inputs_are_the_generator_output(self):
        self.assertEqual(O.check_inputs(), [])

    def test_every_sprite_fixture_is_compared_or_named_as_skipped(self):
        used = {v["input"]["file"] for v in O.SPECS[O.DECODERS].inputs()["vectors"]}
        skipped = {c["file"] for c in DC.build_cases() if c["id"] in O.SKIPPED_SPRITES}
        self.assertEqual(used | skipped, {c["file"] for c in DC.build_cases()})
        self.assertFalse(used & skipped)

    def test_the_games_size_checks_hold_for_every_sprite_it_is_given(self):
        # A frame of another length than its header says would stop the game.
        game = Game()
        for body, frames in game.sprites.items():
            boxes = header_boxes(body, len(frames))
            size = sum(0x23 + len(DC.dc6_encode_rows(
                [f.rows[y - h + 1 - f.origin_y + r][x - f.origin_x:x - f.origin_x + w]
                 for r in range(h)])) for i, (f, (w, h, x, y)) in enumerate(zip(frames, boxes))
                if i == 0 or w * h)
            self.assertEqual(struct.unpack_from("<I", body)[0], size)

    def test_a_picture_one_pixel_off_does_not_compare_equal(self):
        case = next(c for c in DC.build_cases() if c["id"] == "dcc.single_frame")
        fr = case["expected"][0]
        region = [fr.origin_x - 1, fr.origin_y - 1, fr.width + 2, fr.height + 2]
        right = O.place(region, fr.meta(), fr.pixels)
        for key in ("origin_x", "origin_y"):
            for by in (-1, 1):
                self.assertNotEqual(right, O.place(region, dict(fr.meta(), **{
                    key: fr.meta()[key] + by}), fr.pixels))
        with self.assertRaises(O.ReplayFailure):
            O.place(region, dict(fr.meta(), origin_x=fr.origin_x + 50), fr.pixels)

    def test_a_recording_in_the_repository_belongs_to_this_checkout(self):
        base = C.load_baseline(OC.BASELINE)
        for spec in O.SPECS.values():
            self.assertEqual(spec.contract_path.is_file(), spec.capture_path.is_file(), spec.id)
            if spec.recorded():
                contract = C.load_contract(spec.contract_path)
                self.assertEqual(contract, O.build_contract(spec, base,
                                                            O.function_hashes(contract)))
                C.validate_capture(C.load_capture(spec.capture_path), contract, base)


if __name__ == "__main__":
    unittest.main()
