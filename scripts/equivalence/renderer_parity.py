"""Software-renderer parity with the GPU path (spec phase 1 gate, part 1).

For each map, zoom and mode, from private windowed-only runtimes that differ
only in `renderer =` (sw_runtime.build), render:

* the GPU path;
* the software path as it ships (the game's behaviour), twice at 1:1 to show
  it is deterministic, dumping its palette indices and tag plane;
* the software path with every GPU-compatibility switch on
  (DS1EDIT_SW_GPU_COMPAT=all, map_sw.h): each named fidelity rule put back
  to the GPU path's behaviour;
* when the two software renders differ, a chain of renders that gives the
  game's behaviour back one rule at a time (CHAIN order), so every pixel the
  rules change is counted against exactly one named rule.

Headless is ``--headless`` (the whole map); windowed (never fullscreen) is
``--selftest=60 --deterministic`` with a ``--selftest-shot`` and, for the
software path, ``--selftest-indices``. Zooms 2:1 .. 1:16.

Verdict per case. Every pixel where the GPU frame and the shipped software
frame differ must be explained by a named rule (CONTRACT_RULES), counted per
rule; anything else is the residual and fails the case:

* a pixel the rules change (shipped != all-switches render) is counted
  against the rule whose step of the chain changed it;
* the all-switches render must equal the GPU frame exactly, except
  - pixels the canvas wrote through a colour table (tag 1), which must stay
    within TABLE_PIXEL_BOUND per pixel and TABLE_MEAN_BOUND on average
    (colour-table-blend: the GPU blends continuously, a table snaps to the
    palette), and
  - pixels drawn by canvas_line (tag 2: editor-line-raster).

Local lane: needs the vanilla 1.13c install (sw_runtime.DEFAULT_GAME_DIR).

    python -m scripts.equivalence.renderer_parity run --exe bin/ds1edit.exe \\
        --out-dir tmp/sw-parity

Exit 0 when every case passed; 1 when any mismatched; 2 when anything was
unavailable (and nothing mismatched).
"""

from __future__ import annotations

import argparse
import concurrent.futures
import json
import os
import re
import shutil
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

try:  # numpy makes the full-map compares fast; the fallback keeps CI light
    import numpy as _np
except ImportError:  # pragma: no cover - exercised by a test that hides numpy
    _np = None

SCHEMA = "ds1edit.renderer-parity/2"
CORE_MAPS = ("act1_town", "act1_cave", "act2_desert", "act3_jungle", "act4_fortress",
             "act5_town")
ZOOMS = ("2:1", "1:1", "1:2", "1:4", "1:8", "1:16")
MODES = ("headless", "windowed")
SELFTEST_FRAMES = 60
COMPAT_ENV = "DS1EDIT_SW_GPU_COMPAT"

#: colour-table-blend bound, max-channel |RGB| between the GPU frame and the
#: all-switches software frame on a pixel written through a colour table.
TABLE_PIXEL_BOUND = 64
TABLE_MEAN_BOUND = 8.0
#: Windowed zoom-outs are drawn by the display's GPU, whose rasteriser rounds a
#: texel coordinate that lands exactly on a texel boundary (every destination
#: pixel at 1:N with N even) either way. Those pixels are checked against the
#: four boundary variants of the all-switches render (DS1EDIT_SW_ZOOM_LOW);
#: what still differs is counted under zoom-decimation as unverified and may
#: not exceed this fraction of the frame.
ZOOM_UNVERIFIED_BOUND = 0.025
ZOOM_LOW_ENV = "DS1EDIT_SW_ZOOM_LOW"
ZOOM_VARIANTS = ("x", "y", "xy")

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


def _rule(cls: str, excludes: str, why: str, source: str) -> dict:
    return {"class": cls, "excludes": excludes, "why": why, "source": source}


