"""Tests for scripts/equivalence/renderer_parity.py (synthetic images and dumps)."""

import re
import struct
import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from PIL import Image  # noqa: E402

from scripts.equivalence import renderer_parity as rp  # noqa: E402

NEEDS_NUMPY = unittest.skipIf(rp._np is None, "the comparison needs numpy")


def write_dump(path, w, h, indices, tags=None, cover=None, depth=None):
    flag = 0 if tags is None else (3 if cover is not None else 1)
    with open(path, "wb") as f:
        f.write(b"DS1IDX1\0" + struct.pack("<II", w, h) + bytes([flag]))
        f.write(bytes(indices))
        if tags is not None:
            f.write(bytes(tags))
        if cover is not None:
            f.write(bytes(cover))
            f.write(bytes(depth if depth is not None else [0] * (w * h)))


def write_png(path, w, h, rgb):
    img = Image.new("RGB", (w, h))
    img.putdata(rgb)
    img.save(path)


def write_bmp(path, w, h, rgb, bpp=24, top_down=False):
    bpp_b = bpp // 8
    stride = (w * bpp_b + 3) & ~3
    rows = []
    for y in range(h):
        row = bytearray()
        for x in range(w):
            r, g, b = rgb[y * w + x]
            row += bytes([b, g, r] + ([255] if bpp_b == 4 else []))
        row += b"\0" * (stride - len(row))
        rows.append(bytes(row))
    if not top_down:
        rows.reverse()
    data = b"".join(rows)
    head = b"BM" + struct.pack("<IHHI", 54 + len(data), 0, 0, 54)
    head += struct.pack("<IiiHHIIiiII", 40, w, -h if top_down else h, 1, bpp, 0, len(data),
                        2835, 2835, 0, 0)
    Path(path).write_bytes(head + data)


def grey_palette():
    """Entry i is (i, i, i): the nearest entry to a grey is itself."""
    return rp._np.array([[i, i, i] for i in range(256)], dtype=rp._np.int32)


