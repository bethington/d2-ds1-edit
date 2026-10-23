"""Software-renderer parity with the GPU path (spec phase 1 gate, part 1).

For each map, zoom and mode, from private windowed-only runtimes that differ
only in `renderer =` (sw_runtime.build), render:

* the GPU path;
* the software path as it ships (the game's behaviour), twice at 1:1 to show
  it is deterministic, dumping its palette indices, tag plane and coverage
  planes (DS1EDIT_SW_COVERAGE=1: layers written per pixel, blends stacked
  since the last opaque write);
* the software path with every GPU-compatibility switch on
  (DS1EDIT_SW_GPU_COMPAT=all, map_sw.h), which also writes the presented
  palette (DS1EDIT_SW_PALETTE_OUT);
* when the two software renders differ, a chain of renders that gives the
  game's behaviour back one rule at a time (CHAIN order).

Headless is ``--headless`` (the whole map); windowed (never fullscreen) is
``--selftest=60 --deterministic`` (keyboard and mouse ignored) with a
``--selftest-shot`` and, for the software path, ``--selftest-indices``.
Zooms 2:1 .. 1:16, exact at every zoom: the GPU path samples minified
bitmaps at texel centres (a5_src_bias) and the all-switches render does the
same (SC_ZOOM_CENTRE).

Verdict per case. Every pixel where the GPU frame and the shipped software
frame differ must be explained by a named rule (CONTRACT_RULES), counted per
rule; anything else is the residual and fails the case:

* a pixel the rules change (shipped != all-switches render) is counted
  against the first rule of the chain whose step changes it, and that
  change must satisfy the rule's predicate (RULE_PREDICATES): an order-only
  rule may only change a pixel covered by two or more layers with the same
  coverage in both renders, a table rule only a pixel blended through a
  table in both; a violation is residual;
* the all-switches frame must equal the GPU frame exactly, except
  - a pixel blended through a colour table (tag 1): with one blend over an
    opaque pixel its index must be a nearest palette entry to the GPU's RGB
    (ties allowed); with a stack of n blends its max-channel |RGB| error
    must stay within n x R, R the palette's quantisation radius over the GPU
    blend formulas (computed from the palette, not fitted);
  - a pixel drawn by canvas_line (tag 2: editor-line-raster);
  - the HUD's renderer label (hud-renderer-label).

Local lane: needs the vanilla 1.13c install (sw_runtime.DEFAULT_GAME_DIR).

    python -m scripts.equivalence.renderer_parity run --exe bin/ds1edit.exe \\
        --out-dir tmp/sw-parity

Exit 0 when every case passed; 1 when any mismatched; 2 when anything was
unavailable (and nothing mismatched).
"""

from __future__ import annotations

import argparse
import concurrent.futures
import hashlib
import json
import re
import struct
import sys
import threading
import time
from pathlib import Path
from typing import Optional

REPO_ROOT = Path(__file__).resolve().parents[2]
if str(REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(REPO_ROOT))

from scripts.equivalence import contracts as C  # noqa: E402
from scripts.equivalence import sw_runtime as SW  # noqa: E402

try:
    import numpy as _np
except ImportError:  # pragma: no cover - the comparison needs numpy
    _np = None

SCHEMA = "ds1edit.renderer-parity/3"
CORE_MAPS = ("act1_town", "act1_cave", "act2_desert", "act3_jungle", "act4_fortress",
             "act5_town")
#: Maps the gate adds to the core six: a vanilla DS1 with objects outside the
#: map (3 of them: x or y beyond width*5 / height*5), so out-of-bounds sprites
#: are compared too. (lvltype, lvlprest def, DS1) as in assets/*.ini.
EXTRA_MAPS = {"act1_cave_oob": ("3", "92", "assets/tiles/ACT1/CAVES/caveEdown2.ds1")}
GATE_MAPS = CORE_MAPS + tuple(EXTRA_MAPS)
ZOOMS = ("2:1", "1:1", "1:2", "1:4", "1:8", "1:16")
MODES = ("headless", "windowed")
SELFTEST_FRAMES = 60
COMPAT_ENV = "DS1EDIT_SW_GPU_COMPAT"
STATUSES = C.STATUSES

#: The HUD label the editor draws on the top status line ("render=gpu" /
#: "render=sw"): it differs by design between the two paths.
HUD_LABEL_RECT = (582, 0, 670, 10)          # x0, y0, x1, y1, end-exclusive

#: The fidelity rules with a GPU-compatibility switch (map_sw.h), in the order
#: the attribution chain gives their game behaviour back.
CHAIN = (
    "wall-bin-row-up",
    "unit-bin-order",
    "editor-layer-order-prop1",
    "zoom-decimation",
    "shadow-tile-table",
    "cof-shadow-level",
    "cof-shadow-shear",
    "blend-mode-tables",
    "floor-level-objects-in-shadow-pass",
    "floor-level-objects-no-shadow",
    "shadow-tile-bin-order",
    "editor-pass1-interleave",
    "floor-layer-major",
    "roof-layer-major",
    "iso-floor-index0-transparent",
    "cof-mode-7-brighten",
    "selection-tint-cm-trans",
)

#: What each rule may change, checked per pixel between its two chain steps.
ORDER = "order"     # covered by >= 2 layers, same coverage in both renders
TABLE = "table"     # blended through a table (tag 1) in both renders
SHADE = "shade"     # blended (tag 1) in at least one of them: a shadow's shape
INDEX0 = "index0"   # index 0 in the game-side render (an opaque floor index 0)
ZOOM = "zoom"       # only at 1:2 .. 1:16
RULE_PREDICATES = {
    "editor-pass1-interleave": ORDER, "editor-layer-order-prop1": ORDER,
    "floor-layer-major": ORDER, "roof-layer-major": ORDER, "wall-bin-row-up": ORDER,
    "unit-bin-order": ORDER, "shadow-tile-bin-order": ORDER,
    "floor-level-objects-in-shadow-pass": ORDER,
    "shadow-tile-table": TABLE, "cof-shadow-level": TABLE, "blend-mode-tables": TABLE,
    "selection-tint-cm-trans": TABLE,
    "cof-shadow-shear": SHADE, "floor-level-objects-no-shadow": SHADE,
    "cof-mode-7-brighten": SHADE,
    "iso-floor-index0-transparent": INDEX0,
    "zoom-decimation": ZOOM,
}


def _rule(cls: str, excludes: str, why: str, source: str) -> dict:
    return {"class": cls, "excludes": excludes, "why": why, "source": source}