_SWITCH = "switch"         # counted exactly through its map_sw compat switch
CONTRACT_RULES = {
    # --- fidelity rules: the software path follows the game, the GPU path does not
    "editor-pass1-interleave": _rule(
        _SWITCH, "pixels where a later cell's lower wall or a cell's shadow tile is drawn "
        "over another cell's floor (or under it) in a different order",
        "the game draws every lower wall, then every floor, then the shadow pass; the GPU "
        "path draws lower wall, floors and shadow tiles cell by cell",
        "D2Client 0x6fb3b110; map_sw.c header"),
    "editor-layer-order-prop1": _rule(
        _SWITCH, "pixels where two layers of one cell overlap and prop1 orders them "
        "differently from the layer index",
        "the game draws a cell's floor and wall layers by layer index; the editor's GPU "
        "path sorts them by prop1", "D2Client 0x6fb2a340; map_sw.c header"),
    "roof-layer-major": _rule(
        _SWITCH, "pixels where roofs of different layers and cells overlap",
        "the game draws roof layer 1 across the view, then 2, 3, 4; the GPU path draws "
        "roofs cell by cell", "D2Client 0x6fac3a00"),
    "floor-layer-major": _rule(
        _SWITCH, "pixels where a cell's second floor layer and a later cell's first "
        "overlap", "the game draws floors layer by layer across the room (the DS1 taken "
        "as one room); the GPU path cell by cell", "D2Client 0x6fac4050"),
    "iso-floor-index0-transparent": _rule(
        _SWITCH, "index-0 pixels inside an isometric floor block (and what shows "
        "through them on the GPU path)", "the game writes every pixel of an isometric "
        "floor block, index 0 included; the GPU path treats index 0 as transparent",
        "D2Gfx 0x6fa893e0"),
    "wall-bin-row-up": _rule(
        _SWITCH, "pixels where an object (or unit shadow) of cell (c, r) and a wall (or "
        "shadow tile) of cell (c, r + 1) overlap", "the game bins walls and shadow tiles "
        "one row up (D2Common 10512), so bin (c, r) draws the walls of cell (c, r + 1) "
        "before the objects of cell (c, r); the GPU path draws a tile's walls, then "
        "that tile's objects. Named by this gate (Task 13)", "map_sw_tile_bin; Task 9"),
    "shadow-tile-bin-order": _rule(
        _SWITCH, "pixels where a shadow tile and a unit shadow of a different bin overlap",
        "the game's shadow pass is per bin, its shadow tiles before its units; the GPU "
        "path draws every shadow tile (pass 1) before any object shadow (pass 2)",
        "D2Client 0x6fb2a5d0 / 0x6fb4f270 (traced)"),
    "unit-bin-order": _rule(
        _SWITCH, "pixels where two objects of one tile overlap",
        "the game keeps a bin's units in insertion order (the DS1's object order); the "
        "GPU path sorts them by sub-tile (drawing_order)", "D2Client 0x6fb2a500"),
    "floor-level-objects-in-shadow-pass": _rule(
        _SWITCH, "pixels where a floor-level (orderflag 1) object and a shadow of a later "
        "bin overlap", "the game draws floor-level units in the shadow pass, per bin; the "
        "GPU path draws every shadow, then every orderflag 1 object",
        "D2Client 0x6fb2a5d0"),
    "floor-level-objects-no-shadow": _rule(
        _SWITCH, "the shadow pixels of floor-level objects",
        "the game queues no shadow for a floor-level unit; the GPU path draws one",
        "D2Client 0x6fb2a5d0"),
    "cof-shadow-shear": _rule(
        _SWITCH, "unit-shadow pixels: the sprite's own shape on the GPU path, the game's "
        "half-height sheared shadow here", "the game's unit shadow geometry",
        "D2CMP 0x6fe1fec0"),
    "cof-shadow-level": _rule(
        _SWITCH, "unit-shadow pixels darkened by a different amount",
        "the game darkens through darkness level 8; the GPU path tints black at "
        "1 - L/32, L = trans_a ? 28 : 10", "PL2 0x3500 column 0; renderer-113c.json"),
    "shadow-tile-table": _rule(
        _SWITCH, "shadow-tile pixels in the default display mode 3",
        "the game draws shadow tiles through alpha75; the GPU path at 50 % alpha",
        "DrawShadowTile, PL2 0x3500"),
    "blend-mode-tables": _rule(
        _SWITCH, "pixels of translucent COF layers (trans_b 0-4, 6)",
        "the game blends through the D2CMP tables; the GPU path through Allegro blenders "
        "that approximate each mode", "D2CMP tables 0x23500, 0x13500, 0x3500, add, mul, "
        "0x5B500"),
    "cof-mode-7-brighten": _rule(
        _SWITCH, "pixels of trans_b 7 layers", "the game's hovered-unit brighten; the GPU "
        "path draws trans_b 7 opaque", "renderer-113c.json draw_modes"),
    "zoom-decimation": _rule(
        _SWITCH, "at 1:2 .. 1:16, pixels whose source texel differs",
        "the GPU path draws 1:1 bitmaps scaled down and point-samples each destination "
        "pixel's centre (source pixel N*k + N/2, measured: not bilinear); the software "
        "copies keep source pixel N*k (index_buf_scale_down). The switch samples the "
        "centre (SC_ZOOM_CENTRE), so the count is exact", "spritecache.h"),
    # --- comparison rules
    "colour-table-blend": _rule(
        "bounded", "pixels the canvas wrote through a colour table (tag 1) where the "
        "all-switches frame differs from the GPU frame",
        "the GPU blends RGB continuously; a table snaps each blend to the palette, as "
        "the game does. Bounded: max-channel |RGB| <= TABLE_PIXEL_BOUND per pixel and "
        "<= TABLE_MEAN_BOUND on average, else a mismatch",
        "test_render_blit, test_render_sw_tables, test_render_map_sw*"),
    "editor-line-raster": _rule(
        "exclusion", "pixels written by canvas_line (tag 2): unknown-tile markers, grid",
        "Bresenham versus the GPU line rasterizer; editor overlays only",
        "test_render_canvas"),
    "palshift-zero": _rule(
        "reported", "nothing: a COF pixel palette-shifted onto index 0 is transparent on "
        "the software path and shows up as a residual pixel",
        "index 0 is the seam's transparency key", "first_diff of the case"),
    "light-mode-per-cell": _rule(
        "not-exercised", "nothing: parity runs in tile mode (MOD_T), never MOD_L",
        "night mode lights per cell here, per corner on the GPU path",
        "test_render_map_sw light tests"),
    "selection-tint-cm-trans": _rule(
        _SWITCH, "pixels of the selected / flagged cells (windowed: the tile under the "
        "pinned mouse)", "the software path tints through CM_TRANS, (src + dst) / 2, the "
        "50 % look the maintainer chose; the GPU path draws the tint (a,a,a,a) under the "
        "editor's non-premultiplied blender, 0.25 src + 0.5 dst", "Task 9 ruling; "
        "a5_clear / misc_draw_screen blender"),
}
TAG_RULES = {1: "colour-table-blend", 2: "editor-line-raster"}