@NEEDS_NUMPY
class _Base(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.d = Path(self.tmp.name)
        self.rgb = [(10, 10, 10), (40, 40, 40), (70, 70, 70), (1, 1, 1)]
        write_png(self.d / "gpu.png", 2, 2, self.rgb)

    def tearDown(self):
        self.tmp.cleanup()

    def cmp(self, **kw):
        return rp.compare(self.d / "gpu.png", self.d / "sw.png", self.d / "sw.idx", **kw)


class CompareTests(_Base):
    def test_read_dump(self):
        write_dump(self.d / "a.idx", 2, 1, [5, 6], [0, 1])
        self.assertEqual((2, 1, b"\x05\x06", b"\x00\x01"), rp.read_dump(self.d / "a.idx"))
        write_dump(self.d / "b.idx", 1, 1, [7])
        self.assertEqual((1, 1, b"\x07", None), rp.read_dump(self.d / "b.idx"))
        write_dump(self.d / "c.idx", 2, 1, [5, 6], [0, 1], cover=[3, 4], depth=[1, 0])
        self.assertEqual((2, 1, b"\x05\x06", b"\x00\x01"), rp.read_dump(self.d / "c.idx"))
        dd = rp.load_dump(self.d / "c.idx")
        self.assertEqual([3, 4], list(dd["cover"]))
        self.assertEqual([1, 0], list(dd["depth"]))
        (self.d / "bad.idx").write_bytes(b"NOTADUMP")
        with self.assertRaises(ValueError):
            rp.read_dump(self.d / "bad.idx")

    def test_identical_images_pass(self):
        write_png(self.d / "sw.png", 2, 2, self.rgb)
        write_dump(self.d / "sw.idx", 2, 2, [1, 2, 3, 4], [0, 0, 0, 0])
        r = self.cmp()
        self.assertEqual("pass", r["status"])
        self.assertEqual(4, r["compared"])
        self.assertEqual(0, r["differing"])
        self.assertEqual(0, r["residual"])

    def test_a_differing_exact_pixel_is_a_mismatch_with_its_position(self):
        rgb = list(self.rgb)
        rgb[3] = (9, 9, 9)
        write_png(self.d / "sw.png", 2, 2, rgb)
        write_dump(self.d / "sw.idx", 2, 2, [1, 2, 3, 4], [0, 0, 0, 0])
        r = self.cmp()
        self.assertEqual("mismatch", r["status"])
        self.assertEqual("final_rgb", r["stage"])
        self.assertEqual(1, r["residual"])
        self.assertEqual([1, 1], r["first_diff"])

    def test_size_mismatch(self):
        write_png(self.d / "sw.png", 1, 2, self.rgb[:2])
        write_dump(self.d / "sw.idx", 1, 2, [1, 2], [0, 0])
        r = self.cmp()
        self.assertEqual("mismatch", r["status"])
        self.assertEqual("size", r["stage"])

    def test_missing_dump_is_unavailable_not_a_pass(self):
        write_png(self.d / "sw.png", 2, 2, self.rgb)
        r = rp.compare(self.d / "gpu.png", self.d / "sw.png", self.d / "missing.idx")
        self.assertEqual("unavailable", r["status"])

    def test_the_hud_label_is_excluded_only_inside_its_rectangle(self):
        w, h = 700, 12
        gpu = [(9, 9, 9)] * (w * h)
        sw = list(gpu)
        sw[0 * w + 600] = (255, 255, 255)                 # inside the label box
        write_png(self.d / "gpu.png", w, h, gpu)
        write_png(self.d / "sw.png", w, h, sw)
        write_dump(self.d / "sw.idx", w, h, [9] * (w * h), [0] * (w * h))
        r = self.cmp(hud_label=True)
        self.assertEqual("pass", r["status"], r)
        self.assertEqual({"hud-renderer-label": 1}, r["excluded"])
        sw[11 * w + 600] = (255, 255, 255)                # below it
        write_png(self.d / "sw.png", w, h, sw)
        self.assertEqual(1, self.cmp(hud_label=True)["residual"])


class ColourTableTests(_Base):
    """Tag-1 pixels: one blend over an opaque pixel is checked in the index
    domain (nearest entry, ties allowed); stacked blends within depth x R."""

    def setUp(self):
        super().setUp()
        self.pal = grey_palette()

    def frame(self, sw_rgb, idx, tags, depth):
        write_png(self.d / "sw.png", 2, 2, sw_rgb)
        write_dump(self.d / "sw.idx", 2, 2, idx, tags, cover=[1, 1, 1, 1], depth=depth)

    def test_a_single_blend_must_be_the_nearest_entry(self):
        gpu = [(10, 10, 10), (40, 40, 40), (70, 70, 70), (103, 103, 103)]
        write_png(self.d / "gpu.png", 2, 2, gpu)
        # pixel 3: GPU 103, software index 100 -> 3 off: not the nearest entry
        # to any colour within the GPU's 8-bit rounding (102..104)
        self.frame([(10, 10, 10), (40, 40, 40), (70, 70, 70), (100, 100, 100)],
                   [10, 40, 70, 100], [0, 0, 0, 1], [0, 0, 0, 1])
        r = self.cmp(palette=self.pal)
        self.assertEqual("mismatch", r["status"])
        self.assertEqual(1, r["table"]["single_failed"])
        self.assertEqual(1, r["residual"])
        # 1 off is the GPU's own rounding of the same blend: accepted
        write_png(self.d / "gpu.png", 2, 2, gpu[:3] + [(101, 101, 101)])
        self.assertEqual("pass", self.cmp(palette=self.pal)["status"])
        # index 101 is the nearest: exact in the index domain
        self.frame([(10, 10, 10), (40, 40, 40), (70, 70, 70), (101, 101, 101)],
                   [10, 40, 70, 101], [0, 0, 0, 1], [0, 0, 0, 1])
        write_png(self.d / "gpu.png", 2, 2, [(10, 10, 10), (40, 40, 40), (70, 70, 70),
                                             (101, 101, 102)])
        r = self.cmp(palette=self.pal)
        self.assertEqual("pass", r["status"], r)
        self.assertEqual({"colour-table-blend": 1}, r["excluded"])

    def test_ties_are_allowed(self):
        pal = self.pal.copy()
        pal[100] = (99, 99, 99)                 # 99 twice: 98 and 100 are both 1 away
        pal[101] = (101, 101, 101)
        write_png(self.d / "gpu.png", 2, 2, [(10, 10, 10), (40, 40, 40), (70, 70, 70),
                                             (100, 100, 100)])
        self.frame([(10, 10, 10), (40, 40, 40), (70, 70, 70), (101, 101, 101)],
                   [10, 40, 70, 101], [0, 0, 0, 1], [0, 0, 0, 1])
        self.assertEqual("pass", self.cmp(palette=pal)["status"])

    def stack(self, layers, base=100):
        """A two-or-more-blend stack on pixel 3: the canvas index the compat
        tables give, the GPU colour the formulas give, and its blend log."""
        np = rp._np
        tabs = rp.compat_tables(self.pal)
        idx, rgb = base, self.pal[base].astype(np.int32)
        recs = []
        for bid, src in layers:
            recs.append((3, bid, src, idx))
            idx = int(tabs[bid][idx * 256 + src])
            rgb = rp._round8(rp.gpu_blend(bid, self.pal[src], rgb))
        return idx, tuple(int(v) for v in rgb), recs

    def write_log(self, recs):
        with open(self.d / "blend.log", "wb") as f:
            f.write(b"DS1BLOG1" + struct.pack("<I", len(recs)))
            for px, bid, src, dst in recs:
                f.write(struct.pack("<IBBBB", px, bid, src, dst, 0))

    def stacked_case(self, idx, gpu_rgb, recs, depth):
        gpu = [(10, 10, 10), (40, 40, 40), (70, 70, 70), gpu_rgb]
        write_png(self.d / "gpu.png", 2, 2, gpu)
        self.frame([(10, 10, 10), (40, 40, 40), (70, 70, 70), tuple(self.pal[idx])],
                   [10, 40, 70, idx], [0, 0, 0, 1], [0, 0, 0, depth])
        self.write_log(recs)
        return self.cmp(palette=self.pal, blend_log=self.d / "blend.log")

    def test_a_stack_replays_exactly_from_the_blend_log(self):
        idx, rgb, recs = self.stack([(1, 201), (4, 77), (8, 0)])
        bumped = (rgb[0] + 2, rgb[1], rgb[2])    # 2 off: within 3 blends' rounding
        r = self.stacked_case(idx, bumped, recs, 3)
        self.assertEqual("pass", r["status"], r)
        self.assertEqual(1, r["table"]["stacked"])

    def test_a_wrong_stacked_pixel_fails(self):
        idx, rgb, recs = self.stack([(1, 201), (4, 77)])
        # the GPU drew something else: 3 off after 2 blends
        r = self.stacked_case(idx, (rgb[0] + 3, rgb[1], rgb[2]), recs, 2)
        self.assertEqual("mismatch", r["status"])
        self.assertEqual({"5": 1}, r["table"]["stacked_reasons"])
        # the canvas holds an index the replayed tables do not give
        r = self.stacked_case(idx + 1, (rgb[0] + 3, rgb[1], rgb[2]), recs, 2)
        self.assertEqual({"4": 1}, r["table"]["stacked_reasons"])
        # a broken log: the second write replaced a different destination
        bad = [recs[0], (3, recs[1][1], recs[1][2], recs[1][3] + 1)]
        r = self.stacked_case(idx, (rgb[0] + 3, rgb[1], rgb[2]), bad, 2)
        self.assertEqual({"2": 1}, r["table"]["stacked_reasons"])
        # a table that is not a GPU-formula table
        r = self.stacked_case(idx, (rgb[0] + 3, rgb[1], rgb[2]),
                              [recs[0], (3, 255, recs[1][2], recs[1][3])], 2)
        self.assertEqual({"3": 1}, r["table"]["stacked_reasons"])
        # the log lacks the stack
        r = self.stacked_case(idx, (rgb[0] + 3, rgb[1], rgb[2]), recs[:1], 2)
        self.assertEqual({"1": 1}, r["table"]["stacked_reasons"])

    def test_stacked_pixels_without_a_log_are_unavailable(self):
        idx, rgb, recs = self.stack([(1, 201), (4, 77)])
        gpu = [(10, 10, 10), (40, 40, 40), (70, 70, 70), (rgb[0] + 3, rgb[1], rgb[2])]
        write_png(self.d / "gpu.png", 2, 2, gpu)
        self.frame([(10, 10, 10), (40, 40, 40), (70, 70, 70), tuple(self.pal[idx])],
                   [10, 40, 70, idx], [0, 0, 0, 1], [0, 0, 0, 2])
        self.assertEqual("unavailable", self.cmp(palette=self.pal)["status"])

    def test_without_a_palette_a_differing_table_pixel_is_unavailable(self):
        write_png(self.d / "gpu.png", 2, 2, [(10, 10, 10), (40, 40, 40), (70, 70, 70),
                                             (101, 101, 101)])
        self.frame([(10, 10, 10), (40, 40, 40), (70, 70, 70), (100, 100, 100)],
                   [10, 40, 70, 100], [0, 0, 0, 1], [0, 0, 0, 1])
        self.assertEqual("unavailable", self.cmp()["status"])

    def test_the_line_tag_is_excluded(self):
        self.frame([(10, 10, 10), (0, 0, 0), (70, 70, 70), (1, 1, 1)],
                   [10, 0, 70, 1], [0, 2, 0, 0], [0, 0, 0, 0])
        r = self.cmp(palette=self.pal)
        self.assertEqual("pass", r["status"])
        self.assertEqual({"editor-line-raster": 1}, r["excluded"])


class AttributionTests(_Base):
    """shipped render != all-switches render: each changed pixel goes to the
    rule whose chain step changed it first, and must satisfy its predicate."""

    def setUp(self):
        super().setUp()
        write_png(self.d / "compat.png", 2, 2, self.rgb)
        self.shipped = list(self.rgb)
        self.shipped[0] = (0, 0, 0)
        self.shipped[3] = (5, 5, 5)
        write_png(self.d / "sw.png", 2, 2, self.shipped)

    def dumps(self, cover=(2, 2, 2, 2), tags=(0, 0, 0, 0), cover_game=None, idx_game=(9, 2, 3, 8)):
        cg = cover_game or cover
        write_dump(self.d / "compat.idx", 2, 2, [1, 2, 3, 4], list(tags), cover=list(cover))
        write_dump(self.d / "s0.idx", 2, 2, [idx_game[0], 2, 3, 4], list(tags), cover=list(cg))
        write_dump(self.d / "sw.idx", 2, 2, list(idx_game), list(tags), cover=list(cg))

    def run_chain(self, rules=("wall-bin-row-up", "unit-bin-order"), zoom="1:1"):
        return self.cmp(compat_png=self.d / "compat.png", compat_dump=self.d / "compat.idx",
                        chain=[(rules[0], self.d / "s0.idx"), (rules[1], self.d / "sw.idx")],
                        zoom=zoom)

    def test_each_changed_pixel_is_counted_against_one_rule(self):
        self.dumps()
        r = self.run_chain()
        self.assertEqual("pass", r["status"], r)
        self.assertEqual({"wall-bin-row-up": 1, "unit-bin-order": 1}, r["excluded"])

    def test_an_order_rule_may_not_change_a_pixel_with_one_layer(self):
        self.dumps(cover=(1, 2, 2, 2))
        r = self.run_chain()
        self.assertEqual("mismatch", r["status"])
        self.assertEqual({"wall-bin-row-up": 1}, r["predicate_violations"])
        self.assertEqual(1, r["residual"])

    def test_an_order_rule_may_not_change_the_coverage(self):
        self.dumps(cover=(2, 2, 2, 2), cover_game=(3, 2, 2, 3))
        r = self.run_chain()
        # pixel 0 changes coverage at step 0; pixel 3's two steps both have 3
        self.assertEqual({"wall-bin-row-up": 1}, r["predicate_violations"])

    def test_a_table_rule_may_only_change_blended_pixels(self):
        self.dumps(tags=(1, 0, 0, 0))
        r = self.run_chain(rules=("blend-mode-tables", "shadow-tile-table"))
        self.assertEqual({"shadow-tile-table": 1}, r["predicate_violations"])
        self.assertEqual({"blend-mode-tables": 1}, r["excluded"])

    def test_the_shade_rule_needs_a_blend_on_one_side(self):
        self.dumps(tags=(0, 0, 0, 0))
        r = self.run_chain(rules=("cof-shadow-shear", "unit-bin-order"))
        self.assertEqual({"cof-shadow-shear": 1}, r["predicate_violations"])

    def test_the_index0_rule_needs_index_0_on_the_game_side(self):
        self.dumps(idx_game=(0, 2, 3, 8))
        r = self.run_chain(rules=("iso-floor-index0-transparent", "cof-mode-7-brighten"))
        self.assertEqual({"iso-floor-index0-transparent": 1}, r["excluded"])
        self.assertEqual({"cof-mode-7-brighten": 1}, r["predicate_violations"])

    def test_zoom_decimation_only_at_zoom_out(self):
        self.dumps()
        r = self.run_chain(rules=("zoom-decimation", "unit-bin-order"))
        self.assertEqual({"zoom-decimation": 1}, r["predicate_violations"])
        r = self.run_chain(rules=("zoom-decimation", "unit-bin-order"), zoom="1:4")
        self.assertEqual({}, r["predicate_violations"])

    def test_without_a_chain_the_changes_are_unattributed(self):
        self.dumps()
        r = self.cmp(compat_png=self.d / "compat.png", compat_dump=self.d / "compat.idx")
        self.assertEqual("mismatch", r["status"])
        self.assertEqual(2, r["excluded"]["unattributed"])
        self.assertEqual(2, r["residual"])

    def test_a_chain_that_does_not_end_at_the_shipped_render_fails(self):
        self.dumps()
        r = self.cmp(compat_png=self.d / "compat.png", compat_dump=self.d / "compat.idx",
                     chain=[("wall-bin-row-up", self.d / "s0.idx")])
        self.assertEqual("mismatch", r["status"])
        self.assertEqual("chain", r["stage"])

    def test_the_all_switches_frame_must_match_the_gpu_frame(self):
        self.dumps()
        bad = list(self.rgb)
        bad[1] = (99, 99, 99)
        write_png(self.d / "compat.png", 2, 2, bad)
        shipped = list(bad)
        shipped[0] = (0, 0, 0)
        shipped[3] = (5, 5, 5)
        write_png(self.d / "sw.png", 2, 2, shipped)
        r = self.run_chain()
        self.assertEqual("mismatch", r["status"])
        self.assertEqual([1, 0], r["first_diff"])


@NEEDS_NUMPY
class ReadRgbTests(unittest.TestCase):
    def test_24_bit_bottom_up_and_32_bit_top_down_bmps(self):
        rgb = [(1, 2, 3), (4, 5, 6), (7, 8, 9), (10, 11, 12), (13, 14, 15), (16, 17, 18)]
        with tempfile.TemporaryDirectory() as d:
            for bpp, top in ((24, False), (32, True)):
                p = Path(d) / f"x{bpp}.bmp"
                write_bmp(p, 3, 2, rgb, bpp=bpp, top_down=top)
                w, h, px = rp.read_rgb(p)
                self.assertEqual((3, 2), (w, h))
                self.assertEqual(bytes(v for t in rgb for v in t), px.tobytes(), f"{bpp}-bit")


class RecordTests(unittest.TestCase):
    def test_every_rule_is_described(self):
        for rule in rp.TAG_RULES.values():
            self.assertIn(rule, rp.CONTRACT_RULES)
        for rule in ("zoom-decimation", "light-mode-per-cell", "palshift-zero",
                     "hud-renderer-label"):
            self.assertIn(rule, rp.CONTRACT_RULES)
        for name, r in rp.CONTRACT_RULES.items():
            for k in ("class", "excludes", "why", "source"):
                self.assertTrue(r[k], f"{name}.{k}")

    def test_the_chain_is_exactly_the_compositor_switches(self):
        src = (ROOT / "src" / "render" / "map_sw.c").read_text(encoding="utf-8")
        block = src[src.index("s_compat_names[MAP_SW_COMPAT_COUNT]"):]
        block = block[:block.index("};")]
        names = re.findall(r'"([a-z0-9-]+)"', block)
        self.assertEqual(sorted(names), sorted(rp.CHAIN))
        self.assertEqual(len(set(rp.CHAIN)), len(rp.CHAIN))
        for rule in rp.CHAIN:
            self.assertEqual("switch", rp.CONTRACT_RULES[rule]["class"], rule)
            self.assertIn(rule, rp.RULE_PREDICATES)

    def test_exit_code(self):
        p = {"status": "pass"}
        m = {"status": "mismatch"}
        u = {"status": "unavailable"}
        self.assertEqual(0, rp.exit_code([p, p]))
        self.assertEqual(1, rp.exit_code([p, m, u]))
        self.assertEqual(2, rp.exit_code([p, u]))
        self.assertEqual(2, rp.exit_code([]))

    def test_case_records_are_sealed(self):
        c = rp.parity_case("act1_town", "headless", None, None, None,
                           extra={"status": "unavailable", "reason": "no game data"})
        self.assertEqual("act1_town", c["map"])
        self.assertEqual("unavailable", c["status"])
        self.assertEqual("1:1", c["zoom"])
        self.assertIn("digest", c)

    def test_the_gate_includes_a_map_with_out_of_bounds_objects(self):
        self.assertIn("act1_cave_oob", rp.GATE_MAPS)
        for m in rp.CORE_MAPS:
            self.assertIn(m, rp.GATE_MAPS)

    def test_markdown_table_lists_every_rule_column(self):
        cases = [dict(map="m", mode="headless", zoom="1:1", status="pass", stage=None,
                      compared=10, differing=2, residual=0,
                      excluded={"unit-bin-order": 2}, table={})]
        t = rp.markdown_table(cases)
        self.assertIn("unit-bin-order", t.splitlines()[0])
        self.assertIn("| m | headless | 1:1 | 12 | 2 | 2 |", t)

    def test_run_without_game_data_is_unavailable(self):
        with tempfile.TemporaryDirectory() as d:
            rc = rp.main(["run", "--exe", str(Path(d) / "ds1edit.exe"),
                          "--game-dir", str(Path(d) / "no-game"), "--out-dir", d,
                          "--maps", "act1_town"])
        self.assertEqual(2, rc)


class FakeLane:
    """Renders 2x2 frames: the GPU frame equals the all-switches frame; the
    shipped render differs at pixel 0 through the first chain rule."""

    def __init__(self, out, size=(2, 2)):
        self.out = out
        self.calls = []
        self.size = size
        self.disturbed = 0
        self.fail_gpu = 0

    def acquire(self):
        return {}

    def release(self, rts):
        pass

    def render(self, rts, renderer, map_name, zoom, mode, image, indices=None, env_extra=None):
        env = env_extra or {}
        compat = env.get(rp.COMPAT_ENV)
        self.calls.append((renderer, compat))
        w, h = self.size
        n = w * h
        base = [(10, 20, 30)] * n
        idx = [1] * n
        if renderer == "gpu" and self.fail_gpu:
            self.fail_gpu -= 1
            return False, SimpleNamespace(returncode=3, stdout="", stderr="crash")
        game_rule_on = compat is None or rp.CHAIN[0] not in compat.split(",")
        if renderer == "software" and compat != "all" and game_rule_on:
            base[0] = (0, 0, 0)
            idx[0] = 9
        if compat == "all" and self.disturbed:
            self.disturbed -= 1
            base[-1] = (255, 255, 255)          # a white status-line glyph
        write = write_png if str(image).endswith(".png") else \
            (lambda p, ww, hh, rgb: write_bmp(p, ww, hh, rgb))
        write(image, w, h, base)
        if indices is not None:
            write_dump(indices, w, h, idx, [0] * n, cover=[2] * n)
        if "DS1EDIT_SW_PALETTE_OUT" in env:
            Path(env["DS1EDIT_SW_PALETTE_OUT"]).write_bytes(bytes(range(256)) * 3)
        stdout = f'renderer: {renderer} (renderer = {renderer}, device "fake")\n'
        if compat:
            stdout += "map_sw: gpu-compat ...\n"
        return True, SimpleNamespace(returncode=0, stdout=stdout, stderr="")


@NEEDS_NUMPY
class RunCaseTests(unittest.TestCase):
    def test_a_case_renders_gpu_shipped_twice_compat_and_the_chain(self):
        with tempfile.TemporaryDirectory() as d:
            lane = FakeLane(Path(d))
            c = rp.run_case(lane, "act1_town", "1:1", "headless")
            self.assertEqual("pass", c["status"], c)
            self.assertEqual({rp.CHAIN[0]: 1}, c["excluded"])
            self.assertTrue(c["deterministic"])
            self.assertEqual(2, c["chain_steps"])     # step 0, then the shipped render
            self.assertEqual([("gpu", None), ("software", None), ("software", None),
                              ("software", "all"), ("software", ",".join(rp.CHAIN[1:]))],
                             lane.calls)
            self.assertEqual(1, len(c["attempts"]))
            self.assertFalse(list(Path(d).rglob("step*.idx")))   # steps are not kept

    def test_a_disturbed_window_is_rerun_and_every_attempt_is_kept(self):
        with tempfile.TemporaryDirectory() as d:
            lane = FakeLane(Path(d), size=(2, 120))
            lane.disturbed = 1
            c = rp.run_case(lane, "act1_cave", "1:1", "windowed")
            self.assertEqual("pass", c["status"], c)
            self.assertEqual(["status_line", None], [a["stage"] for a in c["attempts"]])

    def test_a_window_disturbed_every_time_fails(self):
        with tempfile.TemporaryDirectory() as d:
            lane = FakeLane(Path(d), size=(2, 120))
            lane.disturbed = 99
            c = rp.run_case(lane, "act1_cave", "1:1", "windowed")
            self.assertEqual("mismatch", c["status"])
            self.assertEqual("status_line", c["stage"])
            self.assertEqual(rp.WINDOWED_ATTEMPTS, len(c["attempts"]))

    def test_a_process_failure_is_never_retried(self):
        with tempfile.TemporaryDirectory() as d:
            lane = FakeLane(Path(d), size=(2, 120))
            lane.fail_gpu = 1
            c = rp.run_case(lane, "act1_cave", "1:1", "windowed")
            self.assertEqual("process", c["stage"])
            self.assertEqual(1, len(c["attempts"]))

    def test_the_oob_map_reports_its_out_of_bounds_pixels(self):
        with tempfile.TemporaryDirectory() as d:
            lane = FakeLane(Path(d))
            c = rp.run_case(lane, "act1_cave_oob", "1:1", "headless")
            self.assertIn("oob_pixels", c)
            self.assertIn(("software", None), lane.calls)


@NEEDS_NUMPY
class GameTruthTests(unittest.TestCase):
    def setUp(self):
        np = rp._np
        self.np = np
        rng = np.random.default_rng(7)
        self.lum = np.arange(256, dtype=float)                   # grey ramp
        self.rows = np.array([[(i * (L + 1)) // 32 for i in range(256)] for L in range(32)],
                             np.uint8)                           # row 31 = identity
        self.levels = np.zeros((256, 256), np.uint32)
        for L in range(32):
            self.levels[np.arange(256), self.rows[L]] |= np.uint32(1 << L)
        self.member = self.levels != 0
        self.world = rng.integers(40, 256, size=(300, 400), dtype=np.uint8)

    def test_register_finds_a_darkened_view(self):
        np = self.np
        crop = self.world[50:150, 70:230]
        L = np.clip((np.arange(160) // 6) + 8, 0, 31)           # a smooth light ramp
        game = np.stack([self.rows[L[x]][crop[:, x]] for x in range(160)], axis=1)
        r = rp.register(self.world, game, self.lum, self.member)
        self.assertEqual((70, 50), (r["x"], r["y"]))
        self.assertEqual(1.0, r["member"])

    def test_fit_light_recovers_flat_and_gouraud_blocks(self):
        np = self.np
        e = self.world[:80, :160]
        v, u = np.mgrid[0:80, 0:160]
        u = u / 160.0
        v = v / 80.0
        g = self.rows[20][e]
        cnt, ok, model = rp.fit_light(e, g, u, v, self.rows)
        self.assertEqual(("flat", 20), model)
        self.assertTrue(ok.all())
        model = ("gouraud", 18, 22, 25, 19)
        g = self.rows[rp.light_rows(model, u, v), e]
        cnt, ok, found = rp.fit_light(e, g, u, v, self.rows)
        self.assertEqual(e.size, cnt)
        self.assertEqual("gouraud", found[0])
        # a pixel the model cannot give stays out
        g = g.copy()
        g[5, 5] = (int(g[5, 5]) + 7) % 256
        cnt, ok, _ = rp.fit_light(e, g, u, v, self.rows)
        self.assertFalse(bool(ok[5, 5]))

    def test_classify_puts_every_pixel_in_one_rule(self):
        np = self.np
        h, w = 40, 60
        world = self.world.copy()
        for y0, y1, x0, x1 in ((10, 14, 10, 14), (20, 24, 40, 44), (33, 34, 50, 51),
                               (2, 6, 2, 6)):
            world[y0:y1, x0:x1] = 200
        noobj = world.copy()
        noobj[10:14, 10:14] = 41                                # an editor object here
        variant = world.copy()
        variant[2:6, 2:6] = 151                                 # another block here
        game = self.rows[29][world[0:h, 0:w]]                   # one flat light level
        game[2:6, 2:6] = self.rows[29][151]                     # the game's own variant
        game[10:14, 10:14] = 7                                  # object differs in game
        game[20:24, 40:44] = 3                                  # a unit the game animates
        changed = np.zeros((h, w), bool)
        changed[21, 41] = True
        changed[30, :] = True                                   # a raced row
        game[30, :] = 0
        game[33, 50] = 1                                        # nobody explains this one
        rects = {"ui": (0, 36, 8, 38)}
        saved = rp.GROUP_MIN
        rp.GROUP_MIN = 1
        self.addCleanup(setattr, rp, "GROUP_MIN", saved)
        res = rp.classify_game_frame(game, world, noobj, self.rows, (0, 0), (0, 0),
                                     rects=rects, panel_row=38, changed=changed,
                                     floor_variants=[variant])
        c = res["counts"]
        self.assertEqual(sum(c.values()), h * w)
        self.assertEqual(2 * w, c["ui-panel"])
        self.assertEqual(8 * 2, c["ui-elements"])
        self.assertEqual(w, c["capture-race-rows"])
        self.assertEqual(16, c["units-and-animated-objects"])
        self.assertEqual(16, c["random-block-variant"])
        self.assertEqual(16, c["game-units-and-animation"])
        self.assertEqual(1, c["residual"])
        self.assertTrue(c["game-lighting"] > 1000)

    def test_the_rules_collapse_on_a_wrong_view(self):
        np = self.np
        world = self.world.copy()
        game = self.rows[29][world[0:40, 0:60]]
        right = rp.classify_game_frame(game, world, world, self.rows, (0, 0), (0, 0),
                                       rects={}, panel_row=40)["counts"]
        wrong = rp.classify_game_frame(game, world, world, self.rows, (0, 0), (37, 11),
                                       rects={}, panel_row=40)["counts"]
        self.assertEqual(40 * 60, right["exact"] + right["game-lighting"])
        self.assertTrue(wrong["exact"] + wrong["game-lighting"] < 0.2 * 40 * 60, wrong)

    def test_capture_digests_are_checked(self):
        with tempfile.TemporaryDirectory() as d:
            for key, (name, size, _sha) in rp.GAME_CAPTURE.items():
                (Path(d) / name).write_bytes(bytes(size))
            with self.assertRaisesRegex(ValueError, "hash"):
                rp.load_game_capture(d)

    def test_game_truth_without_the_capture_is_unavailable(self):
        with tempfile.TemporaryDirectory() as d:
            rec = rp.game_truth(Path(d) / "ds1edit.exe", {}, Path(d) / "out",
                                capture_dir=Path(d) / "none")
        self.assertEqual("unavailable", rec["status"])
        self.assertIn("digest", rec)


if __name__ == "__main__":
    unittest.main()