_SWITCH = "switch"         # counted exactly through its map_sw compat switch
CONTRACT_RULES = {
    # --- fidelity rules: the software path follows the game, the GPU path does not
    "editor-pass1-interleave": _rule(
        _SWITCH, "pixels where a later cell's lower wall or a cell's shadow tile is drawn "
        "over another cell's floor (or under it) in a different order (order predicate)",
        "the game draws every lower wall, then every floor, then the shadow pass; the GPU "
        "path draws lower wall, floors and shadow tiles cell by cell",
        "D2Client 0x6fb3b110; map_sw.c header"),
    "editor-layer-order-prop1": _rule(
        _SWITCH, "pixels where two layers of one cell overlap and prop1 orders them "
        "differently from the layer index (order predicate)",
        "the game draws a cell's floor and wall layers by layer index; the editor's GPU "
        "path sorts them by prop1", "D2Client 0x6fb2a340; map_sw.c header"),
    "roof-layer-major": _rule(
        _SWITCH, "pixels where roofs of different layers and cells overlap (order "
        "predicate)", "the game draws roof layer 1 across the view, then 2, 3, 4; the GPU "
        "path draws roofs cell by cell", "D2Client 0x6fac3a00"),
    "floor-layer-major": _rule(
        _SWITCH, "pixels where a cell's second floor layer and a later cell's first "
        "overlap (order predicate)", "the game draws floors layer by layer across the room "
        "(the DS1 taken as one room); the GPU path cell by cell", "D2Client 0x6fac4050"),
    "iso-floor-index0-transparent": _rule(
        _SWITCH, "index-0 pixels inside an isometric floor block (index-0 predicate)",
        "the game writes every pixel of an isometric floor block, index 0 included; the "
        "GPU path treats index 0 as transparent", "D2Gfx 0x6fa893e0"),
    "wall-bin-row-up": _rule(
        _SWITCH, "pixels where an object (or unit shadow) of cell (c, r) and a wall (or "
        "shadow tile) of cell (c, r + 1) overlap (order predicate)", "the game bins walls "
        "and shadow tiles one row up (D2Common 10512), so bin (c, r) draws the walls of "
        "cell (c, r + 1) before the objects of cell (c, r); the GPU path draws a tile's "
        "walls, then that tile's objects. Named by this gate (Task 13)",
        "map_sw_tile_bin; Task 9"),
    "shadow-tile-bin-order": _rule(
        _SWITCH, "pixels where a shadow tile and a unit shadow of a different bin overlap "
        "(order predicate)", "the game's shadow pass is per bin, its shadow tiles before "
        "its units; the GPU path draws every shadow tile (pass 1) before any object shadow "
        "(pass 2)", "D2Client 0x6fb2a5d0 / 0x6fb4f270 (traced)"),
    "unit-bin-order": _rule(
        _SWITCH, "pixels where two objects of one tile overlap (order predicate)",
        "the game keeps a bin's units in insertion order (the DS1's object order); the "
        "GPU path sorts them by sub-tile (drawing_order)", "D2Client 0x6fb2a500"),
    "floor-level-objects-in-shadow-pass": _rule(
        _SWITCH, "pixels where a floor-level (orderflag 1) object and a shadow of a later "
        "bin overlap (order predicate)", "the game draws floor-level units in the shadow "
        "pass, per bin; the GPU path draws every shadow, then every orderflag 1 object",
        "D2Client 0x6fb2a5d0"),
    "floor-level-objects-no-shadow": _rule(
        _SWITCH, "the shadow pixels of floor-level objects (shade predicate)",
        "the game queues no shadow for a floor-level unit; the GPU path draws one",
        "D2Client 0x6fb2a5d0"),
    "cof-shadow-shear": _rule(
        _SWITCH, "unit-shadow pixels: the sprite's own shape on the GPU path, the game's "
        "half-height sheared shadow here (shade predicate)", "the game's unit shadow "
        "geometry", "D2CMP 0x6fe1fec0"),
    "cof-shadow-level": _rule(
        _SWITCH, "unit-shadow pixels darkened by a different amount (table predicate)",
        "the game darkens through darkness level 8; the GPU path tints black at "
        "1 - L/32, L = trans_a ? 28 : 10", "PL2 0x3500 column 0; renderer-113c.json"),
    "shadow-tile-table": _rule(
        _SWITCH, "shadow-tile pixels in the default display mode 3 (table predicate)",
        "the game draws shadow tiles through alpha75; the GPU path at 50 % alpha",
        "DrawShadowTile, PL2 0x3500"),
    "blend-mode-tables": _rule(
        _SWITCH, "pixels of translucent COF layers, trans_b 0-4 and 6 (table predicate)",
        "the game blends through the D2CMP tables; the GPU path through Allegro blenders "
        "that approximate each mode", "D2CMP tables 0x23500, 0x13500, 0x3500, add, mul, "
        "0x5B500"),
    "cof-mode-7-brighten": _rule(
        _SWITCH, "pixels of trans_b 7 layers (shade predicate)", "the game's hovered-unit "
        "brighten; the GPU path draws trans_b 7 opaque", "renderer-113c.json draw_modes"),
    "zoom-decimation": _rule(
        _SWITCH, "at 1:2 .. 1:16, pixels whose source texel differs (zoom predicate)",
        "the GPU path draws 1:1 bitmaps scaled down and samples each destination pixel's "
        "centre texel N*k + N/2 (measured: not bilinear; the windowed GPU now gets a half-"
        "texel source offset so no coordinate lands on a texel boundary, a5_src_bias); "
        "the software copies keep source pixel N*k (index_buf_scale_down). The switch "
        "samples the centre (SC_ZOOM_CENTRE)", "spritecache.h, ui/compat.h"),
    "selection-tint-cm-trans": _rule(
        _SWITCH, "pixels of the selected / flagged cells (windowed: the tile under the "
        "pinned mouse) (table predicate)", "the software path tints through CM_TRANS, "
        "floor((src + dst) / 2) snapped; the GPU path draws a5_alpha_tint(0.5), "
        "0.5 src + 0.5 dst rounded", "Task 9 ruling; ui/compat.h"),
    # --- comparison rules
    "colour-table-blend": _rule(
        "checked", "pixels the canvas wrote through a colour table (tag 1) where the "
        "all-switches frame differs from the GPU frame",
        "the GPU blends RGB continuously; a table snaps each blend to the palette. One "
        "blend over an opaque pixel (depth plane 1): the index must be a nearest palette "
        "entry (ties allowed) to the GPU's RGB or to a colour within 1 per channel of it "
        "(the GPU rounds its float result to 8 bits, the table rounded the exact "
        "formula: the two roundings are at most 1 apart); the tint alphas are the 8-bit "
        "values the blender sees (0.5 -> 128/255). A stack of n blends is replayed "
        "exactly from the blend log (DS1EDIT_SW_BLEND_LOG: every table write's id, "
        "source and replaced destination): the log must chain from the opaque pixel "
        "to the canvas index through the GPU-formula tables, and the GPU formulas "
        "applied in the same order to the same sources must give the GPU's RGB within "
        "one 8-bit rounding per blend (n); anything else is residual",
        "test_render_blit, test_render_sw_tables, test_render_map_sw*"),
    "editor-line-raster": _rule(
        "exclusion", "pixels written by canvas_line (tag 2): unknown-tile markers, grid",
        "Bresenham versus the GPU line rasterizer; editor overlays only",
        "test_render_canvas"),
    "hud-renderer-label": _rule(
        "exclusion", "windowed: pixels of the top status line's renderer label "
        "(HUD_LABEL_RECT, 88 x 10), which reads render=gpu on one path and render=sw on "
        "the other", "maintainer request: the HUD names the active renderer",
        "render_select_hud_label"),
    "palshift-zero": _rule(
        "reported", "nothing: a COF pixel palette-shifted onto index 0 is transparent on "
        "the software path and shows up as a residual pixel",
        "index 0 is the seam's transparency key", "first_diff of the case"),
    "light-mode-per-cell": _rule(
        "not-exercised", "nothing: parity runs in tile mode (MOD_T), never MOD_L",
        "night mode lights per cell here, per corner on the GPU path",
        "test_render_map_sw light tests"),
}
TAG_RULES = {1: "colour-table-blend", 2: "editor-line-raster"}


# ---- reading ---------------------------------------------------------------

def read_dump(path) -> tuple:
    """(w, h, indices, tags or None): the DS1IDX1 dump, coverage planes skipped."""
    data = Path(path).read_bytes()
    if len(data) < 17 or data[:8] != b"DS1IDX1\0":
        raise ValueError(f"{path} is not a DS1IDX1 dump")
    w, h = struct.unpack("<II", data[8:16])
    flag = data[16]
    planes = {0: 1, 1: 2, 3: 4}.get(flag)
    n = w * h
    if planes is None or len(data) != 17 + n * planes:
        raise ValueError(f"{path} is {len(data)} bytes, flag {flag}: not a complete dump")
    return w, h, data[17:17 + n], (data[17 + n:17 + 2 * n] if planes > 1 else None)


def load_dump(path) -> dict:
    """The dump's planes as read-only numpy arrays (memory-mapped)."""
    path = Path(path)
    with open(path, "rb") as f:
        head = f.read(17)
    if len(head) < 17 or head[:8] != b"DS1IDX1\0":
        raise ValueError(f"{path} is not a DS1IDX1 dump")
    w, h = struct.unpack("<II", head[8:16])
    flag = head[16]
    planes = {0: 1, 1: 2, 3: 4}.get(flag)
    n = w * h
    if planes is None or path.stat().st_size != 17 + n * planes:
        raise ValueError(f"{path}: flag {flag}, size {path.stat().st_size}: not a complete dump")
    mm = _np.memmap(path, dtype=_np.uint8, mode="r", offset=17, shape=(planes, n))
    return {"w": w, "h": h, "idx": mm[0], "tags": mm[1] if planes > 1 else None,
            "cover": mm[2] if planes > 3 else None, "depth": mm[3] if planes > 3 else None}


def _read_bmp_numpy(path):
    """(w, h, H x W x 3 uint8 RGB) for an uncompressed 24/32-bit BMP, via memmap."""
    with open(path, "rb") as f:
        head = f.read(54)
    if len(head) < 54 or head[:2] != b"BM":
        return None
    off = struct.unpack("<I", head[10:14])[0]
    w, h = struct.unpack("<ii", head[18:26])
    bpp, comp = struct.unpack("<HI", head[28:34])
    if bpp not in (24, 32) or comp not in (0, 3) or w <= 0 or h == 0:
        return None
    top_down, h = h < 0, abs(h)
    bpp_b = bpp // 8
    stride = (w * bpp_b + 3) & ~3
    mm = _np.memmap(path, dtype=_np.uint8, mode="r", offset=off, shape=(h, stride))
    px = mm[:, :w * bpp_b].reshape(h, w, bpp_b)[:, :, 2::-1][:, :, :3]
    if not top_down:
        px = px[::-1]
    return w, h, _np.ascontiguousarray(px)


def read_rgb(path):
    """(w, h, H x W x 3 uint8 array)."""
    path = Path(path)
    if path.suffix.lower() == ".bmp":
        r = _read_bmp_numpy(path)
        if r is not None:
            return r
    from PIL import Image
    Image.MAX_IMAGE_PIXELS = None
    with Image.open(path) as img:
        img = img.convert("RGB")
        w, h = img.size
        raw = img.tobytes()
    return w, h, _np.frombuffer(raw, dtype=_np.uint8).reshape(h, w, 3)


def read_palette(path):
    """256 x 3 int array (DS1EDIT_SW_PALETTE_OUT)."""
    data = Path(path).read_bytes()
    if len(data) != 768:
        raise ValueError(f"{path} is {len(data)} bytes, not a 256 x RGB palette")
    return _np.frombuffer(data, dtype=_np.uint8).reshape(256, 3).astype(_np.int32)


# ---- the colour-table check --------------------------------------------------

def _nearest_dist2(pal, rgb, chunk=20000):
    """Squared distance from each RGB row to its nearest entry among 1..255
    (palette_find_closest never picks index 0)."""
    p = pal[1:].astype(_np.int32)
    out = _np.empty(len(rgb), _np.int64)
    for i in range(0, len(rgb), chunk):
        q = rgb[i:i + chunk].astype(_np.int32)
        d = ((q[:, None, :] - p[None, :, :]) ** 2).sum(axis=2)
        out[i:i + chunk] = d.min(axis=1)
    return out


# ---- stacked blends: exact replay from the blend log --------------------------

#: The GPU-formula tables of the all-switches render by blend-log id
#: (map_sw.h DS1EDIT_SW_BLEND_LOG): COF modes 0-4 and 6, 7 the 50 % tint,
#: 8 and 9 the unit-shadow tints (L = 10, 28).
_ALPHA8 = {0: 64 / 255, 1: 128 / 255, 2: 191 / 255, 7: 128 / 255}
_SHADE_KEEP = {8: 1 - round((1 - 10 / 32) * 255) / 255, 9: 1 - round((1 - 28 / 32) * 255) / 255}
BLEND_IDS = (0, 1, 2, 3, 4, 6, 7, 8, 9)


def gpu_blend(bid, src_rgb, dst_rgb):
    """The GPU path's blend of id `bid` (float RGB, unrounded)."""
    s = src_rgb.astype(_np.float64)
    d = dst_rgb.astype(_np.float64)
    if bid in _ALPHA8:
        a = _ALPHA8[bid]
        return s * a + d * (1 - a)
    if bid == 3:
        return _np.minimum(s + d, 255.0)
    if bid == 4:
        return s * d / 255.0
    if bid == 6:
        return s + d * (1 - s / 255.0)
    if bid in _SHADE_KEEP:
        return d * _SHADE_KEEP[bid]
    raise ValueError(f"unknown blend id {bid}")


def _round8(v):
    return _np.clip(_np.floor(v + 0.5), 0, 255).astype(_np.int32)


_TABLE_CACHE: dict = {}


