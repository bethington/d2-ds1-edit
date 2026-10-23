# How Diablo II 1.13c draws in 8 bits

This is the reference the software renderer (`renderer = software`) is built
against. It records what the original game does when it composes a frame in
palette indices, with addresses, so the editor can match it where that matters
and say where it chooses not to.

Machine-readable facts (hashes, formulas, scalars) are in
[`test/equivalence/contracts/renderer-113c.json`](../../test/equivalence/contracts/renderer-113c.json).
The raw bytes captured from the game stay under `tmp/reference-capture/`,
which is gitignored. They are game data and are never committed.

## Evidence and how far it goes

| Source | What it gave |
| --- | --- |
| Ghidra, `diablo2:/Vanilla/1.13c/*.dll`, read only | Decompiled and disassembled blitters, table builders, renderer function table, draw loop |
| d2-fleet member `10.0.10.30:8800` (`lod-113c`) | Idle, running the **D2Gdi** renderer. On the title screen and, with the maintainer's approval, in a single-player game in the Rogue Encampment (character "Anchor", parked at world position 5638, 5521). Function bytes, the live pointer table, every live colour table for two palettes, backbuffer snapshots, the presented frames, and call timings |
| `Pal.PL2` / `pal.dat` from the vanilla MPQs | The tables the game loads, used to check the formulas for all five acts |

All 58 listed functions in loaded modules have byte-identical live and file
copies (`live_bytes_match` in the contract). D2DDraw was not loaded on the
member, so its two functions are static evidence only.

The world draw loop's *structure* below comes from static analysis; its timing
and the in-game tables and backbuffer were measured live. After the captures
the character was saved and exited, and the member was left on the title
screen, as found.

Addresses are Ghidra addresses at the preferred image bases (D2CMP
`0x6fe10000`, D2Gdi `0x6f870000`, D2Gfx `0x6fa80000`, D2Win `0x6f8e0000`,
D2Client `0x6fab0000`, D2DDraw `0x6f8c0000`). Ghidra's names in these files are
often wrong, so the role is given here instead of the Ghidra name.

## Who does what

```
D2Client  world draw loop, bins, light per unit/tile, COF layer -> draw mode
   │  D2Gfx exports (thin wrappers over the renderer table at D2Gfx 0x6fa91268)
   ▼
D2Gdi / D2DDraw / D2Glide / D2Direct3D   renderer function table
   │  D2Gdi: table at 0x6f87b908, 54 entries
   ├─ sprites -> D2CMP RLE blitters (ordinals 10015, 10080, 10072)
   └─ tiles   -> D2Gfx tile blitters (table at D2Gfx 0x6fa90bf8)
D2Win     loads Pal.PL2 and builds the 72-entry table pointer list
```

The D2Gdi entries that matter, by index (byte offset = index × 4):