# ---- reading ---------------------------------------------------------------

def read_dump(path) -> tuple:
    data = Path(path).read_bytes()
    if len(data) < 17 or data[:8] != b"DS1IDX1\0":
        raise ValueError(f"{path} is not a DS1IDX1 dump")
    w, h = struct.unpack("<II", data[8:16])
    has_tags = data[16] == 1
    n = w * h
    need = 17 + n * (2 if has_tags else 1)
    if len(data) != need:
        raise ValueError(f"{path} is {len(data)} bytes, expected {need}")
    return w, h, data[17:17 + n], (data[17 + n:] if has_tags else None)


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
    px = mm[:, :w * bpp_b].reshape(h, w, bpp_b)
    rgb = _np.ascontiguousarray(px[:, :, 2::-1] if bpp_b == 3 else px[:, :, 2::-1][:, :, :3])
    if not top_down:
        rgb = rgb[::-1]
    return w, h, _np.ascontiguousarray(rgb)


def read_rgb(path):
    """(w, h, pixels): pixels an H x W x 3 uint8 array with numpy, RGB bytes without."""
    path = Path(path)
    if _np is not None and path.suffix.lower() == ".bmp":
        r = _read_bmp_numpy(path)
        if r is not None:
            return r
    from PIL import Image
    Image.MAX_IMAGE_PIXELS = None
    with Image.open(path) as img:
        img = img.convert("RGB")
        w, h = img.size
        raw = img.tobytes()
    if _np is not None:
        return w, h, _np.frombuffer(raw, dtype=_np.uint8).reshape(h, w, 3)
    return w, h, raw


# ---- comparing -------------------------------------------------------------

def _empty_result() -> dict:
    return {"status": "pass", "stage": None, "compared": 0, "differing": 0, "residual": 0,
            "excluded": {}, "first_diff": None,
            "table": {"pixels": 0, "max": 0, "mean": 0.0,
                      "pixel_bound": TABLE_PIXEL_BOUND, "mean_bound": TABLE_MEAN_BOUND}}