def compat_tables(pal):
    """{id: 65536 table [dst*256 + src]} as map_sw builds them (the formula
    rounded per channel, then palette_find_closest: the first nearest entry
    among 1..255)."""
    key = hashlib.sha256(_np.ascontiguousarray(pal, dtype=_np.int32).tobytes()).hexdigest()
    if key in _TABLE_CACHE:
        return _TABLE_CACHE[key]
    p = pal[1:].astype(_np.int64)
    dst = _np.repeat(_np.arange(256), 256)
    src = _np.tile(_np.arange(256), 256)
    out = {}
    for bid in BLEND_IDS:
        rgb = _round8(gpu_blend(bid, pal[src], pal[dst])).astype(_np.int64)
        tab = _np.empty(65536, _np.uint8)
        for i in range(0, 65536, 4096):
            q = rgb[i:i + 4096]
            dd = ((q[:, None, :] - p[None, :, :]) ** 2).sum(axis=2)
            tab[i:i + 4096] = dd.argmin(axis=1) + 1
        out[bid] = tab
    _TABLE_CACHE[key] = out
    return out


def load_blend_log(path):
    data = Path(path).read_bytes()
    if len(data) < 12 or data[:8] != b"DS1BLOG1":
        raise ValueError(f"{path} is not a blend log")
    n = struct.unpack("<I", data[8:12])[0]
    if len(data) != 12 + 8 * n:
        raise ValueError(f"{path}: {len(data)} bytes for {n} records")
    rec = _np.frombuffer(data, dtype=_np.uint8, offset=12).reshape(n, 8)
    px = rec[:, 0].astype(_np.uint32) | (rec[:, 1].astype(_np.uint32) << 8) | \
        (rec[:, 2].astype(_np.uint32) << 16) | (rec[:, 3].astype(_np.uint32) << 24)
    return {"px": px, "id": rec[:, 4], "src": rec[:, 5], "dst": rec[:, 6]}


def replay_stacks(pixels, depth, final_idx, gpu_rgb, log, pal):
    """Replay each pixel's last `depth` table writes from the blend log.

    Returns (ok, reason codes): ok where (1) the log holds the stack, every
    write's replaced destination is the previous write's table result and the
    last result is the canvas index (the log is what was drawn), every table
    is a GPU-formula table, and (2) the GPU formulas applied in the same order
    to the same sources from the same opaque pixel give the GPU's RGB within
    one 8-bit rounding per blend."""
    tabs = compat_tables(pal)
    order = _np.argsort(log["px"], kind="stable")
    spx = log["px"][order]
    lo = _np.searchsorted(spx, pixels, side="left")
    hi = _np.searchsorted(spx, pixels, side="right")
    dep = depth.astype(_np.int64)
    ok = (hi - lo) >= dep
    reason = _np.where(ok, 0, 1)                         # 1: the log lacks the stack
    start = _np.where(ok, hi - dep, lo)
    cur_idx = _np.zeros(len(pixels), _np.int64)
    cur_rgb = _np.zeros((len(pixels), 3), _np.int32)
    for k in range(int(dep.max()) if len(dep) else 0):
        live = ok & (k < dep)
        e = order[_np.minimum(start + k, len(order) - 1)]
        bid = log["id"][e].astype(_np.int64)
        src = log["src"][e].astype(_np.int64)
        dst = log["dst"][e].astype(_np.int64)
        if k == 0:
            cur_idx = dst.copy()
            cur_rgb = pal[dst].astype(_np.int32)
        chain_bad = live & (dst != cur_idx)
        unknown = live & ~_np.isin(bid, BLEND_IDS)
        reason = _np.where(chain_bad & (reason == 0), 2, reason)   # 2: the log breaks
        reason = _np.where(unknown & (reason == 0), 3, reason)     # 3: not a GPU table
        ok &= ~(chain_bad | unknown)
        nxt_idx = cur_idx.copy()
        nxt_rgb = cur_rgb.copy()
        for b in BLEND_IDS:
            m = live & ok & (bid == b)
            if m.any():
                nxt_idx[m] = tabs[b][cur_idx[m] * 256 + src[m]]
                nxt_rgb[m] = _round8(gpu_blend(b, pal[src[m]], cur_rgb[m]))
        cur_idx = _np.where(live, nxt_idx, cur_idx)
        cur_rgb = _np.where(live[:, None], nxt_rgb, cur_rgb)
    end_bad = ok & (cur_idx != final_idx)
    reason = _np.where(end_bad & (reason == 0), 4, reason)          # 4: not the canvas
    ok &= ~end_bad
    err = _np.abs(cur_rgb - gpu_rgb.astype(_np.int32)).max(axis=1)
    gpu_bad = ok & (err > dep)
    reason = _np.where(gpu_bad & (reason == 0), 5, reason)          # 5: not the GPU's
    ok &= ~gpu_bad
    return ok, reason, err


# ---- comparing -------------------------------------------------------------

def _empty_result() -> dict:
    return {"status": "pass", "stage": None, "compared": 0, "differing": 0, "residual": 0,
            "excluded": {}, "predicate_violations": {}, "first_diff": None,
            "table": {"single": 0, "single_failed": 0, "stacked": 0, "stacked_failed": 0,
                      "stacked_max": 0}}


def _predicate_ok(kind, prev, cur, zoom_out):
    if kind == ORDER:
        if prev["cover"] is None or cur["cover"] is None:
            return None
        return (prev["cover"] >= 2) & (cur["cover"] >= 2) & (prev["cover"] == cur["cover"])
    if kind == TABLE:
        return (prev["tags"] == 1) & (cur["tags"] == 1)
    if kind == SHADE:
        return (prev["tags"] == 1) | (cur["tags"] == 1)
    if kind == INDEX0:
        return cur["idx"] == 0
    if kind == ZOOM:
        return _np.full(len(cur["idx"]), bool(zoom_out))
    return None