| # | Offset | Address | Role |
| --- | --- | --- | --- |
| 6 | 0x18 | `0x6f877180` | BeginScene: optionally zero `(h-47)*w` bytes |
| 8 | 0x20 | `0x6f876b40` | Present (see [Present](#backbuffer-and-present)) |
| 28 | 0x70 | `0x6f876a50` | SetPalette (256 `PALETTEENTRY`) |
| 29 | 0x74 | `0x6f876a30` | SetPaletteTables: copies 72 table pointers |
| 31 | 0x7c | `0x6f877f30` | DrawGroundTile → tile fn `+0x0c` |
| 33 | 0x84 | `0x6f8765e0` | DrawImage(cel, x, y, light, mode, palette) |
| 34 | 0x88 | `0x6f8764d0` | DrawShiftedImage (tint table instead of palette) |
| 36 | 0x90 | `0x6f876360` | DrawShadow |
| 39 | 0x9c | `0x6f875e50` | DrawWallTile → tile fn `+0x10` per block |
| 40 | 0xa0 | `0x6f875f70` | DrawTransWallTile → tile fn `+0x18` |
| 41 | 0xa4 | `0x6f8760a0` | DrawShadowTile → tile fn `+0x14` (or `+0x04`) |

D2Client reaches these through D2Gfx ordinals: 10076 DrawGroundTile, 10041
DrawImage, 10019 DrawShiftedImage, 10011 DrawShadow, 10001 DrawWallTile, 10058
DrawTransWallTile, 10069 DrawShadowTile.

## The colour tables

### Where they come from

The game does **not** rebuild the tables at run time. D2Win
`LoadPaletteFromArchive` (`0x6f8eef20`) reads
`data\global\palette\<name>\Pal.PL2` and copies it region by region into its own
globals. `SetupPaletteColorTables` (`0x6f8eee60`) then builds a list of 72
pointers, which D2Gdi copies to `0x6f87c558`. D2CMP
`BuildPaletteTransformTables` (`0x6fe1b930`) is the tool that produced the
`.PL2` files, and its formulas reproduce them exactly.

Two entries are computed at load and are not in the file:

- slot 70: `nearest(min(C*170/100, 255))`, the "brighten" table for a hovered
  unit;
- slot 71: `nearest(C.r, 0, 0)`. I did not find what uses it.

### The 72 pointers

| Slots | Contents | PL2 offset |
| --- | --- | --- |
| 0, 1, 2 | Alpha blend, source weight 191, 127, 63 | `0x3500`, `0x13500`, `0x23500` |
| 3–34 | Darkness levels L = 1..32 | `0x400 + (L-1)*256` |
| 35–50 | Highlight levels 1..16 | `0x2400` |
| 51 | Saturation variant | `0x3400` |
| 52–64 | Tints (DrawShiftedImage) | `0x6b627` |
| 65 | Additive | `0x33500` |
| 66 | Multiply | `0x43500` |
| 67 | Luminance-alpha (the "screen" table) | `0x5b500` |
| 68 | Self ramp | `0x6b500` |
| 69 | Small data block | `0x6b600` |
| 70, 71 | Brighten, red-only | computed |

### Formulas, all byte-exact

Every table result is snapped with D2CMP `FindNearestPaletteColor`
(`0x6fe19d30`, ordinal 10049). The generators call it as `(palette, 256, r, g, b)`:
it is a squared-Euclidean search over **all 256 entries, index 0 included**,
with a strict `<`, so the first minimum wins. The palette is the PL2 base, four
bytes R, G, B, pad.

Blend tables are indexed **`T[256*dst + src]`**. That is how the blitter reads
them (below), and it is how the generators lay them out: the outer loop walks
the source colour and moves one byte, while the inner loop walks the
destination colour and moves 256 bytes.

| Table | Per channel, D = destination, S = source, C = colour |
| --- | --- |
| alpha (a = 191 / 127 / 63) | `(D*(255-a) + S*a) / 255` |
| additive | `min(D+S, 255)` |
| multiply | `D*S / 255` |
| `0x5b500` | `m = max(S.r, S.g, S.b)`, then `(D*(255-m) + S*m) / 255` |
| darkness, L = 1..32 | `(C*L) >> 5` |
| highlight, L = 1..16 | `C + ((255-C)*L >> 4)` |
| self ramp `0x6b500` | `c + trunc((hi32(c*0x55555555) - c) / 2)` for c > 0 |

The `0x5b500` table is **not** a screen blend `s+d-s*d/255`. It is an alpha
blend whose source alpha is the source colour's brightest channel, so black
source pixels vanish and bright ones cover.

### Verification

- **Live (title screen, Sky palette).** Alpha ×3, additive, multiply, `0x5b500`,
  darkness, highlight, self ramp and slots 70 and 71 read from game memory are
  identical to `Sky\Pal.PL2` and to the formulas: 0 differences in each. D2Gfx's
  private copy of the darkness rows (`0x6fa91678`, used by the tile blitters)
  is also identical.
- **Live (Rogue Encampment, act 1 palette).** The same tables, read in game,
  are identical to `act1\Pal.PL2` and to the formulas: 0 differences in each.
- **All five acts.** Every formula above reproduces `act1..act5\Pal.PL2` with 0
  differences.
- **Controls.** Reading the alpha table transposed (`[src][dst]`) gives 65,072
  differences out of 65,536. A nearest search that skips index 0 (as the
  editor's `palette_find_closest` does) gives 354 darkness, 4,016 multiply and
  7 alpha mismatches on act 1 (act 2: 299, 2,888, 6; act 3: 377, 4,934, 9; act 4:
  332, 3,782, 10; act 5: 310, 3,100, 6). Those are exactly the counts the
  software-renderer prototype measured, so its mismatches are explained by the
  index-0 skip, not by a wrong formula.

## Sprites: the D2CMP RLE blitter

DrawImage (`0x6f8765e0`) does a trivial reject against the screen, picks the
tables, and calls D2CMP 10015 `BlitCelFrameHorizontalClipped` (`0x6fe21890`).
That dispatches through `0x6fe2d5c0[type]` to `0x6fe20270`. The routine has a
portable C path and 14 specialised assembly paths, chosen by the D2CMP flag at
`0x6fe87efc`. The flag was 0 on the member, so the assembly paths were in use.
The assembly paths I read (`0x6fe1f8a0`, `0x6fe1edd0`) give the same result as
the C path.

### Table selection (D2Gdi `0x6f8762e0`, mode in EAX)

| Draw mode | Blend table |
| --- | --- |
| 0 | slot 2 (`0x23500`, source 25 %) |
| 1 | slot 1 (`0x13500`, source 50 %) |
| 2 | slot 0 (`0x3500`, source 75 %) |
| 3 | slot 65 (additive) |
| 4 | slot 66 (multiply) |
| 5 | none (opaque) |
| 6 | slot 67 (`0x5b500`, luminance-alpha) |
| 7 | none; the *source* table becomes slot 70 (brighten) |

**COF `trans_b` is the draw mode, unchanged.** D2Client `0x6fb1dfe0` (the
per-layer draw-mode function): when the COF layer's transparency byte
(`+300`) is set, mode = the layer's `trans_b` byte (`+0x12d`); otherwise the
caller's default, 5. Other cases inside it: invisibility-type states force
mode 1, and in `0x6fb1c490` a hovered unit gets mode 7 with
`light = clamp(2*light, 0x40, 0xff)`.

### Darkness (light) selection

The DrawImage `light` argument is a byte. 255 means no darkness table; anything
else selects darkness row `light >> 3`, which is level `(light >> 3) + 1`.
There is no level 0. Light 0 gives level 1, `(C*1) >> 5`.

### The pixel operation

With `DARK` the darkness row, `BLEND` the mode's table, and `SHIFT` the
caller's palette (unit colour or tint) table:

```c
/* per opaque source pixel s over destination byte *d */
if (BLEND)  *d = BLEND[*d * 256 + (DARK ? DARK[s] : SHIFT ? SHIFT[s] : s)];
else        *d = DARK ? (SHIFT ? DARK[SHIFT[s]] : DARK[s]) : (SHIFT ? SHIFT[s] : s);
```

When both DARK and BLEND are set, SHIFT is ignored. The source is always
darkened **before** it is blended.

### RLE format and placement

```c
/* frame +0x00 flags (bit0 = rows top-down), +0x04 width, +0x08 height,
   +0x0c x offset, +0x10 y offset, +0x20 RLE data */
for each row:
   for (;;) { b = *p++;
      if (b & 0x80) { if (b == 0x80) break;  x += b & 0x7f; }   /* skip */
      else          { copy b bytes from p, through the tables;    /* literal */
                      p += b; x += b; } }
   dst += (flags & 1) ? pitch : -pitch;       /* bit0 clear: drawn bottom-up */
```

DC6 frames are stored in this shape. D2CMP converts DCC frames to it on load
(`CompressImageToRLE` `0x6fe1fd70`, called from `0x6fe20710`).

### Clipping

Vertically, whole rows are dropped. The first drawn row is
`y + yoffs` (bottom-up), and rows outside `[0, height)` are skipped, by
re-walking the RLE stream when they are at the start. Horizontally, every
literal run is cut to `[clipL, clipR)`. D2Gdi passes `[0, width)` from
`0x6f87ca98` / `0x6f87ca9c`. There is no horizontal mirroring anywhere in the
game's blitters. The D2CMP dispatch *aborts* (Fog assertion) when a frame is
wider than the pitch or has more rows than its height, rather than clipping
bad data.

### Shadows

DrawShadow (`0x6f876360`) → D2CMP 10072 (`0x6fe22480`) → `0x6fe1fec0`. It takes
the unit's own RLE sprite and:

- uses every second source row (the skip count is doubled), so the shadow is
  half height;
- moves each output row one pixel left of the one below it, a shear;
- writes `d = T[256*d + 0]`, with T = slot 0 (`0x3500`) when the D2Gfx
  settings flag at `0x6fa90be0 + 0x14` is set, and solid index 0 otherwise. The
  flag was 1 on the member.

`T[256*d + 0]` from `0x3500` equals darkness level 8 (PL2 `0x400 + 7*256`) in
all five act palettes, with 0 differences. So the shadow darkens what is
underneath to the level-8 row.

## Tiles: the D2Gfx blitters

D2Gfx hands D2Gdi a tile function table (`0x6fa90bf8`, stored at D2Gdi
`0x6f87ca94`):

| Offset | Address | Role |
| --- | --- | --- |
| +0x00 | `0x6fa8ae60` | Set target (bits, width, height) and build the row-offset table |
| +0x04 | `0x6fa89bf0` | DT1 RLE block, plain copy |
| +0x08 | `0x6fa8a890` | DT1 RLE block, one darkness row |
| +0x0c | `0x6fa8a960` | Ground tile: every block of the tile |
| +0x10 | `0x6fa8abf0` | Wall block, four-corner light |
| +0x14 | `0x6fa899c0` | Shadow block, alpha |
| +0x18 | `0x6fa89660` | Transparent wall block: darkness then alpha |

Block formats:

- **Isometric floor block** (block flag bit 2 clear): 15 rows with x offsets
  14, 12, …, 0, …, 14 and widths 4, 8, …, 32, …, 4 (tables at `0x6fa90c44`,
  `0x6fa90c80` and `0x6fa90cbc`); 256 bytes. **Every byte is written** through a
  darkness row (`0x6fa893e0`, `0x6fa8a760`). Index 0 is not transparent here.
- **RLE block** (walls, roofs, shadows and RLE floor blocks): byte pairs
  `(skip, count)`, then `count` literal bytes; `(0, 0)` ends a row; 32 rows.

Lighting:

- Each block gets four corner light bytes. `level = light >> 3`.
- If `|l1-l0| + |l3-l0| + |l2-l1| < 10`, or the D2Gfx settings flag at
  `+0x08` is set, the block is drawn **flat** with `l0`. At level 31 it is a
  plain copy; otherwise it goes through that one darkness row. The flag was 0
  on the member.
- Otherwise it is **Gouraud** shaded: a per-pixel level is interpolated through
  the 32×32×32 table D2Gfx builds at `0x6fa95450` (`0x6fa89dc0`), and each pixel
  is `dark[level][s]`.
- Walls (`0x6f875e50`) take two light bytes per 32-pixel column,
  `l[x>>5]` and `l[(x>>5)+1]`, so they are shaded left to right only.

Translucent tiles: a transparent wall's alpha byte `a` picks slot 0
(`a >= 0xc0`), slot 1 (`>= 0x80`) or slot 2 (`>= 0x40`); below `0x40` the block
is skipped. The source is darkened before the blend. A shadow tile
(orientation 13) is drawn with `a = 0xc0`: `d = alpha75[256*d + s]` when the
`+0x14` flag is set, and a plain copy when it is not.

## Draw order of a frame

From D2Client `0x6fb3b110` (the world draw). Walls, roofs, shadows and units
are first bucketed into an N×N grid of bins (`ctx + 0xeaa8`, side
`ctx + 0xeab0`) by `0x6fb2a5d0`. A bin index is
`(row - origin_y) * N + (col - origin_x)`. Bins are drawn in increasing index
order, so row-major.

**A bin is one DS1 tile, not a sub-tile.** Both tiles and units go through
D2Common ordinal 10512 (`0x6fd9da40`), which maps a world pixel `(x, y)` to
`col = floor((2y + x) / 160)`, `row = floor((2y - x) / 160)`. A tile drawn at
`x = (tx - ty) * 80`, `y = (tx + ty) * 40` therefore lands in bin `(tx, ty)`.
Wall and roof tiles use `(col, row - 1)`. A unit uses the tile under its
position (the same call, at `0x6fb2a8b4`).

**Units inside one bin are not depth-sorted.** `0x6fb2a500` appends each unit
to the bin's list (`+0x18`). The order is rooms in visit order, then within a
room its unit list (next pointer at unit `+0xe8`).

1. **Lower walls**, orientations 16–19 (`0x6fb4ec10`): every bin, each bin's
   list sorted by layer (`0x6fb29e20`).
2. **Floors** (`0x6fac4050`): room by room, layer 1 then layer 2 inside each
   room.
3. **Shadow pass** (`0x6fb4f270`), per bin, in the insertion order of the
   bin's `+0x10` list. `0x6fb2a5d0` appends a room's tile entries (flag 1:
   shadow tiles, orientation 13, binned one row up like walls) before its
   units. A unit in death mode or flagged as floor-level (a corpse) gets only a
   unit entry (flag 0) and **no shadow**; any other unit has its body in the
   main pass and, when its shadow flag (unit `+200` bit 7) is set, a shadow
   entry (flag 2) here. `0x6fb4f270` dispatches flag 0 to the unit draw, 2 to
   DrawShadow and 1 to DrawShadowTile. Within one room's bin, shadow tiles
   therefore come before the units' entries.
4. **Main pass** (`0x6fb4ee90`), per bin: first the bin's walls (every other
   orientation except 15), sorted by the 3-bit layer field
   `(flags >> 14) & 7` ascending and stable (`0x6fb2a340`); then **every unit in
   that bin**. A unit is lit from a 48×48 light grid (`0x6fbb520c`, 8 bytes a
   cell; the first byte becomes DrawImage's light).
5. **Roofs**, orientation 15 (`0x6fac3a00`): layer 1 across all bins, then
   layer 2, 3 and 4 (lists sorted by `0x6fb29d30`).
6. Lights (renderer entry 51; a stub in GDI), weather, screen fade.

Walls that hide the player fade between alpha 255 and 128 over 500 ms
(`0x6fb2a340`) and are then drawn with DrawTransWallTile.

### Compared with the editor (`src/render/preview.c`, `wpreview_draw_tiles`)

| Step | Game | Editor today |
| --- | --- | --- |
| Lower walls, floors, tile shadows | Three separate whole-view passes: all lower walls, then all floors, then all shadows | One pass, per tile: lower walls, floor, shadow of tile (x,y), then the next tile |
| Floor layers | Room by room, layer 1 then 2 | Per tile, sorted by `prop1` |
| Object shadows and floor-level objects | Interleaved per bin in the shadow pass, after the bin's shadow tiles; floor-level units cast no shadow | Pass 2 (all shadows), then pass 3 (all `orderflag 1` objects) |
| Walls and objects | Per bin: walls sorted by layer, then units | Per tile: walls sorted by `prop1`, then objects (`orderflag 0/2`) |
| Roofs | Layer-major: layer 1 everywhere, then 2, 3, 4 | Per tile, sorted by `prop1` |
| Special tiles (10/11) | Not drawn by the game | Optional pass 6 |

The editor is close in shape: both compose by spatial bin with walls before
the objects of the same cell. The differences that can change pixels are
these. Pass 1 interleaves per tile, where the game separates passes, so a
neighbour's floor can cover a lower wall or tile shadow in the editor but not
in the game. Walls and roofs within a cell are ordered by `prop1` instead of by
layer. And roofs are drawn tile-major instead of layer-major.

## Backbuffer and present

**D2Gdi**, the renderer the member runs:

- `0x6f876d00` creates an **8-bit, top-down DIB section**: `biHeight = -h`,
  `biBitCount = 8`, stride = width. Modes are 640×480, 800×600 and 1344×700. On
  the member: 800×600, stride 800.
- BeginScene can zero the first `(h - 47) * w` bytes, everything above the
  47-row control panel.
- SetPalette (`0x6f876a50`) turns the 256 `PALETTEENTRY`s into an `RGBQUAD`
  table (R and B swapped) and calls `SetPaletteEntries` on its `HPALETTE`.
- Present (`0x6f876b40`): `CreateCompatibleDC`, select the DIB,
  `SetDIBColorTable(0, 256, rgbquad)`, `SelectPalette` + `RealizePalette` on the
  window DC, `StretchBlt(..., SRCCOPY)` from w×h to the client rectangle,
  `GdiFlush`. The game itself never expands indices to RGB; GDI does it inside
  `StretchBlt`.

Checked live: two title-screen backbuffer snapshots agree with the presented
PNG on every static pixel (the button rectangle has 0 differences; only the
animated snow and flames differ between reads). The PNG's palette equals the
captured `RGBQUAD` table.

Checked in game (Rogue Encampment). Entering the game reallocated the DIB; it
is still 800×600 with stride 800. The backbuffer read straight after the
presented PNG differs in 14,493 of 480,000 pixels, all in the animated world
area (rows 0–551). The 47-row control panel (rows 553–599) is identical. The
uploaded `RGBQUAD` and `PALETTEENTRY` tables equal the act 1 PL2 base palette
in all 256 entries, so at the default gamma setting no gamma correction is
applied to the palette.

**D2DDraw** (static evidence only): `SetCooperativeLevel(0x11)` (exclusive,
fullscreen), `CreatePalette(DDPCAPS_8BIT)`, then `BltFast` of the 8-bit back
surface and `Flip` (`0x6f8c82f0`). The palette's `SetEntries` is called only
when it is marked dirty. The display hardware does the index-to-colour step.

What this means for the editor's present: the original never pays for an RGB
expansion in its own code. It hands an 8-bit surface plus a 256-entry colour
table to the OS or the hardware. For a windowed Allegro 5 build, the closest
equivalents are:

- on Windows, an 8-bit DIB section with `SetDIBColorTable` and `StretchBlt` or
  `BitBlt` to the window (GDI converts it, with no per-pixel code of ours);
- elsewhere, a GPU or GL texture of indices with the palette applied in a
  shader, when a GPU exists;
- on the no-GPU path, a single tight 8→32 bit lookup loop that writes straight
  into the locked video bitmap, without row-by-row Allegro calls.

The prototype's ~12 ms present at 1920×1080 is 4.3 times the pixels of 800×600.
GDI took 2.4 ms for 800×600 on the member, which scales to about 10 ms for
1080p, so a present of that size is in line with what GDI itself costs there.

## Frame timing

Measured on the member (Wine container, GDI renderer, title screen) with
fleet traces. Each record is the time spent inside the call.

| Call | n | Median | p90 | Max |
| --- | --- | --- | --- | --- |
| Present, D2Gdi `0x6f876b40` (`SetDIBColorTable` + `StretchBlt` 800×600) | 200 | 2.38 ms | 2.70 ms | 2.94 ms |
| Whole title-screen frame, D2Win 10024 `0x6f8f87e0` (compose + present) | 300 | 2.75 ms | 3.09 ms | 3.57 ms |
| BeginScene, D2Gdi `0x6f877180` | 200 | 0 µs | 1 µs | 12 µs |

The title screen composes a full 800×600 frame (background, animated overlays,
buttons) in about **0.4 ms**. Present is 87 % of the frame.

In game, Rogue Encampment, character standing still, 400 consecutive calls of
each:

| Call | Median | p90 | Max |
| --- | --- | --- | --- |
| Whole game frame, D2Client `0x6faf4230` | 3.62 ms | 3.91 ms | 4.58 ms |
| World draw, D2Client `0x6fb3b110` | 1.00 ms | 1.09 ms | 1.35 ms |
| — floors `0x6fac4050` | 0.53 ms | 0.58 ms | 0.72 ms |
| — shadow pass `0x6fb4f270` | 0.15 ms | 0.20 ms | 0.30 ms |
| — walls + units `0x6fb4ee90` | 0.16 ms | 0.19 ms | 0.27 ms |
| — roofs `0x6fac3a00` | 0.01 ms | 0.01 ms | 0.05 ms |
| BeginScene clear, D2Gdi `0x6f877180` | 0.07 ms | 0.12 ms | 0.21 ms |
| Present, D2Gdi `0x6f876b40` | 2.31 ms | 2.50 ms | 3.15 ms |

The medians add up: 1.00 world + 0.07 clear + 2.31 present = 3.38 of the
3.62 ms frame. The remaining ~0.24 ms is the UI, automap and text; I inferred
that from the sums and did not trace it separately. So the game composes an
800×600 world frame in about **1.3 ms**, and present is 64 % of its frame.
Floors are half the world draw: they are Gouraud-shaded per pixel, because the
low-quality flag was 0.

Scaled by pixel count, 800×600 to 1920×1080 is 4.32×: about 5.6 ms compose
and 10 ms GDI present. At 1080p the present still dominates.

All traces were disarmed (they stopped on their record limits). The member's
own trace spill file `Z:\state\d2trace.1.jsonl` holds the records. The member
was left on the title screen, as found.

## The two D2Gfx settings flags

The D2Gfx settings block is at `0x6fa90be0`.

- **`+0x08`, low quality** (`0x6fa90be8`). It is set by D2Gfx ordinal 10062 and
  toggled by 10053. Game.exe toggles it at start-up (`0x407754`) when byte
  `+0x0b` of its command-line structure is set; that is `-lq`. D2Client
  `0x6fb0a940` also toggles it, which I take to be an in-game option (inferred).
  When it is 1, every tile block is lit flat. Observed: 0.
- **`+0x14`, Blended Shadows** (`0x6fa90bf4`). It is set by D2Gfx ordinal 10033,
  called from D2Client `0x6fb13580` / `0x6fb135b0`, which read and write the
  registry value `Diablo II\Blended Shadows`. When it is 1, unit shadows and
  shadow tiles go through `alpha_src75`; when it is 0, the unit shadow is solid
  index 0 and shadow tiles are copied. Observed: 1.

## What the editor must match

1. **Nearest colour:** search all 256 entries, index 0 included, first minimum
   wins. Do not use `palette_find_closest` for game tables.
2. **Blend table orientation:** `T[256*dst + src]`, so the file byte is at
   `off + 256*dst + src`.
3. **`trans_b` → table:** 0→`0x23500`, 1→`0x13500`, 2→`0x3500`, 3→`0x33500`,
   4→`0x43500`, 5→opaque, 6→`0x5b500` (luminance-alpha, not screen).
4. **Order of operations:** darken the source first, then blend:
   `BLEND[256*d + DARK[s]]`.
5. **Darkness:** 32 rows, level = `(light >> 3) + 1`, light 255 = no table.
   Tiles at level 31 (flat) are copied.
6. **Unit shadow:** destination through darkness level 8 (= `0x3500` column 0),
   half height and sheared one pixel per row.
7. **Isometric floor blocks** are opaque, including index 0.
8. **Copy the tables from `Pal.PL2`.** The formulas are exact, but the file is
   what the game uses.

## Unknowns

Settled in game: the backbuffer and palette, live act 1 tables, in-game
timing, bin size (one tile), unit order within a bin (append order), and both
settings flags. What remains open:

- That the wall layer field `(flags >> 14) & 7` equals the DS1 layer index + 1
  is inferred (floors use 1–2, the roof pass walks 1–4). I did not trace the
  D2Common code that sets it.
- That D2Client `0x6fb0a940` is the in-game "Lighting Quality" option. It
  toggles the low-quality flag, but I did not trace the menu binding.
- What consumes slot 71.
