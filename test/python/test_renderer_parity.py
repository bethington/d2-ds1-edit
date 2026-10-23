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


def write_dump(path, w, h, indices, tags=None):
    with open(path, "wb") as f:
        f.write(b"DS1IDX1\0" + struct.pack("<II", w, h) + bytes([1 if tags else 0]))
        f.write(bytes(indices))
        if tags:
            f.write(bytes(tags))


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


class _Base(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.d = Path(self.tmp.name)
        self.rgb = [(10, 20, 30), (40, 50, 60), (70, 80, 90), (1, 2, 3)]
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
        self.assertEqual(1, r["differing"])
        self.assertEqual(1, r["residual"])
        self.assertEqual([1, 1], r["first_diff"])

    def test_tagged_pixels_are_excluded_by_their_named_rule(self):
        rgb = list(self.rgb)
        rgb[1] = (36, 46, 56)       # table pixel, 4 off: within both bounds
        rgb[2] = (0, 0, 0)          # line pixel
        write_png(self.d / "sw.png", 2, 2, rgb)
        write_dump(self.d / "sw.idx", 2, 2, [1, 2, 3, 4], [0, 1, 2, 0])
        r = self.cmp()
        self.assertEqual("pass", r["status"])
        self.assertEqual(2, r["compared"])
        self.assertEqual({"colour-table-blend": 1, "editor-line-raster": 1}, r["excluded"])
        self.assertEqual(4, r["table"]["max"])

    def test_a_table_pixel_beyond_the_bound_is_a_mismatch(self):
        rgb = list(self.rgb)
        rgb[2] = (0, 0, 0)          # 90 off
        write_png(self.d / "sw.png", 2, 2, rgb)
        write_dump(self.d / "sw.idx", 2, 2, [1, 2, 3, 4], [0, 0, 1, 0])
        r = self.cmp()
        self.assertEqual("mismatch", r["status"])
        self.assertEqual(1, r["residual"])
        self.assertEqual([0, 1], r["first_diff"])
        self.assertEqual(90, r["table"]["max"])

    def test_the_table_mean_bound(self):
        rgb = [(v[0] - 10, v[1] - 10, v[2] - 10) for v in self.rgb[:3]] + [self.rgb[3]]
        write_png(self.d / "sw.png", 2, 2, rgb)
        write_dump(self.d / "sw.idx", 2, 2, [1, 2, 3, 4], [1, 1, 1, 0])
        r = self.cmp()
        self.assertEqual("mismatch", r["status"])
        self.assertEqual("table_bound", r["stage"])
        self.assertEqual(0, r["residual"])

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


class AttributionTests(_Base):
    """shipped render != all-switches render: each changed pixel goes to the
    rule whose chain step changed it first."""

    def setUp(self):
        super().setUp()
        # the GPU frame is the all-switches frame; the shipped one differs at 0 and 3
        write_png(self.d / "compat.png", 2, 2, self.rgb)
        write_dump(self.d / "compat.idx", 2, 2, [1, 2, 3, 4], [0, 0, 0, 0])
        shipped = list(self.rgb)
        shipped[0] = (0, 0, 0)
        shipped[3] = (5, 5, 5)
        write_png(self.d / "sw.png", 2, 2, shipped)
        write_dump(self.d / "sw.idx", 2, 2, [9, 2, 3, 8], [0, 0, 0, 0])
        write_dump(self.d / "s0.idx", 2, 2, [9, 2, 3, 4])        # rule A changes pixel 0
        write_dump(self.d / "s1.idx", 2, 2, [9, 2, 3, 8])        # rule B changes pixel 3

    def test_each_changed_pixel_is_counted_against_one_rule(self):
        r = self.cmp(compat_png=self.d / "compat.png", compat_dump=self.d / "compat.idx",
                     chain=[("wall-bin-row-up", self.d / "s0.idx"),
                            ("unit-bin-order", self.d / "s1.idx")])
        self.assertEqual("pass", r["status"], r)
        self.assertEqual(2, r["differing"])
        self.assertEqual({"wall-bin-row-up": 1, "unit-bin-order": 1}, r["excluded"])
        self.assertEqual(0, r["residual"])

    def test_without_a_chain_the_changes_are_unattributed(self):
        r = self.cmp(compat_png=self.d / "compat.png", compat_dump=self.d / "compat.idx")
        self.assertEqual("mismatch", r["status"])
        self.assertEqual(2, r["excluded"]["unattributed"])
        self.assertEqual(2, r["residual"])

    def test_a_chain_that_does_not_end_at_the_shipped_render_fails(self):
        r = self.cmp(compat_png=self.d / "compat.png", compat_dump=self.d / "compat.idx",
                     chain=[("wall-bin-row-up", self.d / "s0.idx")])
        self.assertEqual("mismatch", r["status"])
        self.assertEqual("chain", r["stage"])

    def test_the_all_switches_frame_must_match_the_gpu_frame(self):
        bad = list(self.rgb)
        bad[1] = (99, 99, 99)       # an exact pixel the switches did not reproduce
        write_png(self.d / "compat.png", 2, 2, bad)
        shipped = list(bad)
        shipped[0] = (0, 0, 0)
        shipped[3] = (5, 5, 5)
        write_png(self.d / "sw.png", 2, 2, shipped)
        r = self.cmp(compat_png=self.d / "compat.png", compat_dump=self.d / "compat.idx",
                     chain=[("wall-bin-row-up", self.d / "s0.idx"),
                            ("unit-bin-order", self.d / "s1.idx")])
        self.assertEqual("mismatch", r["status"])
        self.assertEqual(1, r["residual"])
        self.assertEqual([1, 0], r["first_diff"])

    def test_the_pure_python_path_agrees(self):
        kw = dict(compat_png=self.d / "compat.png", compat_dump=self.d / "compat.idx",
                  chain=[("wall-bin-row-up", self.d / "s0.idx"),
                         ("unit-bin-order", self.d / "s1.idx")])
        fast = self.cmp(**kw)
        saved = rp._np
        rp._np = None
        try:
            slow = self.cmp(**kw)
            write_dump(self.d / "t.idx", 2, 2, [1, 2, 3, 4], [0, 1, 2, 0])
            rgb = list(self.rgb)
            rgb[1] = (36, 46, 56)
            rgb[2] = (0, 0, 0)
            write_png(self.d / "t.png", 2, 2, rgb)
            slow_t = rp.compare(self.d / "gpu.png", self.d / "t.png", self.d / "t.idx")
        finally:
            rp._np = saved
        fast_t = rp.compare(self.d / "gpu.png", self.d / "t.png", self.d / "t.idx")
        for a, b in ((fast, slow), (fast_t, slow_t)):
            for k in ("status", "differing", "residual", "excluded", "compared"):
                self.assertEqual(a[k], b[k], k)
            self.assertEqual(a["table"]["max"], b["table"]["max"])


class ReadRgbTests(unittest.TestCase):
    def test_24_bit_bottom_up_and_32_bit_top_down_bmps(self):
        rgb = [(1, 2, 3), (4, 5, 6), (7, 8, 9), (10, 11, 12), (13, 14, 15), (16, 17, 18)]
        with tempfile.TemporaryDirectory() as d:
            for bpp, top in ((24, False), (32, True)):
                p = Path(d) / f"x{bpp}.bmp"
                write_bmp(p, 3, 2, rgb, bpp=bpp, top_down=top)
                w, h, px = rp.read_rgb(p)
                self.assertEqual((3, 2), (w, h))
                flat = bytes(px.tobytes() if hasattr(px, "tobytes") else px)
                self.assertEqual(bytes(v for t in rgb for v in t), flat, f"{bpp}-bit")


class RecordTests(unittest.TestCase):
    def test_every_rule_is_described(self):
        for rule in rp.TAG_RULES.values():
            self.assertIn(rule, rp.CONTRACT_RULES)
        for rule in ("zoom-decimation", "light-mode-per-cell", "palshift-zero"):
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

    def test_markdown_table_lists_every_rule_column(self):
        cases = [dict(map="m", mode="headless", zoom="1:1", status="pass", stage=None,
                      compared=10, differing=2, residual=0,
                      excluded={"unit-bin-order": 2}, table={"max": 0, "mean": 0})]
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

    def __init__(self, out):
        self.out = out
        self.calls = []

    def acquire(self):
        return {}

    def release(self, rts):
        pass

    def render(self, rts, renderer, map_name, zoom, mode, image, indices=None, compat=None,
               zoom_low=None):
        self.calls.append((renderer, compat) if zoom_low is None else (renderer, compat, zoom_low))
        base = [(10, 20, 30), (40, 50, 60), (70, 80, 90), (1, 2, 3)]
        idx = [1, 2, 3, 4]
        hw_zoom = mode == "windowed" and zoom not in ("1:1", "2:1")
        if hw_zoom and (renderer == "gpu" or zoom_low == "x"):
            base[1] = (41, 51, 61)      # the GPU took the low texel on x here
        game_rule_on = compat is None or rp.CHAIN[0] not in compat.split(",")
        if renderer == "software" and compat != "all" and game_rule_on:
            base[0] = (0, 0, 0)
            idx[0] = 9
        write = write_png if str(image).endswith(".png") else \
            (lambda p, w, h, rgb: write_bmp(p, w, h, rgb))
        write(image, 2, 2, base)
        if indices is not None:
            write_dump(indices, 2, 2, idx, [0, 0, 0, 0])
        stdout = f'renderer: {renderer} (renderer = {renderer}, device "fake")\n'
        if compat:
            stdout += "map_sw: gpu-compat ...\n"
        return True, SimpleNamespace(returncode=0, stdout=stdout, stderr="")


class RunCaseTests(unittest.TestCase):
    def test_a_case_renders_gpu_shipped_twice_compat_and_the_chain(self):
        with tempfile.TemporaryDirectory() as d:
            lane = FakeLane(Path(d))
            c = rp.run_case(lane, "act1_town", "1:1", "headless")
            self.assertEqual("pass", c["status"], c)
            self.assertEqual({rp.CHAIN[0]: 1}, c["excluded"])
            self.assertTrue(c["deterministic"])
            self.assertEqual(1, c["chain_steps"])     # step 0 already equals the shipped render
            self.assertEqual([("gpu", None), ("software", None), ("software", None),
                              ("software", "all"), ("software", ",".join(rp.CHAIN[1:]))],
                             lane.calls)
            self.assertFalse(list(Path(d).rglob("step*.idx")))   # steps are not kept

    def test_windowed_zoom_out_checks_the_texel_boundary_variants(self):
        with tempfile.TemporaryDirectory() as d:
            lane = FakeLane(Path(d))
            c = rp.run_case(lane, "act1_cave", "1:4", "windowed")
            self.assertEqual("pass", c["status"], c)
            self.assertNotIn("deterministic", c)
            self.assertEqual([("software", "all", v) for v in rp.ZOOM_VARIANTS],
                             lane.calls[-3:])
            self.assertEqual(1, c["zoom_check"]["boundary_texel"])
            self.assertEqual(0, c["zoom_check"]["unverified"])
            self.assertEqual(1, c["excluded"]["zoom-decimation"])


class ZoomVariantTests(_Base):
    def setUp(self):
        super().setUp()
        write_png(self.d / "sw.png", 2, 2, self.rgb)
        write_dump(self.d / "sw.idx", 2, 2, [1, 2, 3, 4], [0, 0, 0, 0])
        write_png(self.d / "v.png", 2, 2, self.rgb)

    def test_pixels_no_variant_explains_are_bounded(self):
        gpu = list(self.rgb)
        gpu[0] = (99, 99, 99)       # 1 of 4 pixels unverified: 25 % > the bound
        write_png(self.d / "gpu.png", 2, 2, gpu)
        r = self.cmp(variants=[self.d / "v.png"])
        self.assertEqual("mismatch", r["status"])
        self.assertEqual("zoom_bound", r["stage"])
        self.assertEqual(1, r["zoom_check"]["unverified"])
        self.assertEqual(0, r["residual"])

    def test_a_far_table_pixel_counts_as_unverified_zoom(self):
        write_dump(self.d / "sw.idx", 2, 2, [1, 2, 3, 4], [1, 0, 0, 0])
        gpu = list(self.rgb)
        gpu[0] = (200, 200, 200)    # 190 off a table pixel: the hardware took another texel
        write_png(self.d / "gpu.png", 2, 2, gpu)
        r = self.cmp(variants=[self.d / "v.png"])
        self.assertEqual(0, r["residual"])
        self.assertEqual(1, r["zoom_check"]["unverified"])

    def test_without_numpy_variants_are_unavailable(self):
        saved = rp._np
        rp._np = None
        try:
            r = self.cmp(variants=[self.d / "v.png"])
        finally:
            rp._np = saved
        self.assertEqual("unavailable", r["status"])


class StatusLineLane(FakeLane):
    """A 2 x 120 window whose first all-switches render saw a stray key: its
    status line (the bottom rows) differs."""

    def __init__(self, out):
        super().__init__(out)
        self.disturbed = 1

    def render(self, rts, renderer, map_name, zoom, mode, image, indices=None, compat=None,
               zoom_low=None):
        self.calls.append((renderer, compat))
        rgb = [(10, 20, 30)] * 240
        if compat == "all" and self.disturbed:
            self.disturbed -= 1
            rgb[-1] = (255, 255, 255)   # a white status-line glyph
        write_png(image, 2, 120, rgb)
        if indices is not None:
            write_dump(indices, 2, 120, [1] * 240, [0] * 240)
        stdout = f'renderer: {renderer} (renderer = {renderer}, device "fake")\n'
        if compat:
            stdout += "map_sw: gpu-compat ...\n"
        return True, SimpleNamespace(returncode=0, stdout=stdout, stderr="")


class RetryTests(unittest.TestCase):
    def test_a_disturbed_window_is_rerun(self):
        with tempfile.TemporaryDirectory() as d:
            lane = StatusLineLane(Path(d))
            c = rp.run_case(lane, "act1_cave", "1:1", "windowed")
            self.assertEqual("pass", c["status"], c)
            self.assertEqual(2, c["attempts"])

    def test_a_window_disturbed_every_time_fails(self):
        with tempfile.TemporaryDirectory() as d:
            lane = StatusLineLane(Path(d))
            lane.disturbed = 99
            c = rp.run_case(lane, "act1_cave", "1:1", "windowed")
            self.assertEqual("mismatch", c["status"])
            self.assertEqual("status_line", c["stage"])
            self.assertEqual(rp.WINDOWED_ATTEMPTS, c["attempts"])


@unittest.skipIf(rp._np is None, "the game-truth check needs numpy")
class GameTruthTests(unittest.TestCase):
    def setUp(self):
        np = rp._np
        self.np = np
        rng = np.random.default_rng(7)
        self.lum = np.arange(256, dtype=float)                   # grey ramp
        self.dark = [np.array([(i * L) // 32 for i in range(256)], np.uint8)
                     for L in range(1, 33)]
        self.member = np.zeros((256, 256), bool)
        self.member[np.arange(256), np.arange(256)] = True
        for r in self.dark:
            self.member[np.arange(256), r] = True
        self.world = rng.integers(40, 256, size=(300, 400), dtype=np.uint8)

    def test_register_finds_a_darkened_view(self):
        np = self.np
        crop = self.world[50:150, 70:230]
        L = np.clip((np.arange(160) // 6) + 8, 1, 32)          # a smooth light ramp
        game = np.stack([self.dark[L[x] - 1][crop[:, x]] for x in range(160)], axis=1)
        r = rp.register(self.world, game, self.lum, self.member)
        self.assertEqual((70, 50), (r["x"], r["y"]))
        self.assertEqual(1.0, r["member"])

    def test_classify_puts_every_pixel_in_one_rule(self):
        np = self.np
        h, w = 40, 60
        world = self.world.copy()
        for y0, y1, x0, x1 in ((10, 14, 10, 14), (20, 24, 40, 44), (33, 34, 50, 51)):
            world[y0:y1, x0:x1] = 200        # no darkness row of 200 is 1, 3 or 7
        noobj = world.copy()
        noobj[10:14, 10:14] = 41                                # an editor object here
        game = world[0:h, 0:w].copy()
        game[0:5, 30:40] = self.dark[9][game[0:5, 30:40]]       # lit by the game
        game[10:14, 10:14] = 7                                  # object differs in game
        game[20:24, 40:44] = 3                                  # a unit the game animates
        changed = np.zeros((h, w), bool)
        changed[21, 41] = True
        changed[30, :] = True                                   # a raced row
        game[30, :] = 0
        game[33, 50] = 1                                        # nobody explains this one
        rects = {"ui": (0, 36, 8, 38)}
        res = rp.classify_game_frame(game, world, noobj, self.member, (0, 0), (0, 0),
                                     rects=rects, panel_row=38, changed=changed)
        c = res["counts"]
        self.assertEqual(sum(c.values()), h * w)
        self.assertEqual(2 * w, c["ui-panel"])
        self.assertEqual(8 * 2, c["ui-elements"])
        self.assertEqual(w, c["capture-race-rows"])
        self.assertEqual(16, c["units-and-animated-objects"])
        self.assertEqual(16, c["game-units-and-animation"])
        self.assertEqual(1, c["residual"])
        self.assertTrue(c["game-lighting"] > 0)
        self.assertEqual(c["random-block-variant"], 0)

    def test_capture_digests_are_checked(self):
        with tempfile.TemporaryDirectory() as d:
            for key, (name, size, _sha) in rp.GAME_CAPTURE.items():
                (Path(d) / name).write_bytes(bytes(size))
            with self.assertRaisesRegex(ValueError, "hash"):
                rp.load_game_capture(d)
            (Path(d) / "dark49.bin").write_bytes(b"short")
            with self.assertRaises(ValueError):
                rp.load_game_capture(d)

    def test_game_truth_without_the_capture_is_unavailable(self):
        with tempfile.TemporaryDirectory() as d:
            rec = rp.game_truth(Path(d) / "ds1edit.exe", {}, Path(d) / "out",
                                capture_dir=Path(d) / "none")
        self.assertEqual("unavailable", rec["status"])
        self.assertIn("digest", rec)


if __name__ == "__main__":
    unittest.main()