def compare(gpu_png, sw_png, dump, *, compat_png=None, compat_dump=None, chain=None,
            palette=None, zoom="1:1", hud_label=False, blend_log=None) -> dict:
    """Compare the GPU frame with the shipped software frame (sw_png + dump).

    compat_png/compat_dump: the all-switches render (default: the shipped one,
    so only tags can explain a difference). chain: [(rule, step dump), ...],
    step k with the game behaviour of CHAIN[0..k] given back, the last step
    being the shipped render. palette: the presented palette (path or 256x3),
    needed for the colour-table check. hud_label: exclude HUD_LABEL_RECT."""
    out = _empty_result()
    if _np is None:
        out.update(status="unavailable", stage="inputs", reason="the comparison needs numpy")
        return out
    try:
        gw, gh, g = read_rgb(gpu_png)
        sw_w, sw_h, s = read_rgb(sw_png)
        sd = load_dump(dump)
        if compat_png is not None:
            cw, ch, c = read_rgb(compat_png)
            cd = load_dump(compat_dump)
        else:
            cw, ch, c, cd = sw_w, sw_h, s, sd
        pal = palette if palette is None or not isinstance(palette, (str, Path)) \
            else read_palette(palette)
        for _, p in (chain or ()):
            if not Path(p).is_file():
                raise ValueError(f"missing chain step {p}")
    except (OSError, ValueError) as exc:
        out.update(status="unavailable", stage="inputs", reason=str(exc))
        return out
    w, h = sd["w"], sd["h"]
    if len({(gw, gh), (sw_w, sw_h), (w, h), (cw, ch), (cd["w"], cd["h"])}) != 1:
        out.update(status="mismatch", stage="size",
                   reason=f"gpu {gw}x{gh}, software {sw_w}x{sw_h}, dump {w}x{h}, "
                          f"compat {cw}x{ch}")
        return out
    n = w * h
    zoom_out = zoom not in ("1:1", "2:1")
    g = g.reshape(n, 3)
    s = s.reshape(n, 3)
    c = c.reshape(n, 3)
    ct = cd["tags"] if cd["tags"] is not None else _np.zeros(n, _np.uint8)
    differing = _np.any(g != s, axis=1)
    out["differing"] = int(differing.sum())
    explained = _np.zeros(n, bool)
    bad = _np.zeros(n, bool)

    # rules: shipped != all-switches, attributed along the chain with predicates
    by_rules = sd["idx"] != cd["idx"]
    if by_rules.any():
        assigned = _np.zeros(n, bool)
        prev = cd
        last = None
        for rule, step in chain or ():
            cur = load_dump(step) if Path(step) != Path(dump) else sd
            if (cur["w"], cur["h"]) != (w, h):
                out.update(status="mismatch", stage="size", reason=f"chain step {step}")
                return out
            ch_ = (prev["idx"] != cur["idx"]) & by_rules & ~assigned
            if ch_.any():
                ok = _predicate_ok(RULE_PREDICATES.get(rule), prev, cur, zoom_out)
                if ok is None:
                    out.update(status="unavailable", stage="inputs",
                               reason=f"{rule}: the renders carry no coverage planes")
                    return out
                viol = ch_ & ~ok
                if viol.any():
                    out["predicate_violations"][rule] = int(viol.sum())
                    bad |= viol & differing
                good = ch_ & ok
                k = int((good & differing).sum())
                if k:
                    out["excluded"][rule] = out["excluded"].get(rule, 0) + k
                explained |= good
            assigned |= ch_
            prev = cur
            last = cur
        if chain and (last is None or not _np.array_equal(last["idx"], sd["idx"])):
            out.update(status="mismatch", stage="chain",
                       reason="the last step of the attribution chain is not the shipped render")
        lost = by_rules & ~assigned & differing
        if lost.any():
            out["excluded"]["unattributed"] = int(lost.sum())
            bad |= lost

    # the all-switches frame against the GPU frame
    dc = _np.any(g != c, axis=1)
    if hud_label:
        x0, y0, x1, y1 = HUD_LABEL_RECT
        lab = _np.zeros((h, w), bool)
        lab[y0:min(y1, h), x0:min(x1, w)] = True
        lab = lab.reshape(n) & dc
        k = int((lab & differing & ~explained).sum())
        if k:
            out["excluded"]["hud-renderer-label"] = k
        explained |= lab
        dc &= ~lab
    t1 = dc & (ct == 1)
    if t1.any():
        if pal is None:
            out.update(status="unavailable", stage="inputs",
                       reason="colour-table pixels differ and no palette was given")
            return out
        depth = cd["depth"] if cd["depth"] is not None else _np.ones(n, _np.uint8)
        idx1 = _np.flatnonzero(t1)
        dep = depth[idx1].astype(_np.int64)
        gg = g[idx1].astype(_np.int32)
        cc = c[idx1].astype(_np.int32)
        single = dep <= 1
        ok1 = _np.zeros(len(idx1), bool)
        if single.any():
            si = _np.flatnonzero(single)
            dmin = _nearest_dist2(pal, gg[si])
            sel = pal[cd["idx"][idx1[si]]]
            dsel = ((gg[si] - sel) ** 2).sum(axis=1)
            ok1[si] = (dsel == dmin) & (cd["idx"][idx1[si]] != 0)
            # the GPU writes the blend rounded to 8 bits from its own float
            # value; the table rounded the same blend from the exact formula, so
            # the two 8-bit colours are at most 1 apart per channel: accept the
            # entry when it is the nearest one to a colour within that rounding
            todo = si[~ok1[si]]
            if len(todo):
                offs = _np.array([[a, b, c_] for a in (-1, 0, 1) for b in (-1, 0, 1)
                                  for c_ in (-1, 0, 1)], dtype=_np.int32)
                for i in todo:
                    if cd["idx"][idx1[i]] == 0:
                        continue
                    q = _np.clip(gg[i] + offs, 0, 255)
                    dm = _nearest_dist2(pal, q)
                    ds = ((q - pal[cd["idx"][idx1[i]]]) ** 2).sum(axis=1)
                    ok1[i] = bool((ds == dm).any())
        if (~single).any():
            st = _np.flatnonzero(~single)
            if blend_log is None:
                out.update(status="unavailable", stage="inputs",
                           reason="stacked colour-table pixels and no blend log")
                return out
            try:
                lg = load_blend_log(blend_log) if not isinstance(blend_log, dict) else blend_log
            except (OSError, ValueError) as exc:
                out.update(status="unavailable", stage="inputs", reason=str(exc))
                return out
            okr, why, err = replay_stacks(idx1[st].astype(_np.uint32), dep[st],
                                          cd["idx"][idx1[st]].astype(_np.int64), gg[st], lg, pal)
            ok1[st] = okr
            out["table"]["stacked_max"] = int(err[okr].max()) if okr.any() else 0
            out["table"]["stacked_reasons"] = {str(r): int((why == r).sum())
                                               for r in range(1, 6) if (why == r).any()}
        out["table"].update(single=int(single.sum()), single_failed=int((single & ~ok1).sum()),
                            stacked=int((~single).sum()),
                            stacked_failed=int((~single & ~ok1).sum()))
        good = _np.zeros(n, bool)
        good[idx1[ok1]] = True
        k = int((good & differing & ~explained).sum())
        if k:
            out["excluded"]["colour-table-blend"] = k
        explained |= good
        bad[idx1[~ok1]] = True
    t2 = dc & (ct == 2)
    k = int((t2 & differing & ~explained).sum())
    if k:
        out["excluded"]["editor-line-raster"] = k
    explained |= t2
    bad |= dc & (ct != 1) & (ct != 2)
    residual = bad | (differing & ~explained)
    out["residual"] = int(residual.sum())
    if out["residual"]:
        i = int(_np.argmax(residual))
        out["first_diff"] = [i % w, i // w]
        out["first_rgb"] = {"gpu": [int(v) for v in g[i]], "software": [int(v) for v in s[i]],
                            "compat": [int(v) for v in c[i]], "index": int(sd["idx"][i]),
                            "tag": int(ct[i])}
    out["compared"] = n - sum(v for k2, v in out["excluded"].items() if k2 != "unattributed")
    if out["status"] == "pass" and out["residual"]:
        out.update(status="mismatch", stage="final_rgb")
    return out


def parity_case(map_name: str, mode: str, gpu_png, sw_png, dump,
                extra: Optional[dict] = None, *, zoom: str = "1:1", **compare_kw) -> dict:
    case = {"schema": SCHEMA, "map": map_name, "mode": mode, "zoom": zoom,
            "rules": sorted(CONTRACT_RULES),
            "inputs": {"gpu": str(gpu_png) if gpu_png else None,
                       "software": str(sw_png) if sw_png else None,
                       "dump": str(dump) if dump else None}}
    if extra and "status" in extra:
        case.update(_empty_result())
        case.update(extra)
    else:
        case.update(compare(gpu_png, sw_png, dump, zoom=zoom, **compare_kw))
        if extra:
            case.update(extra)
    if case["status"] not in STATUSES:
        raise ValueError(f"bad status {case['status']!r}")
    return C.seal(case)


def exit_code(cases: list) -> int:
    if not cases:
        return 2
    statuses = {c["status"] for c in cases}
    if "mismatch" in statuses:
        return 1
    return 0 if statuses == {"pass"} else 2


# ---- rendering -------------------------------------------------------------

class Lane:
    """Owned runtimes (one GPU, one software per worker) and the editor runs."""

    def __init__(self, exe, archives, out: Path, jobs: int = 1):
        self.out = out
        self.free = []
        self.lock = threading.Lock()
        for j in range(max(1, jobs)):
            rts = {}
            for renderer in ("gpu", "software"):
                rt = out / f"runtime-{renderer}-{j}"
                rexe, env = SW.build(rt, exe, SW.ini_text(archives=archives, renderer=renderer))
                for name, (a, b, ds1) in EXTRA_MAPS.items():
                    (rt / "assets" / f"{name}.ini").write_text(f"{a} {b} {ds1}\n",
                                                                 encoding="ascii")
                rts[renderer] = (rexe, rt, env)
            self.free.append(rts)

    def acquire(self):
        while True:
            with self.lock:
                if self.free:
                    return self.free.pop()
            time.sleep(0.05)

    def release(self, rts):
        with self.lock:
            self.free.append(rts)

    @staticmethod
    def render(rts, renderer, map_name, zoom, mode, image, indices=None, env_extra=None):
        exe, rt, env = rts[renderer]
        env = {k: v for k, v in env.items() if not k.startswith("DS1EDIT_SW_")}
        if renderer == "software":
            env["DS1EDIT_SW_COVERAGE"] = "1"
        env.update(env_extra or {})
        for f in (image, indices):
            if f is not None:
                Path(f).unlink(missing_ok=True)
        if mode == "headless":
            if map_name in EXTRA_MAPS:
                a, b, ds1 = EXTRA_MAPS[map_name]
                args = [ds1, a, b, f"--zoom={zoom}", "--headless", str(image)]
                if indices:
                    args.append(f"--headless-indices={indices}")
            else:
                args = SW.headless_args(map_name, zoom, image, indices=indices)
        else:
            args = SW.selftest_args(map_name, SELFTEST_FRAMES, image, indices=indices,
                                    deterministic=True, zoom=zoom)
        p = SW.run(exe, rt, args, env)
        ok = p.returncode == 0 and Path(image).is_file() and (indices is None or
                                                             Path(indices).is_file())
        return ok, p


def _ext(mode):
    return ".bmp" if mode == "headless" else ".png"


def _tail(p):
    return ((p.stdout or "") + (p.stderr or ""))[-1500:]


#: --deterministic ignores the keyboard and the mouse, so a window can no
#: longer be disturbed; the status-line check stays as a guard. A case whose
#: status line changed between its renders is rerun (status_line only: a
#: process failure is never retried), at most this many times in all, and
#: every attempt's stage and reason is kept in the record.
WINDOWED_ATTEMPTS = 3
STATUS_ROWS = 10          # the bottom status line ("Cell (x, y) ... Mode : Tiles")


def run_case(lane: Lane, map_name: str, zoom: str, mode: str, keep_steps=False) -> dict:
    attempts = WINDOWED_ATTEMPTS if mode == "windowed" else 1
    history = []
    for attempt in range(1, attempts + 1):
        rts = lane.acquire()
        try:
            case = _run_case(lane, rts, map_name, zoom, mode, keep_steps)
        finally:
            lane.release(rts)
        history.append({"attempt": attempt, "status": case["status"],
                        "stage": case.get("stage"), "reason": case.get("reason")})
        if case.get("stage") != "status_line":
            break
    case = dict(case)
    case["attempts"] = history
    return C.seal({k: v for k, v in case.items() if k != "digest"})


def _glyphs(path, top, ignore=None):
    """White glyph mask of the bottom status line, or of the top one with the
    renderer label blanked (top=True); None for a frame without a HUD. The
    lines are drawn over the map: `ignore` (H x W) masks the pixels where a
    canvas under them is itself white, which would read as a glyph."""
    w, h, px = read_rgb(path)
    if h < 10 * STATUS_ROWS:
        return None
    rows = slice(0, STATUS_ROWS) if top else slice(h - STATUS_ROWS, h)
    m = _np.all(_np.asarray(px)[rows] == 255, axis=2).copy()
    if ignore is not None:
        m &= ~ignore[rows]
    if top:
        m[:, HUD_LABEL_RECT[0]:HUD_LABEL_RECT[2]] = False
    return m.tobytes()


def _white_canvas(dump, pal):
    """H x W: the canvas pixels whose palette colour is pure white."""
    dd = load_dump(dump)
    return _np.all(pal[_np.asarray(dd["idx"])] == 255, axis=1).reshape(dd["h"], dd["w"])


def _run_case(lane, rts, map_name, zoom, mode, keep_steps):
    d = lane.out / map_name / f"{mode}-{zoom.replace(':', '_')}"
    d.mkdir(parents=True, exist_ok=True)
    e = _ext(mode)
    gpu, sw, swi = d / f"gpu{e}", d / f"sw{e}", d / "sw.idx"
    cmp_img, cmp_idx, pal = d / f"compat{e}", d / "compat.idx", d / "palette.bin"
    t0 = time.time()

    def fail(stage, reason, p=None):
        extra = {"status": "mismatch", "stage": stage, "reason": reason}
        if p is not None:
            extra["stdout_tail"] = _tail(p)
        return parity_case(map_name, mode, gpu, sw, swi, extra=extra, zoom=zoom)

    ok, pg = lane.render(rts, "gpu", map_name, zoom, mode, gpu)
    if not ok:
        return fail("process", f"gpu render exit {pg.returncode}", pg)
    ok, ps = lane.render(rts, "software", map_name, zoom, mode, sw, swi)
    if not ok:
        return fail("process", f"software render exit {ps.returncode}", ps)
    info_g, info_s = SW.parse_renderer(pg.stdout), SW.parse_renderer(ps.stdout)
    if not info_g or info_g["active"] != "gpu" or not info_s or info_s["active"] != "software":
        return fail("renderer", f"renderer lines gpu={info_g} software={info_s}")
    extra = {"device": info_s["device"]}
    if zoom == "1:1":
        sw2, swi2 = d / f"sw2{e}", d / "sw2.idx"
        ok, p2 = lane.render(rts, "software", map_name, zoom, mode, sw2, swi2)
        if not ok:
            return fail("process", f"second software render exit {p2.returncode}", p2)
        same = swi.read_bytes() == swi2.read_bytes()
        sw2.unlink(missing_ok=True)
        swi2.unlink(missing_ok=True)
        if not same:
            return fail("determinism", "two software renders of the same view differ")
        extra["deterministic"] = True
    pal.unlink(missing_ok=True)
    blog = d / "blend.log"
    blog.unlink(missing_ok=True)
    ok, pc = lane.render(rts, "software", map_name, zoom, mode, cmp_img, cmp_idx,
                         env_extra={COMPAT_ENV: "all", "DS1EDIT_SW_PALETTE_OUT": str(pal),
                                    "DS1EDIT_SW_BLEND_LOG": str(blog)})
    if not ok:
        return fail("process", f"all-switches render exit {pc.returncode}", pc)
    if "map_sw: gpu-compat" not in pc.stdout or not pal.is_file():
        return fail("compat", "the all-switches render did not report its switches", pc)

    palette = read_palette(pal)
    sw_white = _white_canvas(swi, palette) if mode == "windowed" else None

    def same_status(path, dump=None, same_renderer=True):
        if sw_white is None:
            return True
        ign = sw_white | _white_canvas(dump, palette) if dump is not None else sw_white
        if _glyphs(path, False, ign) != _glyphs(sw, False, ign):
            return False
        return (not same_renderer) or _glyphs(path, True, ign) == _glyphs(sw, True, ign)

    if not same_status(gpu, same_renderer=False) or not same_status(cmp_img, cmp_idx):
        return fail("status_line", "the status line differs between renders")
    chain = []
    if read_dump(swi)[2] != read_dump(cmp_idx)[2]:
        game = read_dump(swi)[2]
        for k, rule in enumerate(CHAIN):
            rest = CHAIN[k + 1:]
            if not rest:
                chain.append((rule, swi))
                break
            st_img, st_idx = d / f"step{k:02d}{e}", d / f"step{k:02d}.idx"
            ok, pk = lane.render(rts, "software", map_name, zoom, mode, st_img, st_idx,
                                 env_extra={COMPAT_ENV: ",".join(rest)})
            if not ok:
                return fail("process", f"chain step {rule} exit {pk.returncode}", pk)
            if not same_status(st_img, st_idx):
                return fail("status_line", f"chain step {rule}: the status line differs")
            st_img.unlink(missing_ok=True)
            chain.append((rule, st_idx))
            if read_dump(st_idx)[2] == game:
                chain.append(("<shipped>", swi))
                break                         # the remaining rules change nothing here
        extra["chain_steps"] = len(chain)
    if map_name in EXTRA_MAPS:
        oimg, oidx = d / f"no-oob{e}", d / "no-oob.idx"
        ok, po = lane.render(rts, "software", map_name, zoom, mode, oimg, oidx,
                             env_extra={"DS1EDIT_SW_HIDE_OBJECTS": "oob"})
        if not ok:
            return fail("process", f"no-oob render exit {po.returncode}", po)
        oob = _np.asarray(load_dump(oidx)["idx"]) != _np.asarray(load_dump(swi)["idx"])
        extra["oob_pixels"] = int(oob.sum())
        oimg.unlink(missing_ok=True)
        oidx.unlink(missing_ok=True)
    case = parity_case(map_name, mode, gpu, sw, swi, extra=extra, zoom=zoom,
                       compat_png=cmp_img, compat_dump=cmp_idx, chain=chain, palette=pal,
                       hud_label=(mode == "windowed"),
                       blend_log=blog if blog.is_file() else None)
    if not keep_steps:
        for _, p in chain:
            if Path(p) != swi:
                Path(p).unlink(missing_ok=True)
    case = dict(case)
    case["seconds"] = round(time.time() - t0, 1)
    return C.seal({k: v for k, v in case.items() if k != "digest"})


# ---- report ----------------------------------------------------------------

def case_line(c: dict) -> str:
    excl = ", ".join(f"{k}={v}" for k, v in sorted(c.get("excluded", {}).items()))
    t = c.get("table") or {}
    pv = c.get("predicate_violations") or {}
    return (f"{c['status']:12} {c['map']:14} {c['mode']:9} {c.get('zoom', ''):5} "
            f"differing={c.get('differing')} residual={c.get('residual')} "
            f"table[1:{t.get('single')}/{t.get('single_failed')} "
            f"n:{t.get('stacked')}/{t.get('stacked_failed')} max={t.get('stacked_max')}] "
            f"pred{pv if pv else '{}'} first={c.get('first_diff')} "
            f"excluded[{excl}]{' ' + c['reason'] if c.get('reason') else ''}")


def markdown_table(cases: list) -> str:
    rules = sorted({k for c in cases for k in c.get("excluded", {})})
    head = ["map", "mode", "zoom", "pixels", "differing"] + rules + \
           ["table 1-blend chk/fail", "table stacked replayed/fail", "predicate viol.",
            "residual", "verdict"]
    lines = ["| " + " | ".join(head) + " |", "|" + "---|" * len(head)]
    for c in cases:
        pixels = c.get("compared", 0) + sum(v for k, v in c.get("excluded", {}).items()
                                            if k != "unattributed")
        t = c.get("table") or {}
        row = [c["map"], c["mode"], c.get("zoom", ""), str(pixels), str(c.get("differing"))]
        row += [str(c.get("excluded", {}).get(r, 0)) for r in rules]
        row += [f"{t.get('single', 0)}/{t.get('single_failed', 0)}",
                f"{t.get('stacked', 0)}/{t.get('stacked_failed', 0)}",
                str(sum((c.get("predicate_violations") or {}).values())),
                str(c.get("residual")),
                c["status"] + (f" ({c['stage']})" if c.get("stage") else "")]
        lines.append("| " + " | ".join(row) + " |")
    return "\n".join(lines) + "\n"


# ---- game truth: the live Rogue Encampment frame ---------------------------
#
# renderer-113c.json holds a live 8-bit backbuffer of the game (D2Gdi, 800x600,
# Rogue Encampment, character parked at world 5638, 5521; raw bytes under
# tmp/reference-capture/game/, gitignored). The software path renders the
# Act 1 town presets; the view is found by registration (lighting-insensitive
# normalised cross-correlation, then refined on the darkness-membership score)
# because the contract does not record the level's origin, so the character's
# world position alone cannot place the camera. Every pixel of the frame is
# then put in one class, in GAME_RULES order.

GAME_CAPTURE_DIR = REPO_ROOT / "tmp" / "reference-capture" / "game"
GAME_CAPTURE = {"backbuffer": ("backbuffer_town.bin", 480000,
                               "9a18ef7d24b1f9a4382cfd3edabb8015bc9389bacbfa7bb7c7c9cb24d6404d81"),
                "palette": ("gdi_rgbquad_town.bin", 1024,
                            "d76edc3b81393fe8606a48dffd189556561d632fc8f0d6c432e2dd59d1fe4426"),
                "dark": ("gfx_dark_copy.bin", 8192, None)}
GAME_W, GAME_H, GAME_PANEL_ROW = 800, 600, 552
TOWN_PRESETS = ("townN1", "townE1", "townS1", "townW1")
#: UI drawn over the world above the panel rows, measured on the capture
#: (x0, y0, x1, y1), end-exclusive.
GAME_UI_RECTS = {"left globe": (0, 505, 118, 552), "right globe": (682, 505, 800, 552),
                 "Help (H) hint": (712, 390, 773, 442), "mouse cursor": (166, 123, 201, 155),
                 "mini panel": (322, 527, 476, 552)}
#: A read that races the game's drawing leaves runs of rows that differ from
#: the frame presented straight after it: a run is every row with at least
#: RACE_ROW_EDGE of its pixels changed, around a core row with RACE_ROW_CORE.
RACE_ROW_CORE = 0.9
RACE_ROW_EDGE = 0.25
#: The light model (docs/reference/d2-software-renderer.md, tile lighting):
#: a block is lit flat with one darkness row, or Gouraud: four corner rows
#: interpolated across the block. A pixel is lit only when the model's row
#: maps the software index exactly onto the game's. The corner search stays
#: within LIGHT_SEARCH rows of the block's flat row.
LIGHT_SEARCH = 8
#: Wall pixels are fitted per connected region of what the floor cells leave.
#: A group (cell or region) smaller than this is not fitted: below it the
#: null views' share of chance matches spreads too widely to separate.
GROUP_MIN = 500
#: game-units-and-animation: the pixels the game changed between its two
#: reads, grouped (8-connected after a UNIT_REACH-pixel dilation); each group
#: claims the leftover pixels of its bounding box grown by UNIT_REACH.
UNIT_REACH = 4
#: A group's block and light model are kept only when they explain a share of
#: its pixels above every group of the null views (the frame registered a few
#: pixels off, where nothing can be right) by this margin: the acceptance
#: threshold is measured, not chosen.
NULL_OFFSETS = ((37, 11), (-53, 29))
ACCEPT_MARGIN = 0.05
#: Alternative blocks are rendered per scope (DS1EDIT_SW_BLOCK_VARIANT=k / wk)
#: for k = 1 .. n - 1, n the largest candidate count the editor reports, so
#: every block the game may pick for every key is drawn once.

GAME_RULES = {
    "ui-panel": "rows 552-599: the control panel; the editor draws no game UI",
    "ui-elements": "the globes' tops, the mini panel, the Help (H) hint and the mouse cursor "
                   "above row 552 (GAME_UI_RECTS, measured on the capture)",
    "capture-race-rows": "runs of rows where the backbuffer and the frame presented "
                         "straight after it differ (each row >= 25 % changed, around a row "
                         ">= 90 % changed): the read raced the game's own drawing "
                         "(renderer-113c.json frame_check_in_game)",
    "exact": "the game's index equals the software path's (compared, not excluded)",
    "game-lighting": "the game's index is exactly dark[row][software index], row given "
                     "by one light model per floor cell (or per wall region): flat, or "
                     "Gouraud from four corner rows interpolated across the 160 x 80 box "
                     "and rounded (D2's tile lighting: ambient, the player's light radius, "
                     "torches), fitted once per cell on the block chosen for it; the "
                     "editor has no game light map outside MOD_L",
    "units-and-animated-objects": "pixels where the software path draws a DS1 object "
                                  "(render with and without objects differ) and the game "
                                  "differs: NPCs and the player move, animations run on "
                                  "the game's clock",
    "random-block-variant": "floor and wall pixels that equal the game exactly, under "
                            "the cell's one light model, in a render where the block is "
                            "another one the game may pick for the same key "
                            "(DS1EDIT_SW_BLOCK_VARIANT=k / wk, k = 1 .. n - 1, n the largest "
                            "candidate count, 12 here; used_by_game by rarity); the editor "
                            "always shows the first highest-rarity block (misc.c). One "
                            "block and one light model per floor cell (per wall region), "
                            "the pair that makes most pixels exact",
    "game-units-and-animation": "pixels inside the boxes (grown by UNIT_REACH) around the "
                                "pixels the game itself changed between the backbuffer and "
                                "the frame presented straight after it: the player, NPCs, "
                                "flames, the quest marker (the editor draws none of them "
                                "there)",
    "residual": "everything else; listed as connected regions",
}


def _sha256(path) -> str:
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def load_game_capture(d=GAME_CAPTURE_DIR) -> dict:
    """The capture's arrays, after checking sizes and the contract's digests."""
    out = {}
    for key, (name, size, sha) in GAME_CAPTURE.items():
        p = Path(d) / name
        if not p.is_file():
            raise ValueError(f"missing {p}")
        if p.stat().st_size != size:
            raise ValueError(f"{p} is {p.stat().st_size} bytes, expected {size}")
        if sha and _sha256(p) != sha:
            raise ValueError(f"{p} does not hash to the contract's {sha[:8]}")
        out[key] = _np.fromfile(p, dtype=_np.uint8)
    out["backbuffer"] = out["backbuffer"].reshape(GAME_H, GAME_W)
    out["palette"] = out["palette"].reshape(256, 4)[:, [2, 1, 0]]    # RGBQUAD -> RGB
    rows = out["dark"].reshape(32, 256)                             # row 31 = identity
    levels = _np.zeros((256, 256), _np.uint32)        # levels[software, game] bitmask
    for r in range(32):
        levels[_np.arange(256), rows[r]] |= _np.uint32(1 << r)
    levels[_np.arange(256), _np.arange(256)] |= _np.uint32(1 << 31)
    out["levels"] = levels
    out["rows"] = rows
    out["member"] = levels != 0
    shown = Path(d) / "frame_town.png"      # the frame presented straight after
    if shown.is_file():
        from PIL import Image
        with Image.open(shown) as im:
            rgb = _np.asarray(im.convert("RGB"))
        if rgb.shape == (GAME_H, GAME_W, 3):
            out["changed"] = _np.any(out["palette"][out["backbuffer"]] != rgb, axis=2)
    return out


def _box_mean(a, r):
    """Mean over a (2r+1)^2 box, edges clamped."""
    p = _np.pad(a, r + 1, mode="edge").cumsum(0).cumsum(1)
    k = 2 * r + 1
    s = p[k:, k:] - p[:-k, k:] - p[k:, :-k] + p[:-k, :-k]
    return s[:a.shape[0], :a.shape[1]] / (k * k)


def _light_free(idx, lum):
    """log luminance minus its local mean: a multiplicative light map drops out."""
    lg = _np.log(lum[idx] + 4.0)
    return (lg - _box_mean(lg, 6)).astype(_np.float64)


def register(world_idx, game_idx, lum, member, top=3):
    """Best (x, y) of the game frame inside the software render, with scores.

    Normalised cross-correlation of the light-free images (numpy FFT), then
    the darkness-membership score refined over +-3 pixels around the best
    peaks. Returns {"x", "y", "ncc", "member", "ncc_next"}."""
    f = _light_free(world_idx, lum)
    t = _light_free(game_idx, lum)
    t = (t - t.mean()) / (t.std() + 1e-9)
    th, tw = t.shape
    H, W = f.shape
    if H < th or W < tw:
        return None
    sh = (H + th, W + tw)
    F = _np.fft.rfft2(f, sh)
    corr = _np.fft.irfft2(F * _np.conj(_np.fft.rfft2(t, sh)), sh)[:H - th + 1, :W - tw + 1]
    ones = _np.ones_like(t)
    s1 = _np.fft.irfft2(F * _np.conj(_np.fft.rfft2(ones, sh)), sh)[:H - th + 1, :W - tw + 1]
    s2 = _np.fft.irfft2(_np.fft.rfft2(f * f, sh) * _np.conj(_np.fft.rfft2(ones, sh)),
                        sh)[:H - th + 1, :W - tw + 1]
    var = _np.maximum(s2 - s1 * s1 / t.size, 1e-9) / t.size
    ncc = corr / _np.sqrt(var * t.size) / _np.sqrt(t.size)
    ncc[var < 0.3 * float((f * f).mean())] = -1.0     # flat (black) windows say nothing
    order = _np.argsort(ncc.ravel())[::-1]
    peaks = []
    for i in order:
        y, x = divmod(int(i), ncc.shape[1])
        if all(abs(x - px) > 40 or abs(y - py) > 40 for px, py, _ in peaks):
            peaks.append((x, y, float(ncc[y, x])))
        if len(peaks) >= top + 1:
            break
    best = None
    for x, y, v in peaks[:top]:
        for dy in range(-3, 4):
            for dx in range(-3, 4):
                xx, yy = x + dx, y + dy
                if 0 <= xx <= W - tw and 0 <= yy <= H - th:
                    m = float(member[world_idx[yy:yy + th, xx:xx + tw], game_idx].mean())
                    if best is None or m > best["member"]:
                        best = {"x": xx, "y": yy, "ncc": round(v, 4), "member": round(m, 4)}
    if best is not None:
        best["ncc_next"] = round(peaks[1][2], 4) if len(peaks) > 1 else None
    return best


def _cell_geometry(h, w, origin, view):
    """Per pixel of the view: the DS1 cell (diamond) under it, as one key, and
    the pixel's position (u, v) in [0, 1) inside the cell's 160 x 80 box, the
    box the game's corner lights span."""
    vx, vy = view
    mx = (_np.arange(w)[None, :] + vx + origin[0]).astype(_np.float64)
    my = (_np.arange(h)[:, None] + vy + origin[1]).astype(_np.float64)
    cx = _np.floor(((mx - 80) / 80.0 + (my - 40) / 40.0) / 2.0 + 0.5).astype(_np.int64)
    cy = _np.floor(((my - 40) / 40.0 - (mx - 80) / 80.0) / 2.0 + 0.5).astype(_np.int64)
    cx, cy = _np.broadcast_to(cx, (h, w)), _np.broadcast_to(cy, (h, w))
    ax = (cx - cy) * 80
    ay = (cx + cy) * 40
    u = _np.clip((_np.broadcast_to(mx, (h, w)) - ax) / 160.0, 0, 1)
    v = _np.clip((_np.broadcast_to(my, (h, w)) - ay) / 80.0, 0, 1)
    key = (cx - cx.min()) * (int(cy.max() - cy.min()) + 1) + (cy - cy.min())
    return key, u, v


def light_rows(model, u, v):
    """The darkness row of each pixel under a light model: ("flat", L) or
    ("gouraud", tl, tr, br, bl), the corner rows interpolated bilinearly
    across the box and rounded, as the software path's Gouraud blit does."""
    if model[0] == "flat":
        return _np.full(u.shape, model[1], _np.int64)
    _, tl, tr, br, bl = model
    r = (tl * (1 - u) * (1 - v) + tr * u * (1 - v) + br * u * v + bl * (1 - u) * v)
    return _np.clip(_np.floor(r + 0.5), 0, 31).astype(_np.int64)


def fit_light(e, g, u, v, rows, span=LIGHT_SEARCH):
    """The light model that makes most pixels exact (rows[row][e] == g): the
    flat row first (D2 lights a block flat when its corner lights differ by
    less than 10), then the four corner rows (Gouraud), each searched within
    `span` of the flat row. Returns (exact count, exact mask, model)."""
    counts = [(rows[L][e] == g).sum() for L in range(32)]
    L = int(_np.argmax(counts))
    best_model = ("flat", L)
    best_ok = rows[L][e] == g
    best = int(best_ok.sum())
    corners = [L, L, L, L]
    for _ in range(6):
        improved = False
        for ci in range(4):
            for val in range(max(0, L - span), min(31, L + span) + 1):
                if val == corners[ci]:
                    continue
                trial = list(corners)
                trial[ci] = val
                ok = rows[light_rows(("gouraud", *trial), u, v), e] == g
                k = int(ok.sum())
                if k > best:
                    best, best_ok, corners = k, ok, trial
                    best_model = ("gouraud", *trial)
                    improved = True
        if not improved:
            break
    return best, best_ok, best_model


def race_rows(changed):
    """Rows the read raced: runs of rows >= RACE_ROW_EDGE changed around a
    row >= RACE_ROW_CORE changed."""
    frac = changed.mean(axis=1)
    edge = frac >= RACE_ROW_EDGE
    out = _np.zeros(len(frac), bool)
    y = 0
    while y < len(frac):
        if not edge[y]:
            y += 1
            continue
        y1 = y
        while y1 < len(frac) and edge[y1]:
            y1 += 1
        if (frac[y:y1] >= RACE_ROW_CORE).any():
            out[y:y1] = True
        y = y1
    return out


def _explain_groups(free, group, u, v, e, game, rows, variants, min_pixels, rng=None,
                    accept=0.0, stats=None):
    """For each group of free pixels: the render (the shipped one or one block
    variant) and light model that make most of them exact. Returns
    (lit mask: exact under a light model with the shipped block's index,
    variant mask: exact only with the variant's index, chosen variant per
    pixel). rng: a null test -- pick the variant at random instead."""
    lit = _np.zeros(free.shape, bool)
    var = _np.zeros(free.shape, bool)
    keys = _np.unique(group[free])
    renders = [e] + list(variants)
    for k in keys:
        sel = free & (group == k)
        n = int(sel.sum())
        if n < min_pixels:
            continue
        gg = game[sel]
        uu, vv = u[sel], v[sel]
        if rng is not None:
            choice = int(rng.integers(1, len(renders))) if len(renders) > 1 else 0
            cands = [choice]
        else:
            cands = range(len(renders))
        # rank the candidates on their best flat row, refine the two best with
        # the Gouraud corners (the flat score bounds how far a block is off)
        flat = []
        for ri in cands:
            ee = renders[ri][sel]
            if ri > 0 and (ee == e[sel]).all():
                continue
            flat.append((max(int((rows[L][ee] == gg).sum()) for L in range(32)), ri, ee))
        flat.sort(key=lambda t: -t[0])
        best = None
        for _, ri, ee in flat[:2]:
            cnt, ok, model = fit_light(ee, gg, uu, vv, rows)
            if best is None or cnt > best[0]:
                best = (cnt, ok, ri, ee)
        if best is None or best[0] == 0:
            continue
        cnt, ok, ri, ee = best
        if stats is not None:
            stats.append((n, cnt / n, ri))
        if cnt < accept * n:
            continue                  # the block and light do not explain the group
        idx = _np.flatnonzero(sel.ravel())
        okv = _np.zeros(free.size, bool)
        okv[idx[ok]] = True
        okv = okv.reshape(free.shape)
        if ri == 0:
            lit |= okv
        else:
            same = _np.zeros(free.size, bool)
            same[idx] = ee == e[sel]
            same = same.reshape(free.shape)
            lit |= okv & same
            var |= okv & ~same
    return lit, var


def classify_game_frame(game, world, world_noobj, rows, origin, view, rects=GAME_UI_RECTS,
                        panel_row=GAME_PANEL_ROW, changed=None, floor_variants=(),
                        wall_variants=(), null_rng=None, accept=0.0, stats=None):
    """Per-rule pixel counts of the game frame against the software view.

    game: H x W game indices; world, world_noobj: the software renders (whole
    map, with and without objects); floor_variants / wall_variants: the same
    render with the k-th alternative block; rows: the live darkness rows
    (32 x 256, row 31 = identity); origin: the map pixel of world[0, 0];
    view: (x, y) of the game frame in world. null_rng: run the null test
    (random variant per group instead of the best one). accept: a group's
    block and light model are kept only when they make at least this share
    of its not-yet-exact pixels exact; stats collects (pixels, share, render)
    per group."""
    from collections import OrderedDict
    h, w = game.shape
    vx, vy = view
    crop = (slice(vy, vy + h), slice(vx, vx + w))
    e = world[crop]
    e0 = world_noobj[crop]
    cls = _np.full((h, w), "", dtype=object)
    counts = OrderedDict((k, 0) for k in GAME_RULES)
    free = _np.ones((h, w), bool)

    def take(mask, rule):
        m = mask & free
        counts[rule] += int(m.sum())
        free[m] = False
        cls[m] = rule

    rowsx = _np.arange(h)[:, None]
    take(_np.broadcast_to(rowsx >= panel_row, (h, w)), "ui-panel")
    ui = _np.zeros((h, w), bool)
    for x0, y0, x1, y1 in rects.values():
        ui[y0:y1, x0:x1] = True
    take(ui, "ui-elements")
    if changed is None:
        changed = _np.zeros((h, w), bool)
    race = race_rows(changed)
    take(_np.broadcast_to(race[:, None], (h, w)), "capture-race-rows")
    changed = changed & ~race[:, None]
    take(game == e, "exact")
    # floors: per cell, the render and light model that make most pixels
    # exact (variant chosen first, light judged on it)
    key, u, v = _cell_geometry(h, w, origin, view)
    usable = free & (e == e0)
    vf = [x[crop] for x in floor_variants]
    lit, var = _explain_groups(usable, key, u, v, e, game, rows, vf, GROUP_MIN, null_rng,
                               accept, stats)
    take(lit, "game-lighting")
    take(var, "random-block-variant")
    # walls (and whatever else is left): per connected region, the same with
    # the wall variants and a light model over the region's box
    rest = free & (e == e0)
    lab = _label(rest)
    if lab.max():
        ys, xs = _np.indices((h, w))
        bb_x0 = _np.full(lab.max() + 1, w); bb_x1 = _np.zeros(lab.max() + 1)
        bb_y0 = _np.full(lab.max() + 1, h); bb_y1 = _np.zeros(lab.max() + 1)
        _np.minimum.at(bb_x0, lab.ravel(), xs.ravel()); _np.maximum.at(bb_x1, lab.ravel(), xs.ravel())
        _np.minimum.at(bb_y0, lab.ravel(), ys.ravel()); _np.maximum.at(bb_y1, lab.ravel(), ys.ravel())
        ru = (xs - bb_x0[lab]) / _np.maximum(bb_x1[lab] - bb_x0[lab], 1)
        rv = (ys - bb_y0[lab]) / _np.maximum(bb_y1[lab] - bb_y0[lab], 1)
        vw = [x[crop] for x in wall_variants]
        lit, var = _explain_groups(rest, lab, ru, rv, e, game, rows, vw, GROUP_MIN,
                                   null_rng, accept, stats)
        take(lit, "game-lighting")
        take(var, "random-block-variant")
    take(e != e0, "units-and-animated-objects")
    if changed.any():
        take(_unit_boxes(changed), "game-units-and-animation")
    counts["residual"] = int(free.sum())
    regions = []
    if free.any():
        lab = _label(free)
        for k in range(1, int(lab.max()) + 1):
            ys, xs = _np.nonzero(lab == k)
            regions.append({"pixels": int(len(ys)), "box": [int(xs.min()), int(ys.min()),
                                                           int(xs.max()) + 1, int(ys.max()) + 1]})
        regions.sort(key=lambda r: -r["pixels"])
    return {"counts": dict(counts), "regions": regions[:40], "region_count": len(regions),
            "classes": cls}


def _unit_boxes(changed, reach=UNIT_REACH):
    """The boxes around the groups of pixels the game itself changed."""
    h, w = changed.shape
    grown = changed.copy()
    for _ in range(reach):
        g2 = grown.copy()
        g2[1:, :] |= grown[:-1, :]
        g2[:-1, :] |= grown[1:, :]
        g2[:, 1:] |= grown[:, :-1]
        g2[:, :-1] |= grown[:, 1:]
        grown = g2
    lab = _label(grown)
    out = _np.zeros((h, w), bool)
    for k in range(1, int(lab.max()) + 1):
        ys, xs = _np.nonzero((lab == k) & changed)
        if len(ys):
            out[max(0, ys.min() - reach):ys.max() + reach + 1,
                max(0, xs.min() - reach):xs.max() + reach + 1] = True
    return out


def _label(mask):
    """4-connected components (scipy when present, else a small flood fill)."""
    try:
        from scipy import ndimage
        return ndimage.label(mask)[0]
    except ImportError:  # pragma: no cover
        lab = _np.zeros(mask.shape, _np.int32)
        n = 0
        for y0, x0 in zip(*_np.nonzero(mask)):
            if lab[y0, x0]:
                continue
            n += 1
            stack = [(y0, x0)]
            lab[y0, x0] = n
            while stack:
                y, x = stack.pop()
                for yy, xx in ((y + 1, x), (y - 1, x), (y, x + 1), (y, x - 1)):
                    if 0 <= yy < mask.shape[0] and 0 <= xx < mask.shape[1] and \
                            mask[yy, xx] and not lab[yy, xx]:
                        lab[yy, xx] = n
                        stack.append((yy, xx))
        return lab


def _town_render(rexe, rt, env, out, preset, name, extra_env=None, stdout=None):
    env2 = dict(env)
    env2.update(extra_env or {})
    img, idx = out / f"{name}.bmp", out / f"{name}.idx"
    p = SW.run(rexe, rt, [f"assets/tiles/ACT1/TOWN/{preset}.ds1", "1", "1", "--zoom=1:1",
                          "--headless", str(img), f"--headless-indices={idx}"], env2)
    m = re.search(r"software map origin (-?\d+) (-?\d+)", p.stdout or "")
    img.unlink(missing_ok=True)
    if stdout is not None:
        stdout.append(p.stdout or "")
    if p.returncode != 0 or m is None or not idx.is_file():
        return None, None
    w, h, ix, _ = read_dump(idx)
    world = _np.frombuffer(ix, _np.uint8).reshape(h, w).copy()
    idx.unlink(missing_ok=True)
    return world, (int(m.group(1)), int(m.group(2)))


def game_truth(exe, archives, out: Path, capture_dir=GAME_CAPTURE_DIR) -> dict:
    """The game-truth record (sealed): registration, per-rule counts, residual."""
    rec = {"schema": SCHEMA, "check": "game-truth", "rules": GAME_RULES,
           "capture": {k: v[0] for k, v in GAME_CAPTURE.items()},
           "contract": "test/equivalence/contracts/renderer-113c.json "
                       "(character parked at world 5638, 5521)"}
    if _np is None:
        rec.update(status="unavailable", reason="needs numpy")
        return C.seal(rec)
    try:
        cap = load_game_capture(capture_dir)
    except (OSError, ValueError) as exc:
        rec.update(status="unavailable", reason=f"capture: {exc}")
        return C.seal(rec)
    out.mkdir(parents=True, exist_ok=True)
    rt = out / "runtime-game-truth"
    rexe, env = SW.build(rt, exe, SW.ini_text(archives=archives, renderer="software"))
    env = {k: v for k, v in env.items() if not k.startswith("DS1EDIT_SW_")}
    lum = cap["palette"].astype(float) @ _np.array([0.299, 0.587, 0.114])
    game = cap["backbuffer"]
    tmpl = game[:GAME_PANEL_ROW]
    renders, regs = {}, {}
    for preset in TOWN_PRESETS:
        world, origin = _town_render(rexe, rt, env, out, preset, preset)
        if world is None:
            rec.update(status="unavailable", reason=f"{preset}: render failed")
            return C.seal(rec)
        renders[preset] = (world, origin)
        regs[preset] = register(world, tmpl, lum, cap["member"])
    ranked = sorted((p for p in regs if regs[p]), key=lambda p: -regs[p]["member"])
    rec["registration"] = regs
    if not ranked:
        rec.update(status="unavailable", reason="no preset could be registered")
        return C.seal(rec)
    best = ranked[0]
    reg = regs[best]
    world, origin = renders[best]
    th, tw = tmpl.shape
    base = []
    for dx, dy in ((400, 0), (-400, 0), (0, 300), (0, -300), (800, 400)):
        xx, yy = reg["x"] + dx, reg["y"] + dy
        if 0 <= xx <= world.shape[1] - tw and 0 <= yy <= world.shape[0] - th:
            base.append(float(cap["member"][world[yy:yy + th, xx:xx + tw], tmpl].mean()))
    reliable = (len(ranked) > 1 and reg["member"] - regs[ranked[1]]["member"] >= 0.05 and
                base and reg["member"] - max(base) >= 0.15 and
                reg["ncc_next"] is not None and reg["ncc"] - reg["ncc_next"] >= 0.1)
    rec["view"] = {"preset": best, "x": reg["x"], "y": reg["y"], "map_origin": list(origin),
                   "map_pixel_of_screen_0_0": [reg["x"] + origin[0], reg["y"] + origin[1]],
                   "baseline_member": [round(b, 4) for b in base], "reliable": bool(reliable)}
    if not reliable:
        rec.update(status="unavailable",
                   reason="the registration is not unambiguous (see registration)")
        return C.seal(rec)
    if reg["y"] + GAME_H > world.shape[0] or reg["x"] + GAME_W > world.shape[1]:
        rec.update(status="unavailable", reason="the view runs off the software render")
        return C.seal(rec)
    world_noobj, _ = _town_render(rexe, rt, env, out, best, f"{best}-noobj",
                                  {"DS1EDIT_SW_HIDE_OBJECTS": "1"})
    log = []
    first, _ = _town_render(rexe, rt, env, out, best, f"{best}-f1",
                            {"DS1EDIT_SW_BLOCK_VARIANT": "1"}, stdout=log)
    m = re.search(r"block-variant candidates up to (\d+)", "".join(log))
    if world_noobj is None or first is None or m is None:
        rec.update(status="unavailable", reason="an object-free or variant render failed")
        return C.seal(rec)
    nvar = int(m.group(1))
    floors, walls = [first], []
    for k in range(1, nvar):
        if k > 1:
            floors.append(_town_render(rexe, rt, env, out, best, f"{best}-f{k}",
                                       {"DS1EDIT_SW_BLOCK_VARIANT": str(k)})[0])
        walls.append(_town_render(rexe, rt, env, out, best, f"{best}-w{k}",
                                  {"DS1EDIT_SW_BLOCK_VARIANT": f"w{k}"})[0])
    if any(v is None for v in floors + walls):
        rec.update(status="unavailable", reason="a variant render failed")
        return C.seal(rec)
    rec["block_variants"] = {"candidates": nvar, "floor_renders": len(floors),
                             "wall_renders": len(walls)}
    kw = dict(changed=cap.get("changed"), floor_variants=floors, wall_variants=walls)
    claimed = ("exact", "game-lighting", "random-block-variant")
    # null views: the frame placed a few pixels off, where no block and no
    # light can be right; their best groups set the acceptance threshold
    null_views = [(f"view off by {dx},{dy}", (reg["x"] + dx, reg["y"] + dy))
                  for dx, dy in NULL_OFFSETS
                  if 0 <= reg["x"] + dx <= world.shape[1] - GAME_W and
                  0 <= reg["y"] + dy <= world.shape[0] - GAME_H]
    nulls, shares = {}, []
    for name, view2 in null_views:
        st = []
        rn = classify_game_frame(game, world, world_noobj, cap["rows"], origin, view2,
                                 stats=st, **kw)
        shares += [t[1] for t in st]
        nulls[name] = {"unthresholded": {k: rn["counts"][k] for k in claimed},
                       "best_group_share": round(max([t[1] for t in st] or [0]), 4)}
    accept = min(1.0, max(shares or [0.0]) + ACCEPT_MARGIN)
    rec["acceptance"] = {"share": round(accept, 4), "from": "max null group share + margin",
                         "margin": ACCEPT_MARGIN}
    stats = []
    res = classify_game_frame(game, world, world_noobj, cap["rows"], origin,
                              (reg["x"], reg["y"]), accept=accept, stats=stats, **kw)
    rec["groups"] = {"fitted": len(stats), "accepted": sum(1 for t in stats if t[1] >= accept)}
    for name, view2 in null_views:
        rn = classify_game_frame(game, world, world_noobj, cap["rows"], origin, view2,
                                 accept=accept, **kw)
        nulls[name]["thresholded"] = {k: rn["counts"][k] for k in claimed}
    rn = classify_game_frame(game, world, world_noobj, cap["rows"], origin,
                             (reg["x"], reg["y"]), accept=accept,
                             null_rng=_np.random.default_rng(13), **kw)
    nulls["random variant per group"] = {"thresholded": {k: rn["counts"][k] for k in claimed}}
    rec["null_tests"] = nulls
    _save_game_truth_images(out, cap["palette"], game, world[reg["y"]:reg["y"] + GAME_H,
                                                             reg["x"]:reg["x"] + GAME_W],
                            res["classes"])
    _np.savez_compressed(out / "game-truth-planes.npz", game=game, software=world[
        reg["y"]:reg["y"] + GAME_H, reg["x"]:reg["x"] + GAME_W],
        classes=_np.array(
            [list(GAME_RULES).index(k) if k else -1 for k in res["classes"].ravel()],
            dtype=_np.int8).reshape(GAME_H, GAME_W))
    rec["counts"] = res["counts"]
    rec["residual_regions"] = res["regions"]
    rec["residual_region_count"] = res["region_count"]
    rec["light"] = {"model": "flat or Gouraud (4 corner rows) per floor cell / wall region",
                    "corner_search": LIGHT_SEARCH, "group_min": GROUP_MIN}
    rec["status"] = "pass" if res["counts"]["residual"] == 0 else "mismatch"
    return C.seal(rec)


_CLASS_COLOURS = {"": (255, 0, 255), "ui-panel": (40, 40, 40), "ui-elements": (80, 80, 80),
                  "capture-race-rows": (120, 0, 0), "game-units-and-animation": (0, 200, 200),
                  "exact": (0, 0, 0), "game-lighting": (0, 60, 0),
                  "units-and-animated-objects": (0, 90, 200),
                  "random-block-variant": (200, 160, 0)}


def _save_game_truth_images(out, pal, game, sw, classes):
    from PIL import Image
    cls = _np.zeros(game.shape + (3,), _np.uint8)
    for k, rgb in _CLASS_COLOURS.items():
        cls[classes == k] = rgb
    strip = _np.concatenate([pal[game], pal[sw], cls], axis=1).astype(_np.uint8)
    Image.fromarray(strip).save(out / "game-truth.png")


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    r = sub.add_parser("run")
    r.add_argument("--exe", type=Path, required=True)
    r.add_argument("--game-dir", type=Path, default=SW.DEFAULT_GAME_DIR)
    r.add_argument("--out-dir", type=Path, required=True)
    r.add_argument("--maps", nargs="+", default=list(GATE_MAPS))
    r.add_argument("--zooms", nargs="+", default=list(ZOOMS), choices=ZOOMS)
    r.add_argument("--modes", nargs="+", default=list(MODES), choices=MODES)
    r.add_argument("--jobs", type=int, default=1)
    r.add_argument("--keep-steps", action="store_true")
    g = sub.add_parser("game-truth")
    g.add_argument("--exe", type=Path, required=True)
    g.add_argument("--game-dir", type=Path, default=SW.DEFAULT_GAME_DIR)
    g.add_argument("--capture-dir", type=Path, default=GAME_CAPTURE_DIR)
    g.add_argument("--out-dir", type=Path, required=True)
    args = ap.parse_args(argv)

    if args.cmd == "game-truth":
        out = args.out_dir.resolve()
        archives = SW.find_archives(args.game_dir)
        if len(archives) != len(SW.ARCHIVES) or not Path(args.exe).is_file():
            rec = C.seal({"schema": SCHEMA, "check": "game-truth", "status": "unavailable",
                          "reason": "game data or executable unavailable"})
        else:
            rec = game_truth(args.exe, archives, out, args.capture_dir)
        out.mkdir(parents=True, exist_ok=True)
        (out / "game-truth.json").write_text(json.dumps(rec, indent=1, sort_keys=True) + "\n",
                                             encoding="utf-8")
        print(json.dumps({k: rec.get(k) for k in ("status", "reason", "view", "counts")},
                         indent=1))
        return {"pass": 0, "mismatch": 1}.get(rec["status"], 2)

    out = args.out_dir.resolve()
    out.mkdir(parents=True, exist_ok=True)
    archives = SW.find_archives(args.game_dir)
    plan = [(m, z, mode) for m in args.maps for mode in args.modes for z in args.zooms]
    cases = []
    if len(archives) != len(SW.ARCHIVES) or not Path(args.exe).is_file():
        reason = (f"game data unavailable in {args.game_dir}"
                  if len(archives) != len(SW.ARCHIVES) else f"no executable at {args.exe}")
        cases = [parity_case(m, mode, None, None, None, zoom=z,
                             extra={"status": "unavailable", "reason": reason})
                 for m, z, mode in plan]
    else:
        lane = Lane(args.exe, archives, out, args.jobs)
        with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, args.jobs)) as pool:
            futs = [pool.submit(run_case, lane, m, z, mode, args.keep_steps)
                    for m, z, mode in plan]
            for f in futs:
                c = f.result()
                print(case_line(c), flush=True)
                cases.append(c)

    record = {"schema": SCHEMA, "rules": CONTRACT_RULES, "chain": list(CHAIN),
              "predicates": RULE_PREDICATES, "hud_label_rect": list(HUD_LABEL_RECT),
              "cases": cases}
    (out / "parity.json").write_text(json.dumps(record, indent=1, sort_keys=True) + "\n",
                                     encoding="utf-8")
    (out / "parity.md").write_text(markdown_table(cases), encoding="utf-8")
    if not cases or cases[0].get("reason", "").startswith(("game data", "no executable")):
        for c in cases:
            print(case_line(c))
    return exit_code(cases)


if __name__ == "__main__":  # pragma: no cover
    sys.exit(main())