def _analyse_numpy(w, h, g, s, idx, tags, c, cidx, ctags, chain, out, variants=None):
    n = w * h
    g = g.reshape(n, 3)
    s = s.reshape(n, 3)
    c = c.reshape(n, 3)
    idx = _np.frombuffer(idx, dtype=_np.uint8)
    cidx = _np.frombuffer(cidx, dtype=_np.uint8)
    ct = (_np.frombuffer(ctags, dtype=_np.uint8) if ctags is not None
          else _np.zeros(n, _np.uint8))
    differing = _np.any(g != s, axis=1)
    out["differing"] = int(differing.sum())
    explained = _np.zeros(n, bool)

    # rules: shipped != all-switches, attributed along the chain
    by_rules = idx != cidx
    if by_rules.any():
        assigned = _np.zeros(n, bool)
        prev = cidx
        for rule, step in chain or ():
            cur = _np.frombuffer(step, dtype=_np.uint8)
            ch = (prev != cur) & by_rules & ~assigned
            k = int((ch & differing).sum())
            if k:
                out["excluded"][rule] = out["excluded"].get(rule, 0) + k
            assigned |= ch
            prev = cur
        if chain and not _np.array_equal(prev, idx):
            out.update(status="mismatch", stage="chain",
                       reason="the last step of the attribution chain is not the shipped render")
        lost = by_rules & ~assigned & differing
        if lost.any():
            out["excluded"]["unattributed"] = int(lost.sum())
        explained |= by_rules & assigned

    # the all-switches frame against the GPU frame
    dc = _np.any(g != c, axis=1)
    if variants:
        # hardware zoom-out: the GPU took the texel on the other side of a
        # boundary, i.e. it equals one of the boundary variants here
        vs = [v.reshape(n, 3) for v in variants]
        vmatch = _np.zeros(n, bool)
        for v in vs:
            vmatch |= _np.all(g == v, axis=1)
        zd = dc & vmatch
        out["zoom_check"]["boundary_texel"] = int(zd.sum())
        k = int((zd & differing & ~explained).sum())
        if k:
            out["excluded"]["zoom-decimation"] = out["excluded"].get("zoom-decimation", 0) + k
        explained |= zd
        dc &= ~vmatch
    bad = dc & (ct != 1) & (ct != 2)
    t1 = dc & (ct == 1)
    over = _np.zeros(n, bool)
    if t1.any():
        err = _np.abs(g[t1].astype(_np.int16) - c[t1].astype(_np.int16)).max(axis=1)
        for v in (vs if variants else ()):
            err = _np.minimum(err, _np.abs(g[t1].astype(_np.int16) -
                                           v[t1].astype(_np.int16)).max(axis=1))
        out["table"].update(pixels=int(t1.sum()), max=int(err.max()),
                            mean=round(float(err.mean()), 3))
        over[_np.flatnonzero(t1)[err > TABLE_PIXEL_BOUND]] = True
        bad |= over
        ok1 = t1 & ~over
        k = int((ok1 & differing & ~explained).sum())
        if k:
            out["excluded"]["colour-table-blend"] = k
        explained |= ok1
    t2 = dc & (ct == 2)
    k = int((t2 & differing & ~explained).sum())
    if k:
        out["excluded"]["editor-line-raster"] = k
    explained |= t2
    if "unattributed" in out["excluded"]:
        bad |= by_rules & differing & ~explained
    if variants:
        # left after the variants: an exact pixel, or a table pixel whose layer the
        # GPU sampled on the other side of a boundary than its neighbours
        unver = dc & ((ct == 0) | over)
        out["zoom_check"]["unverified"] = int(unver.sum())
        k = int((unver & differing & ~explained).sum())
        if k:
            out["excluded"]["zoom-decimation"] = out["excluded"].get("zoom-decimation", 0) + k
        explained |= unver
        bad &= ~unver
    residual = bad | (differing & ~explained)
    out["residual"] = int(residual.sum())
    if out["residual"]:
        i = int(_np.argmax(residual))
        out["first_diff"] = [i % w, i // w]
        out["first_rgb"] = {"gpu": [int(v) for v in g[i]], "software": [int(v) for v in s[i]],
                            "index": int(idx[i]), "tag": int(ct[i])}
    out["compared"] = n - sum(v for k2, v in out["excluded"].items() if k2 != "unattributed")


def _analyse_python(w, h, g, s, idx, tags, c, cidx, ctags, chain, out):
    n = w * h
    steps = [(rule, step) for rule, step in (chain or ())]
    errs = []
    excl = out["excluded"]
    for i in range(n):
        gi, si, ci = g[3 * i:3 * i + 3], s[3 * i:3 * i + 3], c[3 * i:3 * i + 3]
        diff = gi != si
        out["differing"] += diff
        explained = False
        if idx[i] != cidx[i]:
            prev, who = cidx[i], None
            for rule, step in steps:
                if step[i] != prev and who is None:
                    who = rule
                prev = step[i]
            if who is not None:
                explained = True
                if diff:
                    excl[who] = excl.get(who, 0) + 1
            elif diff:
                excl["unattributed"] = excl.get("unattributed", 0) + 1
        t = ctags[i] if ctags is not None else 0
        bad = False
        if gi != ci:
            if t == 1:
                e = max(abs(gi[k] - ci[k]) for k in range(3))
                errs.append(e)
                if e > TABLE_PIXEL_BOUND:
                    bad = True
                else:
                    if diff and not explained:
                        excl["colour-table-blend"] = excl.get("colour-table-blend", 0) + 1
                    explained = True
            elif t == 2:
                if diff and not explained:
                    excl["editor-line-raster"] = excl.get("editor-line-raster", 0) + 1
                explained = True
            else:
                bad = True
        if bad or (diff and not explained):
            out["residual"] += 1
            if out["first_diff"] is None:
                out["first_diff"] = [i % w, i // w]
    if steps and bytes(steps[-1][1]) != bytes(idx):
        out.update(status="mismatch", stage="chain",
                   reason="the last step of the attribution chain is not the shipped render")
    if errs:
        out["table"].update(pixels=len(errs), max=max(errs),
                            mean=round(sum(errs) / len(errs), 3))
    out["compared"] = n - sum(v for k2, v in excl.items() if k2 != "unattributed")


def compare(gpu_png, sw_png, dump, *, compat_png=None, compat_dump=None,
            chain=None, variants=None) -> dict:
    """Compare the GPU frame with the shipped software frame (sw_png + dump).

    compat_png/compat_dump: the all-switches render (default: the shipped one,
    so only tags can explain a difference). chain: [(rule, step dump), ...],
    step k with the game behaviour of CHAIN[0..k] given back, the last step
    being the shipped render. variants: the all-switches render's texel-
    boundary variants (windowed zoom-outs drawn by a hardware GPU)."""
    out = _empty_result()
    if variants:
        out["zoom_check"] = {"boundary_texel": 0, "unverified": 0,
                       "unverified_bound": ZOOM_UNVERIFIED_BOUND}
        if _np is None:
            out.update(status="unavailable", stage="inputs",
                       reason="texel-boundary variants need numpy")
            return out
    try:
        gw, gh, g = read_rgb(gpu_png)
        sw_w, sw_h, s = read_rgb(sw_png)
        w, h, idx, tags = read_dump(dump)
        if compat_png is not None:
            cw, ch, c = read_rgb(compat_png)
            cdw, cdh, cidx, ctags = read_dump(compat_dump)
        else:
            cw, ch, c, cdw, cdh, cidx, ctags = sw_w, sw_h, s, w, h, idx, tags
        steps = [(rule, read_dump(p)) for rule, p in (chain or ())]
        vimgs = [read_rgb(p) for p in (variants or ())]
    except (OSError, ValueError) as exc:
        out.update(status="unavailable", stage="inputs", reason=str(exc))
        return out
    sizes = {(gw, gh), (sw_w, sw_h), (w, h), (cw, ch), (cdw, cdh)}
    sizes |= {(st[0], st[1]) for _, st in steps}
    sizes |= {(v[0], v[1]) for v in vimgs}
    if len(sizes) != 1:
        out.update(status="mismatch", stage="size",
                   reason=f"gpu {gw}x{gh}, software {sw_w}x{sw_h}, dump {w}x{h}, "
                          f"compat {cw}x{ch}")
        return out
    stepdata = [(rule, st[2]) for rule, st in steps]
    if _np is not None:
        _analyse_numpy(w, h, g, s, idx, tags, c, cidx, ctags, stepdata, out,
                       [v[2] for v in vimgs])
    else:
        _analyse_python(w, h, bytes(g), bytes(s), idx, tags, bytes(c), cidx, ctags,
                        stepdata, out)
    if out["status"] == "pass":
        if out["residual"]:
            out.update(status="mismatch", stage="final_rgb")
        elif variants and out["zoom_check"]["unverified"] > ZOOM_UNVERIFIED_BOUND * w * h:
            out.update(status="mismatch", stage="zoom_bound",
                       reason=f"{out['zoom_check']['unverified']} unverified zoom pixels > "
                              f"{ZOOM_UNVERIFIED_BOUND:.1%} of the frame")
        elif out["table"]["mean"] > TABLE_MEAN_BOUND:
            out.update(status="mismatch", stage="table_bound",
                       reason=f"colour-table-blend mean error {out['table']['mean']} > "
                              f"{TABLE_MEAN_BOUND}")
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
        case.update(compare(gpu_png, sw_png, dump, **compare_kw))
        if extra:
            case.update(extra)
    if case["status"] not in C.STATUSES:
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
    def render(rts, renderer, map_name, zoom, mode, image, indices=None, compat=None,
               zoom_low=None):
        exe, rt, env = rts[renderer]
        env = dict(env)
        env.pop(COMPAT_ENV, None)
        env.pop(ZOOM_LOW_ENV, None)
        if compat:
            env[COMPAT_ENV] = compat
        if zoom_low:
            env[ZOOM_LOW_ENV] = zoom_low
        for f in (image, indices):
            if f is not None:
                Path(f).unlink(missing_ok=True)
        if mode == "headless":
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


#: A windowed run is a real window: a stray key or click (the editor reads the
#: keyboard even under --deterministic) can switch its mode mid-run, which shows
#: in the status line's white words. Such a case is re-run, at most this many times in all.
WINDOWED_ATTEMPTS = 3
STATUS_ROWS = 10          # the bottom status line ("Cell (x, y) ... Mode : Tiles")


def run_case(lane: Lane, map_name: str, zoom: str, mode: str, keep_steps=False) -> dict:
    attempts = WINDOWED_ATTEMPTS if mode == "windowed" else 1
    for attempt in range(1, attempts + 1):
        rts = lane.acquire()
        try:
            case = _run_case(lane, rts, map_name, zoom, mode, keep_steps)
        finally:
            lane.release(rts)
        if case.get("stage") not in ("process", "status_line") or attempt == attempts:
            break
    if attempts > 1:
        case = dict(case)
        case["attempts"] = attempt
        case = C.seal({k: v for k, v in case.items() if k != "digest"})
    return case


def _status_rows(path):
    w, h, px = read_rgb(path)
    if h < 10 * STATUS_ROWS:
        return None                   # not a window with a status line
    # the white glyphs only: the line is drawn over the map, whose pixels may
    # differ legitimately; a mode switch changes the words ("Sub-Cell", "Night")
    if _np is not None:
        rows = _np.asarray(px)[h - STATUS_ROWS:]
        return _np.all(rows == 255, axis=2).tobytes()
    raw = bytes(px)[3 * w * (h - STATUS_ROWS):]
    return bytes(raw[i:i + 3] == bytes((255, 255, 255)) for i in range(0, len(raw), 3))


def _run_case(lane, rts, map_name, zoom, mode, keep_steps):
    d = lane.out / map_name / f"{mode}-{zoom.replace(':', '_')}"
    d.mkdir(parents=True, exist_ok=True)
    e = _ext(mode)
    gpu, sw, swi = d / f"gpu{e}", d / f"sw{e}", d / "sw.idx"
    cmp_img, cmp_idx = d / f"compat{e}", d / "compat.idx"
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
    ok, pc = lane.render(rts, "software", map_name, zoom, mode, cmp_img, cmp_idx, compat="all")
    if not ok:
        return fail("process", f"all-switches render exit {pc.returncode}", pc)
    if "map_sw: gpu-compat" not in pc.stdout:
        return fail("compat", "the all-switches render did not report its switches", pc)

    status = _status_rows(sw) if mode == "windowed" else None

    def same_status(path):
        return status is None or _status_rows(path) == status

    for p in (gpu, cmp_img):
        if not same_status(p):
            return fail("status_line", f"{p.name}: the status line differs (input reached "
                                       "the window?)")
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
                                 compat=",".join(rest))
            if not ok:
                return fail("process", f"chain step {rule} exit {pk.returncode}", pk)
            if not same_status(st_img):
                return fail("status_line", f"chain step {rule}: the status line differs")
            st_img.unlink(missing_ok=True)
            chain.append((rule, st_idx))
            if read_dump(st_idx)[2] == game:
                break                         # the remaining rules change nothing here
        extra["chain_steps"] = len(chain)
    variants = []
    if mode == "windowed" and zoom not in ("1:1", "2:1"):
        for low in ZOOM_VARIANTS:
            v_img = d / f"compat-low{low}{e}"
            ok, pv = lane.render(rts, "software", map_name, zoom, mode, v_img, None,
                                 compat="all", zoom_low=low)
            if not ok:
                return fail("process", f"texel variant {low} exit {pv.returncode}", pv)
            if not same_status(v_img):
                return fail("status_line", f"texel variant {low}: the status line differs")
            variants.append(v_img)
    case = parity_case(map_name, mode, gpu, sw, swi, extra=extra, zoom=zoom,
                       compat_png=cmp_img, compat_dump=cmp_idx, chain=chain,
                       variants=variants or None)
    if not keep_steps:
        for _, p in chain:
            if p != swi:
                Path(p).unlink(missing_ok=True)
    case = dict(case)
    case["seconds"] = round(time.time() - t0, 1)
    return C.seal({k: v for k, v in case.items() if k != "digest"})


# ---- report ----------------------------------------------------------------

def case_line(c: dict) -> str:
    excl = ", ".join(f"{k}={v}" for k, v in sorted(c.get("excluded", {}).items()))
    t = c.get("table") or {}
    return (f"{c['status']:12} {c['map']:14} {c['mode']:9} {c.get('zoom', ''):5} "
            f"differing={c.get('differing')} residual={c.get('residual')} "
            f"table[max={t.get('max')} mean={t.get('mean')}] first={c.get('first_diff')} "
            f"excluded[{excl}]{' ' + c['reason'] if c.get('reason') else ''}")


def markdown_table(cases: list) -> str:
    rules = sorted({k for c in cases for k in c.get("excluded", {})})
    head = ["map", "mode", "zoom", "pixels", "differing"] + rules + \
           ["table max/mean", "residual", "verdict"]
    lines = ["| " + " | ".join(head) + " |", "|" + "---|" * len(head)]
    for c in cases:
        pixels = c.get("compared", 0) + sum(v for k, v in c.get("excluded", {}).items()
                                            if k != "unattributed")
        t = c.get("table") or {}
        row = [c["map"], c["mode"], c.get("zoom", ""), str(pixels), str(c.get("differing"))]
        row += [str(c.get("excluded", {}).get(r, 0)) for r in rules]
        row += [f"{t.get('max', 0)}/{t.get('mean', 0)}", str(c.get("residual")),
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
# then put in one class, in this order:

GAME_CAPTURE_DIR = REPO_ROOT / "tmp" / "reference-capture" / "game"
GAME_CAPTURE = {"backbuffer": ("backbuffer_town.bin", 480000,
                               "9a18ef7d24b1f9a4382cfd3edabb8015bc9389bacbfa7bb7c7c9cb24d6404d81"),
                "palette": ("gdi_rgbquad_town.bin", 1024,
                            "d76edc3b81393fe8606a48dffd189556561d632fc8f0d6c432e2dd59d1fe4426"),
                "dark": ("gfx_dark_copy.bin", 8192, None),
                "dark49": ("dark49.bin", 12544, None)}
GAME_W, GAME_H, GAME_PANEL_ROW = 800, 600, 552
TOWN_PRESETS = ("townN1", "townE1", "townS1", "townW1")
#: UI drawn over the world above the panel rows, measured on the capture
#: (x0, y0, x1, y1), end-exclusive.
GAME_UI_RECTS = {"left globe": (0, 505, 118, 552), "right globe": (682, 505, 800, 552),
                 "Help (H) hint": (712, 390, 773, 442), "mouse cursor": (166, 123, 201, 155),
                 "mini panel": (322, 527, 476, 552)}
VARIANT_CELL_CONSISTENCY = 0.9      # measured: matching cells 0.94-1.00, others <= 0.89
RACE_ROW_FRACTION = 0.5

GAME_RULES = {
    "ui-panel": "rows 552-599: the control panel; the editor draws no game UI",
    "ui-elements": "the globes' tops, the mini panel, the Help (H) hint and the mouse cursor above "
                   "row 552 "
                   "(GAME_UI_RECTS, measured on the capture)",
    "capture-race-rows": "rows where the backbuffer and the frame presented straight after "
                         "it differ on half the row or more: the read raced the game's own "
                         "drawing (renderer-113c.json frame_check_in_game)",
    "exact": "the game's index equals the software path's (compared, not excluded)",
    "game-lighting": "the game's index is a darkness row of the software path's index "
                     "(D2's light map: ambient, the player's light radius, torches); the "
                     "editor has no game light map outside MOD_L. Verified per pixel: "
                     "game == dark[L][software] for some row L of the live table",
    "units-and-animated-objects": "pixels where the software path draws a DS1 object "
                                  "(render with and without objects differ) and the game "
                                  "differs: NPCs and the player move, animations run on "
                                  "the game's clock",
    "game-units-and-animation": "connected regions the rules above leave that contain "
                                "pixels the game itself changed between the backbuffer and "
                                "the frame presented straight after it: the player, NPCs, "
                                "flames, the quest marker (the editor draws none of them "
                                "there)",
    "random-block-variant": "pixels of floor cells less than 90 % consistent with the "
                            "software path: the game picks one of a key's blocks "
                            "at random by rarity, the editor always shows the first block "
                            "with the highest rarity (misc.c); the variant is not verified "
                            "per block",
    "residual": "everything else; listed as connected regions",
}


def _sha256(path) -> str:
    import hashlib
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
    rows = [r for r in out["dark"].reshape(32, 256)] + list(out["dark49"].reshape(49, 256)[:32])
    member = _np.zeros((256, 256), bool)
    member[_np.arange(256), _np.arange(256)] = True
    for r in rows:
        member[_np.arange(256), r] = True
    out["member"] = member              # member[software index, game index]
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


def classify_game_frame(game, world, world_noobj, member, origin, view, rects=GAME_UI_RECTS,
                        panel_row=GAME_PANEL_ROW, changed=None):
    """Per-rule pixel counts of the game frame against the software view.

    game: H x W game indices; world, world_noobj: the software renders (whole
    map, with and without objects); origin: the map pixel of world[0, 0];
    view: (x, y) of the game frame in world."""
    from collections import OrderedDict
    h, w = game.shape
    vx, vy = view
    e = world[vy:vy + h, vx:vx + w]
    e0 = world_noobj[vy:vy + h, vx:vx + w]
    cls = _np.full((h, w), "", dtype=object)
    counts = OrderedDict((k, 0) for k in GAME_RULES)
    free = _np.ones((h, w), bool)

    def take(mask, rule):
        m = mask & free
        counts[rule] += int(m.sum())
        free[m] = False
        cls[m] = rule

    rows = _np.arange(h)[:, None]
    take(_np.broadcast_to(rows >= panel_row, (h, w)), "ui-panel")
    ui = _np.zeros((h, w), bool)
    for x0, y0, x1, y1 in rects.values():
        ui[y0:y1, x0:x1] = True
    take(ui, "ui-elements")
    if changed is None:
        changed = _np.zeros((h, w), bool)
    race = changed.mean(axis=1) >= RACE_ROW_FRACTION
    take(_np.broadcast_to(race[:, None], (h, w)), "capture-race-rows")
    changed = changed & ~race[:, None]
    take(game == e, "exact")
    consistent = member[e, game]
    take(consistent, "game-lighting")
    take(e != e0, "units-and-animated-objects")
    # floor cells: map pixel -> cell, consistency over the cell's free pixels
    mx = _np.arange(w)[None, :] + vx + origin[0] - 80
    my = _np.arange(h)[:, None] + vy + origin[1] - 40
    cx = _np.floor((mx / 80.0 + my / 40.0) / 2.0 + 0.5).astype(_np.int64)
    cy = _np.floor((my / 40.0 - mx / 80.0) / 2.0 + 0.5).astype(_np.int64)
    cx, cy = _np.broadcast_to(cx, (h, w)), _np.broadcast_to(cy, (h, w))
    world_px = (rows < panel_row) & ~ui & (e == e0)
    key = (cx - cx.min()) * (int(cy.max() - cy.min()) + 1) + (cy - cy.min())
    tot = _np.bincount(key[world_px], minlength=int(key.max()) + 1)
    ok = _np.bincount(key[world_px & consistent], minlength=int(key.max()) + 1)
    frac = _np.where(tot > 0, ok / _np.maximum(tot, 1), 1.0)
    variant = frac[key] < VARIANT_CELL_CONSISTENCY
    # regions of what is left (variant cells aside) that the game animates
    left = free & ~variant
    if left.any() and changed.any():
        lab = _label(left)
        hit = _np.unique(lab[changed & left])
        take(_np.isin(lab, hit[hit > 0]), "game-units-and-animation")
    take(variant & (e == e0), "random-block-variant")   # not over an editor object
    counts["residual"] = int(free.sum())
    regions = []
    if free.any():
        lab = _label(free)
        for k in range(1, int(lab.max()) + 1):
            ys, xs = _np.nonzero(lab == k)
            if len(ys) >= 50:
                regions.append({"pixels": int(len(ys)), "box": [int(xs.min()), int(ys.min()),
                                                               int(xs.max()) + 1, int(ys.max()) + 1]})
        regions.sort(key=lambda r: -r["pixels"])
    return {"counts": dict(counts), "regions": regions[:20], "classes": cls}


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
    lum = cap["palette"].astype(float) @ _np.array([0.299, 0.587, 0.114])
    game = cap["backbuffer"]
    tmpl = game[:GAME_PANEL_ROW]
    renders, regs = {}, {}
    for preset in TOWN_PRESETS:
        env2 = dict(env)
        img, idx = out / f"{preset}.bmp", out / f"{preset}.idx"
        p = SW.run(rexe, rt, [f"assets/tiles/ACT1/TOWN/{preset}.ds1", "1", "1", "--zoom=1:1",
                              "--headless", str(img), f"--headless-indices={idx}"], env2)
        m = re.search(r"software map origin (-?\d+) (-?\d+)", p.stdout or "")
        if p.returncode != 0 or m is None or not idx.is_file():
            rec.update(status="unavailable", reason=f"{preset}: render failed ({p.returncode})")
            return C.seal(rec)
        w, h, ix, _ = read_dump(idx)
        world = _np.frombuffer(ix, _np.uint8).reshape(h, w)
        renders[preset] = (world, (int(m.group(1)), int(m.group(2))))
        regs[preset] = register(world, tmpl, lum, cap["member"])
        img.unlink(missing_ok=True)
    ranked = sorted((p for p in regs if regs[p]), key=lambda p: -regs[p]["member"])
    rec["registration"] = regs
    if not ranked:
        rec.update(status="unavailable", reason="no preset could be registered")
        return C.seal(rec)
    best = ranked[0]
    reg = regs[best]
    world, origin = renders[best]
    # baseline: the membership score of the frame at unrelated places in the same map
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
    env3 = dict(env)
    env3["DS1EDIT_SW_HIDE_OBJECTS"] = "1"
    img, idx = out / f"{best}-noobj.bmp", out / f"{best}-noobj.idx"
    p = SW.run(rexe, rt, [f"assets/tiles/ACT1/TOWN/{best}.ds1", "1", "1", "--zoom=1:1",
                          "--headless", str(img), f"--headless-indices={idx}"], env3)
    if p.returncode != 0 or not idx.is_file():
        rec.update(status="unavailable", reason="object-free render failed")
        return C.seal(rec)
    w, h, ix, _ = read_dump(idx)
    world_noobj = _np.frombuffer(ix, _np.uint8).reshape(h, w)
    img.unlink(missing_ok=True)
    # the full 800 x 600 frame: rows past the map (if any) count as residual
    if reg["y"] + GAME_H > world.shape[0] or reg["x"] + GAME_W > world.shape[1]:
        rec.update(status="unavailable", reason="the view runs off the software render")
        return C.seal(rec)
    res = classify_game_frame(game, world, world_noobj, cap["member"], origin,
                              (reg["x"], reg["y"]), changed=cap.get("changed"))
    _save_game_truth_images(out, cap["palette"], game, world[reg["y"]:reg["y"] + GAME_H,
                                                             reg["x"]:reg["x"] + GAME_W],
                            res["classes"])
    rec["counts"] = res["counts"]
    rec["residual_regions"] = res["regions"]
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
    r.add_argument("--maps", nargs="+", default=list(CORE_MAPS))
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
              "table_bound": {"pixel": TABLE_PIXEL_BOUND, "mean": TABLE_MEAN_BOUND},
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
