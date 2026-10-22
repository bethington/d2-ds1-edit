/* Derived from win_ds1edit by Paul Siramy (originally wPreview.c).
 * See NOTICE at the repository root for attribution and license status.
 *
 * See map_sw.h. The per-cell drawing (block lookup, placement, F9 markers,
 * selection, layer masks) follows wpreview_draw_f / _w / _s / _r / _sp and
 * wpreview_draw_tile_grid in preview.c; the pass order, layer order, floor
 * opacity and lighting follow the original game (docs/reference/
 * d2-software-renderer.md). Every knowing difference from the GPU path is a
 * named parity-rule candidate for Task 13:
 *
 *   editor-pass1-interleave      GPU: lower wall, floor, shadow per tile.
 *                                Here: all lower walls, all floors, then the
 *                                shadow pass (D2Client 0x6fb3b110).
 *   editor-layer-order-prop1     GPU: a cell's floor and wall layers sorted by
 *                                prop1. Here: by layer index, stable
 *                                (0x6fb2a340; floors layer 1 then 2).
 *   roof-layer-major             GPU: roofs tile by tile. Here: layer 1 across
 *                                the view, then 2, 3, 4 (0x6fac3a00).
 *   floor-layer-major            Floors are drawn layer by layer across the
 *                                whole DS1, taken as one room (the game goes
 *                                room by room; a DS1 has no room split here).
 *   iso-floor-index0-transparent GPU: index 0 of a floor is transparent. Here:
 *                                every pixel of an isometric floor block is
 *                                written, index 0 included (D2Gfx 0x6fa893e0);
 *                                pixels outside the blocks stay transparent.
 *   light-table-rows             GPU: MOD_L corner brightness multiplies RGB.
 *                                Here: the brightness is the game's light byte,
 *                                darkness row (light >> 3) + 1, 255 = none.
 *   light-flat-threshold         Corners within 10 are lit flat with the
 *                                top-left light (low-quality flag 0); at row
 *                                31 a flat block is a plain copy.
 *   light-gouraud-rows           The game interpolates through a 32x32x32
 *                                table (0x6fa95450) whose exact rounding is not
 *                                recovered; here the row is interpolated
 *                                bilinearly between the corner rows.
 *   editor-light-dark-skip       GPU: skips a floor whose corners are all <= 7.
 *                                Here: drawn through darkness row 1.
 *   fade-table-alpha50           GPU: faded layers (shadow mode 2, roofs in
 *                                MOD_L) are a 50 % alpha. Here: the game's
 *                                50 % table, PL2 0x13500.
 *   shadow-tile-table            GPU: shadow tiles in the default mode 3 are a
 *                                50 % alpha. Here: the game's shadow-tile
 *                                table, alpha75 (PL2 0x3500; DrawShadowTile,
 *                                a = 0xc0, Blended Shadows on). Modes 0-2 stay
 *                                editor display options.
 *   selection-tint-cm-trans      Selection keeps the GPU path's 50 % look
 *                                through CM_TRANS (maintainer decision).
 *   shadow-tile-bin-inferred     Shadow tiles are binned like walls (one row
 *                                up) and drawn after the bin's floor-level
 *                                units; inferred, not traced.
 *
 * The unit slots of the shadow and main passes (sw_bin_floor_units,
 * sw_bin_units) are where Task 10 draws objects.
 *
 * Assumptions (inferred, not traced in the game; Task 13's live-frame parity
 * checks them):
 *   - A DS1 is one room, so floors are layer-major across the whole DS1.
 *   - Shadow tiles are binned like walls (one row up) and come after the
 *     bin's floor-level units in the shadow pass.
 *   - Corner lights l0..l3 are top-left, top-right, bottom-right,
 *     bottom-left, and the flat test (< 10) is on light bytes, not levels.
 *   - The editor's MOD_L brightness (0..255) is the game's light byte.
 *   - Gouraud rows are a bilinear interpolation of the corner rows; the
 *     game's 32x32x32 table (0x6fa95450) rounding is not recovered.
 *   - The wall layer field (flags >> 14) & 7 is the DS1 layer index + 1. */

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "structs.h"
#include "core/palette.h"
#include "render/canvas.h"
#include "render/map_sw.h"
#include "render/spritecache.h"
#include "render/sw_tables.h"
#include "render/view_geom.h"

/* The sprite cache's zoom codes are ZOOM_E's values. */
typedef char map_sw_zoom_codes_match[((SC_ZOOM_21 + 0) == (ZM_21 + 0) &&
                                      (SC_ZOOM_11 + 0) == (ZM_11 + 0) &&
                                      (SC_ZOOM_12 + 0) == (ZM_12 + 0) &&
                                      (SC_ZOOM_14 + 0) == (ZM_14 + 0) &&
                                      (SC_ZOOM_18 + 0) == (ZM_18 + 0) &&
                                      (SC_ZOOM_116 + 0) == (ZM_116 + 0) &&
                                      (SC_ZOOM_MAX + 0) == (ZM_MAX + 0)) ? 1 : -1];

/* ---- labels --------------------------------------------------------------- */

#define MAP_SW_TEXT_MAX 1024
static MAP_SW_TEXT s_text[MAP_SW_TEXT_MAX];
static int         s_text_count;

static void sw_text(int32_t x, int32_t y, uint8_t color, const char *text)
{
   MAP_SW_TEXT *t;

   if ((text == NULL) || (s_text_count >= MAP_SW_TEXT_MAX))
      return;
   t = &s_text[s_text_count++];
   t->x = x;
   t->y = y;
   t->color = color;
   snprintf(t->text, sizeof(t->text), "%s", text);
}

int map_sw_text_count(void)
{
   return s_text_count;
}

const MAP_SW_TEXT *map_sw_text_at(int i)
{
   return ((i >= 0) && (i < s_text_count)) ? &s_text[i] : NULL;
}

/* ---- context and frame canvas ------------------------------------------- */

static SW_TABLES   *s_tables[ACT_MAX];
static const UBYTE *s_tables_src[ACT_MAX];
static long         s_tables_len[ACT_MAX];

int map_sw_prepare_context(MAP_SW_CONTEXT *ctx, int pal_idx, int32_t light_x, int32_t light_y)
{
   if (ctx == NULL)
      return 0;
   memset(ctx, 0, sizeof(*ctx));
   if ((pal_idx < 0) || (pal_idx >= ACT_MAX))
      return 0;
   if ((s_tables[pal_idx] == NULL) ||
       (s_tables_src[pal_idx] != glb_ds1edit.d2_pal[pal_idx]) ||
       (s_tables_len[pal_idx] != glb_ds1edit.pal_size[pal_idx]))
   {
      if (s_tables[pal_idx] == NULL)
      {
         s_tables[pal_idx] = (SW_TABLES *) malloc(sizeof(SW_TABLES));
         if (s_tables[pal_idx] == NULL)
            return 0;
      }
      s_tables_src[pal_idx] = NULL;
      if (!sw_tables_build(s_tables[pal_idx], glb_ds1edit.d2_pal[pal_idx],
                           glb_ds1edit.pal_size[pal_idx]))
         return 0;
      s_tables_src[pal_idx] = glb_ds1edit.d2_pal[pal_idx];
      s_tables_len[pal_idx] = glb_ds1edit.pal_size[pal_idx];
   }
   ctx->tables      = s_tables[pal_idx];
   ctx->trans       = &glb_ds1edit.cmap[CM_TRANS][pal_idx].data[0][0];
   ctx->fade        = sw_tables_blend(ctx->tables, 1);
   ctx->shadow      = sw_tables_blend(ctx->tables, 2);
   ctx->placeholder = palette_find_closest(&glb_ds1edit.vga_pal[pal_idx], 255, 0, 255);
   ctx->light_x     = light_x;
   ctx->light_y     = light_y;
   return 1;
}

static DS1_CANVAS s_frame;
static int        s_frame_tags;

DS1_CANVAS *map_sw_frame_canvas(int32_t w, int32_t h, int with_tags)
{
   with_tags = with_tags ? 1 : 0;
   if ((s_frame.pixels == NULL) || (s_frame.w != w) || (s_frame.h != h) ||
       (s_frame_tags != with_tags))
   {
      canvas_destroy(&s_frame);
      if (!canvas_create(&s_frame, w, h, with_tags))
         return NULL;
      s_frame_tags = with_tags;
   }
   return &s_frame;
}

const DS1_CANVAS *map_sw_last_canvas(void)
{
   return (s_frame.pixels != NULL) ? &s_frame : NULL;
}

/* ---- bins ------------------------------------------------------------------ */

static int32_t sw_floor_div(int64_t a, int64_t b)
{
   int64_t q = a / b;
   if (((a % b) != 0) && ((a < 0) != (b < 0)))
      q--;
   return (int32_t) q;
}

void map_sw_bin_of_pixel(int32_t x, int32_t y, int32_t tile_w, int *col, int *row)
{
   if (tile_w <= 0)
      tile_w = 160;
   if (col != NULL)
      *col = sw_floor_div(2 * (int64_t) y + x, tile_w);
   if (row != NULL)
      *row = sw_floor_div(2 * (int64_t) y - x, tile_w);
}

static void sw_cell_anchor(const DS1_S *d, int x, int y, int *mx, int *my)
{
   *mx = y * -d->tile_w / 2 + x * d->tile_w / 2;
   *my = y * d->tile_h / 2 + x * d->tile_h / 2;
}

void map_sw_tile_bin(int ds1_idx, int x, int y, int kind, int *col, int *row)
{
   const DS1_S *d = &glb_ds1[ds1_idx];
   int mx, my, c, r;

   sw_cell_anchor(d, x, y, &mx, &my);
   map_sw_bin_of_pixel(mx, my, d->tile_w, &c, &r);
   if (kind == MAP_SW_BIN_WALL)
      r--;
   if (col != NULL)
      *col = c;
   if (row != NULL)
      *row = r;
}

/* ---- sprites ------------------------------------------------------------- */

static int sw_zoom(int ds1_idx)
{
   int z = (int) glb_ds1[ds1_idx].cur_zoom;
   return ((z < ZM_21) || (z >= ZM_MAX)) ? ZM_11 : z;
}

static void sw_frame_view(uint8_t *pixels, int w, int h, DS1EDIT_INDEX_FRAME *f)
{
   memset(f, 0, sizeof(*f));
   f->width      = w;
   f->height     = h;
   f->stride     = w;
   f->pixels     = pixels;
   f->pixels_len = (size_t) w * (size_t) h;
}

static CACHED_TILE *sw_block_tile(int dt1_idx, int block_idx)
{
   CACHED_TILE *ct;

   if ((dt1_idx < 0) || (dt1_idx >= DT1_MAX) || (glb_dt1[dt1_idx].block_cache[ZM_11] == NULL) ||
       (block_idx < 0) || (block_idx >= glb_dt1[dt1_idx].block_num))
      return NULL;
   ct = glb_dt1[dt1_idx].block_cache[ZM_11][block_idx];
   if ((ct == NULL) || (ct->indices == NULL) || (ct->width <= 0) || (ct->height <= 0))
      return NULL;
   return ct;
}

static const BLOCK_S *sw_block_header(int dt1_idx, int block_idx)
{
   if ((dt1_idx < 0) || (dt1_idx >= DT1_MAX) || (glb_dt1[dt1_idx].bh_buffer == NULL) ||
       (block_idx < 0) || (block_idx >= glb_dt1[dt1_idx].block_num))
      return NULL;
   return (const BLOCK_S *) glb_dt1[dt1_idx].bh_buffer + block_idx;
}

/* Does the block header promise pixels? dt1_all_zoom_make() skips blocks with
   no size (or an absurd one) and leaves them without a bitmap or index data;
   those draw nothing on either path. Anything else without data is a decode
   failure and gets the placeholder. size_y is the in-place adjusted value. */
static const BLOCK_S *sw_block_header_with_pixels(int dt1_idx, int block_idx)
{
   const BLOCK_S *b = sw_block_header(dt1_idx, block_idx);
   long w, h;

   if (b == NULL)
      return NULL;
   w = ((b->orientation == 10) || (b->orientation == 11)) ? 160 : b->size_x;
   h = -b->size_y;
   if ((w <= 0) || (h <= 0) || (w > 2048) || (h > 2048) || (b->tiles_number <= 0))
      return NULL;
   return b;
}

/* The magenta box for a block that should have pixels and has none. */
static const DS1_RLE *sw_placeholder(const MAP_SW_CONTEXT *ctx, int ds1_idx,
                                     int dt1_idx, int block_idx, int *w1)
{
   const BLOCK_S *hdr = sw_block_header_with_pixels(dt1_idx, block_idx);
   int            mul, div;
   char           what[120];

   if (hdr == NULL)
      return NULL;
   snprintf(what, sizeof(what), "%s block %d", glb_dt1[dt1_idx].name, block_idx);
   spritecache_log_failure_once(hdr, what);
   if (!sc_zoom_ratio(sw_zoom(ds1_idx), &mul, &div))
      return NULL;
   *w1 = 160;
   return spritecache_placeholder(160 * mul / div, 80 * mul / div, ctx->placeholder);
}

/* Wall, roof, shadow and special blocks: index 0 is transparent (RLE). w1 is
   the 1:1 width, which the GPU path's light corners are measured with. */
static const DS1_RLE *sw_block_sprite(const MAP_SW_CONTEXT *ctx, int ds1_idx,
                                      int dt1_idx, int block_idx, int *w1)
{
   CACHED_TILE        *ct = sw_block_tile(dt1_idx, block_idx);
   DS1EDIT_INDEX_FRAME f;

   if (ct != NULL)
   {
      *w1 = ct->width;
      sw_frame_view(ct->indices, ct->width, ct->height, &f);
      return spritecache_get(ct, &f, sw_zoom(ds1_idx));   /* NULL = decimated to nothing */
   }
   return sw_placeholder(ctx, ds1_idx, dt1_idx, block_idx, w1);
}

static uint16_t sw_u16(const UBYTE *p) { return (uint16_t) (p[0] | (p[1] << 8)); }

static int32_t sw_i32(const UBYTE *p)
{
   return (int32_t) ((uint32_t) p[0] | ((uint32_t) p[1] << 8) |
                     ((uint32_t) p[2] << 16) | ((uint32_t) p[3] << 24));
}

static void sw_mask_put(uint8_t *m, int w, int h, int x, int y)
{
   if ((x >= 0) && (x < w) && (y >= 0) && (y < h))
      m[y * w + x] = 1;
}

/* The pixels the game writes for a floor tile: every pixel of each isometric
   block, and every literal pixel of an RLE block. Built from the DT1's
   sub-tile headers with the same placement and bounds checks as
   dt1_all_zoom_make() / decode_sub_tile_*(), so it covers every pixel the
   decoder wrote. 0 (no mask) when the DT1 bytes are not loaded, the block is
   not an orientation-0 floor, its size does not match the index tile, or no
   pixel is marked. */
static int sw_floor_mask(int dt1_idx, int block_idx, const CACHED_TILE *ct,
                         DS1EDIT_INDEX_FRAME *mask)
{
   static const int xjump[15] = { 14, 12, 10, 8, 6, 4, 2, 0, 2, 4, 6, 8, 10, 12, 14 };
   static const int nbpix[15] = { 4, 8, 12, 16, 20, 24, 28, 32, 28, 24, 20, 16, 12, 8, 4 };
   const BLOCK_S *b = sw_block_header(dt1_idx, block_idx);
   const UBYTE   *buf;
   int64_t        buff_len;
   uint8_t       *m;
   int            w, h, s, marked = 0;

   if ((b == NULL) || (glb_dt1[dt1_idx].buffer == NULL) || (b->orientation != 0))
      return 0;
   w = ct->width;
   h = ct->height;
   if ((w != b->size_x) || (h != -b->size_y))
      return 0;
   buf      = (const UBYTE *) glb_dt1[dt1_idx].buffer;
   buff_len = glb_dt1[dt1_idx].buff_len;
   m = (uint8_t *) calloc((size_t) w * (size_t) h, 1);
   if (m == NULL)
      return 0;

   for (s = 0; s < b->tiles_number; s++)
   {
      int64_t      hdr = (int64_t) b->tiles_ptr + 20 * (int64_t) s;
      const UBYTE *st, *data;
      int          x0, y0, format, length, x = 0, y = 0;
      int32_t      data_offset;

      if ((b->tiles_ptr < 0) || (hdr < 0) || (hdr + 20 > buff_len))
         break;
      st          = buf + hdr;
      x0          = (int16_t) sw_u16(st);
      y0          = (int16_t) sw_u16(st + 2);          /* floors: y_add is 0 */
      format      = (int16_t) sw_u16(st + 8);
      length      = sw_u16(st + 10);
      data_offset = sw_i32(st + 16);
      if ((data_offset < 0) || ((int64_t) b->tiles_ptr + data_offset > buff_len) ||
          ((int64_t) length > buff_len - b->tiles_ptr - (int64_t) data_offset))
         continue;
      data = buf + b->tiles_ptr + data_offset;

      if (format == 0x0001)
      {
         if (length != 256)
            continue;
         for (y = 0; y < 15; y++)
            for (x = 0; x < nbpix[y]; x++)
               sw_mask_put(m, w, h, x0 + xjump[y] + x, y0 + y);
         marked = 1;
         continue;
      }
      while (length >= 2)
      {
         int b1 = data[0], b2 = data[1];

         data += 2;
         length -= 2;
         if (b1 || b2)
         {
            x += b1;
            if (b2 > length)
               b2 = length;
            length -= b2;
            data += b2;
            while (b2-- > 0)
            {
               sw_mask_put(m, w, h, x0 + x, y0 + y);
               x++;
               marked = 1;
            }
         }
         else
         {
            x = 0;
            y++;
         }
      }
   }
   if (!marked)
   {
      free(m);
      return 0;
   }
   sw_frame_view(m, w, h, mask);
   return 1;
}

/* Floor blocks: opaque inside the isometric blocks, index 0 included
   (iso-floor-index0-transparent). Without the DT1 bytes there is no block
   shape, and index 0 stays transparent as in the GPU path. */
static const DS1_RLE *sw_floor_sprite(const MAP_SW_CONTEXT *ctx, int ds1_idx,
                                      int dt1_idx, int block_idx, int *w1)
{
   CACHED_TILE        *ct = sw_block_tile(dt1_idx, block_idx);
   DS1EDIT_INDEX_FRAME f, mask;
   const DS1_RLE      *r;
   int                 z = sw_zoom(ds1_idx);

   if (ct == NULL)
      return sw_placeholder(ctx, ds1_idx, dt1_idx, block_idx, w1);
   *w1 = ct->width;
   r = spritecache_find_opaque(ct, z);
   if (r != NULL)
      return r;
   sw_frame_view(ct->indices, ct->width, ct->height, &f);
   if (sw_floor_mask(dt1_idx, block_idx, ct, &mask))
   {
      r = spritecache_get_opaque_masked(ct, &f, &mask, z);
      free(mask.pixels);
      return r;
   }
   return spritecache_get(ct, &f, z);
}

/* ---- lighting -------------------------------------------------------------- */

/* The editor's MOD_L brightness at a map point (the GPU path's model), taken
   as the game's light byte: 255 = untouched. */
static uint8_t sw_light_at(const MAP_SW_CONTEXT *ctx, int px, int py)
{
   int dist = wpreview_light_dist(px, py, ctx->light_x, ctx->light_y);

   if (dist < 200)
      return 255;
   if (dist > 500)
      return 0;
   return (uint8_t) (255 - ((dist - 200) * 255 / (500 - 200)));
}

int map_sw_tile_light_is_flat(const uint8_t l[4])
{
   return (abs((int) l[1] - (int) l[0]) + abs((int) l[3] - (int) l[0]) +
           abs((int) l[2] - (int) l[1])) < 10;
}

/* Corners l[0..3] = top-left, top-right, bottom-right, bottom-left. */
static void sw_draw_lit(DS1_CANVAS *cv, const MAP_SW_CONTEXT *ctx, const DS1_RLE *spr,
                        int32_t x, int32_t y, const uint8_t l[4])
{
   if (map_sw_tile_light_is_flat(l))
   {
      if ((l[0] >> 3) == 31)
         canvas_blit_rle(cv, spr, x, y, 0);
      else
         canvas_blit_rle_lit(cv, spr, x, y, 0, ctx->tables->dark[(l[0] >> 3) + 1]);
      return;
   }
   canvas_blit_rle_gouraud(cv, spr, x, y, (const uint8_t (*)[256]) ctx->tables->dark,
                           (l[0] >> 3) + 1, (l[1] >> 3) + 1, (l[2] >> 3) + 1, (l[3] >> 3) + 1);
}

/* GPU path's floor corners: the anchor, the 1:1 width across, a tile down. */
static void sw_floor_lights(const MAP_SW_CONTEXT *ctx, const DS1_S *d, int mx, int my,
                            int w1, uint8_t l[4])
{
   l[0] = sw_light_at(ctx, mx, my);
   l[1] = sw_light_at(ctx, mx + w1, my);
   l[2] = sw_light_at(ctx, mx + w1, my + d->tile_h);
   l[3] = sw_light_at(ctx, mx, my + d->tile_h);
}

/* Walls are lit left to right only (the game passes per-column lights). */
static void sw_wall_lights(const MAP_SW_CONTEXT *ctx, const DS1_S *d, int mx, int my,
                           int w1, uint8_t l[4])
{
   l[0] = l[3] = sw_light_at(ctx, mx, my + d->tile_h / 2);
   l[1] = l[2] = sw_light_at(ctx, mx + w1, my + d->tile_h / 2);
}

/* ---- per-cell drawing ------------------------------------------------------ */

static int sw_tinted(UBYTE flags, int selected)
{
   return selected || IS_COPY_INFO(flags) || IS_TMP_SELECT(flags) || IS_SELECTED(flags);
}

static void sw_draw_plain(DS1_CANVAS *cv, const MAP_SW_CONTEXT *ctx, const DS1_RLE *spr,
                          int32_t x, int32_t y, int tinted)
{
   if (tinted)
      canvas_blit_rle_cmap(cv, spr, x, y, 0, ctx->trans);
   else
      canvas_blit_rle(cv, spr, x, y, 0);
}

/* The GPU path's cull, with the 1:1 height it reads from the bitmap. */
static int sw_off_view(const DS1_RLE *spr, int32_t y1)
{
   return ((y1 + spr->h) < 0) || (y1 >= glb_ds1edit.win_preview.h);
}

/* The "unknown tile" diamond in index 168, plus its label at 1:1. */
static void sw_marker(DS1_CANVAS *cv, int ds1_idx, int mx, int my, const char *label)
{
   const DS1_S *d = &glb_ds1[ds1_idx];
   int32_t ux1 = mx - glb_ds1edit.win_preview.x0;
   int32_t ux2 = ux1 + d->tile_w / 2 - 1;
   int32_t ux3 = ux1 + d->tile_w / 2;
   int32_t ux4 = ux1 + d->tile_w - 1;
   int32_t uy1 = my - glb_ds1edit.win_preview.y0;
   int32_t uy2 = uy1 + d->tile_h / 2 - 1;
   int32_t uy3 = uy1 + d->tile_h - 2;

   canvas_line(cv, ux1, uy2, ux2, uy1, 168);
   canvas_line(cv, ux3, uy1, ux4, uy2, 168);
   canvas_line(cv, ux3, uy3, ux4, uy2, 168);
   canvas_line(cv, ux1, uy2, ux2, uy3, 168);
   if ((d->cur_zoom == ZM_11) && (label != NULL))
   {
      sw_text(ux1 + 8, uy2 - 2, 0, label);
      sw_text(ux1 + 7, uy2 - 3, 255, label);
   }
}

static int32_t sw_block_y(const DS1_S *d, const BLOCK_TABLE_S *bt, int my)
{
   return my - glb_ds1edit.win_preview.y0 - bt->zero_line * d->height_mul / d->height_div;
}

/* Shadow tiles of one cell (wpreview_draw_s). */
static void sw_draw_s(DS1_CANVAS *cv, const MAP_SW_CONTEXT *ctx, int ds1_idx,
                      int x, int y, int mx, int my, int selected)
{
   DS1_S *d = &glb_ds1[ds1_idx];
   CELL_S_S *s_ptr = d->shadow_buff + (y * d->shadow_line) + (x * d->shadow_num);
   BLOCK_TABLE_S *bt_ptr;
   const DS1_RLE *spr;
   int n, bt_idx, w1;
   int32_t y1, sx;
   char label[48];

   for (n = 0; n < d->shadow_num; n++)
   {
      if (d->shadow_layer_mask[n] == 0)
         continue;
      if (IS_HIDE(s_ptr[n].flags))
         continue;
      bt_idx = s_ptr[n].bt_idx;
      if (s_ptr[n].prop4 & 0x80)
         bt_idx = -1;
      if (bt_idx == -1)
      {
         if (!d->special_layer_mask)
            continue;
         snprintf(label, sizeof(label), "%u %u %u %u", s_ptr[n].prop1, s_ptr[n].prop2,
                  s_ptr[n].prop3, s_ptr[n].prop4);
         sw_marker(cv, ds1_idx, mx, my, label);
      }
      if (bt_idx <= 0)
         continue;
      bt_ptr = d->block_table + bt_idx;
      if (bt_ptr->type != BT_SHADOW)
         continue;
      spr = sw_block_sprite(ctx, ds1_idx, bt_ptr->dt1_idx, bt_ptr->block_idx, &w1);
      if (spr == NULL)
         continue;
      y1 = sw_block_y(d, bt_ptr, my) + d->tile_h;
      if (sw_off_view(spr, y1))
         continue;
      sx = mx - glb_ds1edit.win_preview.x0;

      if (sw_tinted(s_ptr[n].flags, selected) && (glb_ds1edit.mode != MOD_L))
         canvas_blit_rle_cmap(cv, spr, sx, y1, 0, ctx->trans);
      else
      {
         switch (d->shadow_layer_mask[0])
         {
         case 1:  canvas_blit_rle(cv, spr, sx, y1, 0);                  break;
         /* 3, the default: the game's shadow tile, DrawShadowTile with
            a = 0xc0 -> d = alpha75[256*d + s] (Blended Shadows on) */
         case 3:  canvas_blit_rle_cmap(cv, spr, sx, y1, 0, ctx->shadow); break;
         case 2:  canvas_blit_rle_cmap(cv, spr, sx, y1, 0, ctx->fade);   break;   /* editor */
         default:                                                       break;
         }
      }
   }
}

/* Floor layer n of one cell (wpreview_draw_f, one layer). */
static void sw_draw_f(DS1_CANVAS *cv, const MAP_SW_CONTEXT *ctx, int ds1_idx,
                      int x, int y, int mx, int my, int selected, int n)
{
   DS1_S *d = &glb_ds1[ds1_idx];
   CELL_F_S *f_ptr = d->floor_buff + (y * d->floor_line) + (x * d->floor_num) + n;
   BLOCK_TABLE_S *bt_ptr;
   const DS1_RLE *spr;
   int bt_idx, w1;
   int32_t y1, sx;
   uint8_t l[4];
   char label[48];

   if (d->floor_layer_mask[n] == 0)
      return;
   if (IS_HIDE(f_ptr->flags))
      return;
   bt_idx = f_ptr->bt_idx;
   if (bt_idx == 0)
      return;
   if (f_ptr->prop4 & 0x80)
      bt_idx = -1;
   if (bt_idx == -1)
   {
      if (!d->special_layer_mask)
         return;
      snprintf(label, sizeof(label), "%u %u %u %u", f_ptr->prop1, f_ptr->prop2,
               f_ptr->prop3, f_ptr->prop4);
      sw_marker(cv, ds1_idx, mx, my, label);
   }
   if (bt_idx <= 0)
      return;
   bt_ptr = d->block_table + bt_idx;
   if ((bt_ptr->type != BT_STATIC) && (bt_ptr->type != BT_ANIMATED))
      return;
   if (bt_ptr->type == BT_ANIMATED)
   {
      if (bt_ptr->updated == FALSE)
      {
         bt_ptr->curr_frame = (d->cur_anim_floor_frame / 5) % (bt_ptr->rarity + 1);
         bt_ptr->updated = TRUE;
      }
      bt_ptr += bt_ptr->curr_frame - bt_ptr->rarity;
   }
   spr = sw_floor_sprite(ctx, ds1_idx, bt_ptr->dt1_idx, bt_ptr->block_idx, &w1);
   if (spr == NULL)
      return;
   y1 = sw_block_y(d, bt_ptr, my);
   if (sw_off_view(spr, y1))
      return;
   sx = mx - glb_ds1edit.win_preview.x0;

   if (glb_ds1edit.mode == MOD_L)
   {
      sw_floor_lights(ctx, d, mx, my, w1, l);
      sw_draw_lit(cv, ctx, spr, sx, y1, l);
   }
   else
      sw_draw_plain(cv, ctx, spr, sx, y1, sw_tinted(f_ptr->flags, selected));
}

enum { SW_WALLS_LOWER, SW_WALLS_MAIN };

/* Lower walls (orientation > 15) or the other walls (< 15, not the 10/11
   specials) of one cell, in layer order (wpreview_draw_w without the prop1
   sort: editor-layer-order-prop1). */
static void sw_draw_w(DS1_CANVAS *cv, const MAP_SW_CONTEXT *ctx, int ds1_idx,
                      int x, int y, int mx, int my, int selected, int which)
{
   DS1_S *d = &glb_ds1[ds1_idx];
   CELL_W_S *w_ptr = d->wall_buff + (y * d->wall_line) + (x * d->wall_num);
   BLOCK_TABLE_S *bt_ptr;
   const DS1_RLE *spr;
   int n, bt_idx, o, tinted, w1;
   int32_t y1, sx;
   uint8_t l[4];
   char label[48];

   for (n = 0; n < d->wall_num; n++)
   {
      if (d->wall_layer_mask[n] == 0)
         continue;
      if (IS_HIDE(w_ptr[n].flags))
         continue;
      o = w_ptr[n].orientation;
      if ((which == SW_WALLS_MAIN) && (o >= 15))
         continue;
      if ((which == SW_WALLS_LOWER) && (o <= 15))
         continue;
      bt_idx = w_ptr[n].bt_idx;
      if (bt_idx == 0)
         continue;
      if ((o == 10) || (o == 11))
         continue;                         /* specials: the editor's F9 pass */
      if (w_ptr[n].prop4 & 0x80)
         bt_idx = -1;
      if (bt_idx == -1)
      {
         if (!d->special_layer_mask)
            continue;
         snprintf(label, sizeof(label), "(%u) %u %u %u %u", w_ptr[n].orientation,
                  w_ptr[n].prop1, w_ptr[n].prop2, w_ptr[n].prop3, w_ptr[n].prop4);
         sw_marker(cv, ds1_idx, mx, my, label);
         continue;
      }
      bt_ptr = d->block_table + bt_idx;
      if ((bt_ptr->type != BT_WALL_UP) && (bt_ptr->type != BT_WALL_DOWN) &&
          (bt_ptr->type != BT_SPECIAL))
         continue;
      spr = sw_block_sprite(ctx, ds1_idx, bt_ptr->dt1_idx, bt_ptr->block_idx, &w1);
      if (spr == NULL)
         continue;
      y1 = sw_block_y(d, bt_ptr, my) + d->tile_h;
      if (sw_off_view(spr, y1))
         continue;
      sx = mx - glb_ds1edit.win_preview.x0;

      tinted = 0;
      if (glb_ds1edit.mode == MOD_L)
      {
         sw_wall_lights(ctx, d, mx, my, w1, l);
         sw_draw_lit(cv, ctx, spr, sx, y1, l);
      }
      else
      {
         tinted = sw_tinted(w_ptr[n].flags, selected);
         sw_draw_plain(cv, ctx, spr, sx, y1, tinted);
      }

      /* upper-left corner: draw the paired block too, with the same light */
      if ((bt_ptr->orientation == 3) && (bt_ptr->corner_pair_idx >= 0))
      {
         int w1_pair;

         bt_ptr = d->block_table + bt_ptr->corner_pair_idx;
         spr = sw_block_sprite(ctx, ds1_idx, bt_ptr->dt1_idx, bt_ptr->block_idx, &w1_pair);
         if (spr == NULL)
            continue;
         y1 = sw_block_y(d, bt_ptr, my) + d->tile_h;
         if (sw_off_view(spr, y1))
            continue;
         if (glb_ds1edit.mode == MOD_L)
            sw_draw_lit(cv, ctx, spr, sx, y1, l);
         else
            sw_draw_plain(cv, ctx, spr, sx, y1, tinted);
      }
   }
}

/* Roof layer n of one cell (wpreview_draw_r, one layer). */
static void sw_draw_r(DS1_CANVAS *cv, const MAP_SW_CONTEXT *ctx, int ds1_idx,
                      int x, int y, int mx, int my, int selected, int n)
{
   DS1_S *d = &glb_ds1[ds1_idx];
   CELL_W_S *r_ptr = d->wall_buff + (y * d->wall_line) + (x * d->wall_num) + n;
   BLOCK_TABLE_S *bt_ptr;
   const DS1_RLE *spr;
   int bt_idx, w1;
   int32_t y1, sx;

   if (d->wall_layer_mask[n] == 0)
      return;
   if (IS_HIDE(r_ptr->flags))
      return;
   bt_idx = r_ptr->bt_idx;
   if (bt_idx <= 0)
      return;
   if (r_ptr->prop4 & 0x80)
      return;
   bt_ptr = d->block_table + bt_idx;
   if (bt_ptr->type != BT_ROOF)
      return;
   spr = sw_block_sprite(ctx, ds1_idx, bt_ptr->dt1_idx, bt_ptr->block_idx, &w1);
   if (spr == NULL)
      return;
   y1 = sw_block_y(d, bt_ptr, my) - bt_ptr->roof_y * d->height_mul / d->height_div;
   if (sw_off_view(spr, y1))
      return;
   sx = mx - glb_ds1edit.win_preview.x0;

   if (glb_ds1edit.mode == MOD_L)
      canvas_blit_rle_cmap(cv, spr, sx, y1, 0, ctx->fade);     /* faded: see the floor */
   else
      sw_draw_plain(cv, ctx, spr, sx, y1, sw_tinted(r_ptr->flags, selected));
}

/* Special tiles (orientation 10/11) of one cell: an editor overlay the game
   never draws, kept exactly as wpreview_draw_sp, prop1 order included. */
static void sw_draw_sp(DS1_CANVAS *cv, const MAP_SW_CONTEXT *ctx, int ds1_idx,
                       int x, int y, int mx, int my, int selected)
{
   DS1_S *d = &glb_ds1[ds1_idx];
   CELL_W_S *w_ptr = d->wall_buff + (y * d->wall_line) + (x * d->wall_num);
   ORDER_DATA_S order_data[WALL_MAX_LAYER];
   BLOCK_TABLE_S *bt_ptr;
   const DS1_RLE *spr;
   int n, idx, bt_idx, o, w1, count = d->wall_num;
   int32_t y1, sx;
   uint8_t l[4];
   char label[48];

   if (count > WALL_MAX_LAYER)
      count = WALL_MAX_LAYER;
   for (n = 0; n < count; n++)
   {
      order_data[n].idx = n;
      order_data[n].height = w_ptr[n].prop1;
      if (w_ptr[n].orientation == 10)
         order_data[n].height = 255;
   }
   wpreview_sort_order_data(order_data, count);

   for (n = 0; n < count; n++)
   {
      idx = order_data[n].idx;
      if (d->wall_layer_mask[idx] == 0)
         continue;
      if (IS_HIDE(w_ptr[idx].flags))
         continue;
      bt_idx = w_ptr[idx].bt_idx;
      if (bt_idx == 0)
         continue;
      o = w_ptr[idx].orientation;
      if ((o != 10) && (o != 11))
         continue;
      if (bt_idx <= 0)
      {
         snprintf(label, sizeof(label), "(%u) %u %u %u %u", w_ptr[idx].orientation,
                  w_ptr[idx].prop1, w_ptr[idx].prop2, w_ptr[idx].prop3, w_ptr[idx].prop4);
         sw_marker(cv, ds1_idx, mx, my, label);
         continue;
      }
      bt_ptr = d->block_table + bt_idx;
      spr = sw_block_sprite(ctx, ds1_idx, bt_ptr->dt1_idx, bt_ptr->block_idx, &w1);
      if (spr == NULL)
         continue;
      y1 = sw_block_y(d, bt_ptr, my) + d->tile_h;
      if (sw_off_view(spr, y1))
         continue;
      sx = mx - glb_ds1edit.win_preview.x0;

      if (glb_ds1edit.mode == MOD_L)
      {
         sw_wall_lights(ctx, d, mx, my, w1, l);
         sw_draw_lit(cv, ctx, spr, sx, y1, l);
      }
      else
         sw_draw_plain(cv, ctx, spr, sx, y1, sw_tinted(w_ptr[idx].flags, selected));
   }
}

/* Port of wpreview_draw_tile_grid (white lines along both tile axes). */
static void sw_tile_grid(DS1_CANVAS *cv, int ds1_idx)
{
   const DS1_S *d = &glb_ds1[ds1_idx];
   int tw = d->tile_w, th = d->tile_h, dw = (int) d->width, dh = (int) d->height;
   int px = glb_ds1edit.win_preview.x0, py = glb_ds1edit.win_preview.y0;
   int base_x, base_y, mx, my, i, min_x, min_y, max_x, max_y, dummy;

   base_x = tw / 2 - px - 1;
   base_y = -py - 1;
   mx = base_x - (tw * dh / 2);
   my = base_y + (th * dh / 2);

   coord_to_tile(ds1_idx, px, py, &min_x, &dummy);
   coord_to_tile(ds1_idx, px + glb_config.screen.width, py, &dummy, &min_y);
   coord_to_tile(ds1_idx, px, py + glb_config.screen.height, &dummy, &max_y);
   coord_to_tile(ds1_idx, px + glb_config.screen.width, py + glb_config.screen.height,
                 &max_x, &dummy);
   if ((glb_ds1edit.mode == MOD_O) || (glb_ds1edit.mode == MOD_P) ||
       (glb_ds1edit.mode == MOD_L))
   {
      min_x /= 5;
      min_y /= 5;
      max_x /= 5;
      max_y /= 5;
   }
   if (min_x < 0)
      min_x = 0;
   if (min_y < 0)
      min_y = 0;
   if (max_x > dw)
      max_x = dw;
   if (max_y > dh)
      max_y = dh;

   for (i = min_x; i <= max_x; i++)
      canvas_line(cv, base_x + i * tw / 2, base_y + i * th / 2,
                  mx + i * tw / 2, my + i * th / 2, 255);

   base_x = tw / 2 - px - 1;
   base_y = -py - 1;
   mx = base_x + (tw * dw / 2);
   my = base_y + (th * dw / 2);
   for (i = min_y; i <= max_y; i++)
      canvas_line(cv, base_x - i * tw / 2, base_y + i * th / 2,
                  mx - i * tw / 2, my + i * th / 2, 255);
}

/* ---- passes ---------------------------------------------------------------- */

/* The visible tiles and the tile under the mouse. */
typedef struct SW_VIEW
{
   int ds1_idx;
   int x0, x1, y0, y1;
   int cx, cy;
} SW_VIEW;

/* The cell whose content of `kind` lands in bin (c, r): (c, r) for floor-level
   content, (c, r + 1) for walls and roofs (map_sw_tile_bin, inverted; exact
   because tile_w == 2 * tile_h). 1 with its anchor and selection state when
   the cell is in the view, as the GPU path's per-tile test has it. */
static int sw_bin_cell(const SW_VIEW *v, int c, int r, int kind,
                       int *x, int *y, int *mx, int *my, int *selected)
{
   const DS1_S *d = &glb_ds1[v->ds1_idx];
   const WIN_PREVIEW_S *w = &glb_ds1edit.win_preview;

   *x = c;
   *y = (kind == MAP_SW_BIN_WALL) ? r + 1 : r;
   if ((*x < v->x0) || (*x > v->x1) || (*y < v->y0) || (*y > v->y1))
      return 0;
   sw_cell_anchor(d, *x, *y, mx, my);
   if (!((*mx >= w->x0 - d->tile_w) && (*mx < w->x0 + w->w) &&
         (*my >= w->y0 - d->tile_h * 2) && (*my < w->y0 + w->h + d->tile_h * 2)))
      return 0;
   *selected = (glb_ds1edit.mode == MOD_T) && (*x == v->cx) && (*y == v->cy);
   return 1;
}

/* Bins run one row above the first visible row (its walls sit there). */
#define SW_FOR_EACH_BIN(v, c, r) \
   for ((r) = (v)->y0 - 1; (r) <= (v)->y1; (r)++) \
      for ((c) = (v)->x0; (c) <= (v)->x1; (c)++)

/* Task 10 slot, shadow pass: the bin's floor-level units (death mode or the
   floor-layer flag) and unit shadows, before its shadow tiles. */
static void sw_bin_floor_units(DS1_CANVAS *cv, const MAP_SW_CONTEXT *ctx,
                               const SW_VIEW *v, int c, int r)
{
   (void) cv; (void) ctx; (void) v; (void) c; (void) r;
}

/* Task 10 slot, main pass: every unit of the bin, after the bin's walls. */
static void sw_bin_units(DS1_CANVAS *cv, const MAP_SW_CONTEXT *ctx,
                         const SW_VIEW *v, int c, int r)
{
   (void) cv; (void) ctx; (void) v; (void) c; (void) r;
}

/* 1. Lower walls, orientation 16-19, every bin (0x6fb4ec10). */
static void sw_pass_lower_walls(DS1_CANVAS *cv, const MAP_SW_CONTEXT *ctx, const SW_VIEW *v)
{
   int c, r, x, y, mx, my, sel;

   SW_FOR_EACH_BIN(v, c, r)
      if (sw_bin_cell(v, c, r, MAP_SW_BIN_WALL, &x, &y, &mx, &my, &sel))
         sw_draw_w(cv, ctx, v->ds1_idx, x, y, mx, my, sel, SW_WALLS_LOWER);
}

/* 2. Floors, layer 1 then layer 2 across the DS1 as one room (0x6fac4050). */
static void sw_pass_floors(DS1_CANVAS *cv, const MAP_SW_CONTEXT *ctx, const SW_VIEW *v)
{
   const DS1_S *d = &glb_ds1[v->ds1_idx];
   int n, c, r, x, y, mx, my, sel;

   for (n = 0; n < d->floor_num; n++)
      for (r = v->y0; r <= v->y1; r++)
         for (c = v->x0; c <= v->x1; c++)
            if (sw_bin_cell(v, c, r, MAP_SW_BIN_FLOOR, &x, &y, &mx, &my, &sel))
               sw_draw_f(cv, ctx, v->ds1_idx, x, y, mx, my, sel, n);
}

/* 3. Shadow pass, per bin (0x6fb4f270). */
static void sw_pass_shadows(DS1_CANVAS *cv, const MAP_SW_CONTEXT *ctx, const SW_VIEW *v)
{
   int c, r, x, y, mx, my, sel;

   SW_FOR_EACH_BIN(v, c, r)
   {
      sw_bin_floor_units(cv, ctx, v, c, r);
      if (sw_bin_cell(v, c, r, MAP_SW_BIN_WALL, &x, &y, &mx, &my, &sel))
         sw_draw_s(cv, ctx, v->ds1_idx, x, y, mx, my, sel);
   }
}

/* 4. Main pass, per bin: its walls by layer, then its units (0x6fb4ee90). */
static void sw_pass_main(DS1_CANVAS *cv, const MAP_SW_CONTEXT *ctx, const SW_VIEW *v)
{
   int c, r, x, y, mx, my, sel;

   SW_FOR_EACH_BIN(v, c, r)
   {
      if (sw_bin_cell(v, c, r, MAP_SW_BIN_WALL, &x, &y, &mx, &my, &sel))
         sw_draw_w(cv, ctx, v->ds1_idx, x, y, mx, my, sel, SW_WALLS_MAIN);
      sw_bin_units(cv, ctx, v, c, r);
   }
}

/* 5. Roofs: layer 1 across every bin, then 2, 3, 4 (0x6fac3a00). */
static void sw_pass_roofs(DS1_CANVAS *cv, const MAP_SW_CONTEXT *ctx, const SW_VIEW *v)
{
   const DS1_S *d = &glb_ds1[v->ds1_idx];
   int n, c, r, x, y, mx, my, sel;

   for (n = 0; n < d->wall_num; n++)
      SW_FOR_EACH_BIN(v, c, r)
         if (sw_bin_cell(v, c, r, MAP_SW_BIN_WALL, &x, &y, &mx, &my, &sel))
            sw_draw_r(cv, ctx, v->ds1_idx, x, y, mx, my, sel, n);
}

/* Editor: special tiles with F9 on, over everything (GPU pass 6). */
static void sw_pass_special(DS1_CANVAS *cv, const MAP_SW_CONTEXT *ctx, const SW_VIEW *v)
{
   int c, r, x, y, mx, my, sel;

   for (r = v->y0; r <= v->y1; r++)
      for (c = v->x0; c <= v->x1; c++)
         if (sw_bin_cell(v, c, r, MAP_SW_BIN_FLOOR, &x, &y, &mx, &my, &sel))
            sw_draw_sp(cv, ctx, v->ds1_idx, x, y, mx, my, sel);
}

void map_sw_draw_view(DS1_CANVAS *cv, int ds1_idx, const MAP_SW_CONTEXT *ctx, int cx, int cy)
{
   SW_VIEW v;
   const DS1_S *d;

   s_text_count = 0;
   if ((cv == NULL) || (cv->pixels == NULL) || (ctx == NULL) ||
       (ctx->tables == NULL) || (ctx->trans == NULL) || (ctx->fade == NULL) ||
       (ctx->shadow == NULL))
      return;
   canvas_reset_clip(cv);
   canvas_fill(cv, 0);
   d = &glb_ds1[ds1_idx];
   if ((d->tile_w <= 0) || (d->tile_h <= 0) || (d->height_div == 0) ||
       (d->width <= 0) || (d->height <= 0))
      return;

   v.ds1_idx = ds1_idx;
   v.cx = cx;
   v.cy = cy;
   wpreview_get_visible_tile_bounds(ds1_idx, &v.x0, &v.x1, &v.y0, &v.y1);

   sw_pass_lower_walls(cv, ctx, &v);
   sw_pass_floors(cv, ctx, &v);
   sw_pass_shadows(cv, ctx, &v);
   if (glb_ds1edit.display_tile_grid == TG_OVERFLOOR)
      sw_tile_grid(cv, ds1_idx);        /* editor: over floors, under walls */
   sw_pass_main(cv, ctx, &v);
   sw_pass_roofs(cv, ctx, &v);
   if (d->special_layer_mask)
      sw_pass_special(cv, ctx, &v);
}

/* ---- whole-map bounds (headless) -------------------------------------------
   Port of the bounds loop at the top of wpreview_draw_tiles_big_screenshot,
   with the 1:1 index tiles' sizes in place of the bitmaps'. */

static void sw_bounds_add(long *minx, long *miny, long *maxx, long *maxy,
                          long x1, long y1, const CACHED_TILE *ct, int mul, int div)
{
   long x2 = x1 + (long) ct->width * mul / div;
   long y2 = y1 + (long) ct->height * mul / div;

   if (x1 < *minx) *minx = x1;
   if (x2 > *maxx) *maxx = x2;
   if (y1 < *miny) *miny = y1;
   if (y2 > *maxy) *maxy = y2;
}

int map_sw_full_bounds(int ds1_idx, int32_t *minx, int32_t *miny, int32_t *maxx, int32_t *maxy)
{
   const DS1_S *d = &glb_ds1[ds1_idx];
   long lminx = LONG_MAX, lminy = LONG_MAX, lmaxx = LONG_MIN, lmaxy = LONG_MIN;
   int x, y, n, mx, my, bt_idx, mul = d->height_mul, div = d->height_div;
   const BLOCK_TABLE_S *bt_ptr;
   const CACHED_TILE *ct;

   if ((minx == NULL) || (miny == NULL) || (maxx == NULL) || (maxy == NULL) || (div == 0))
      return 0;
   for (y = 0; y < d->height; y++)
   {
      for (x = 0; x < d->width; x++)
      {
         const CELL_S_S *s_ptr = d->shadow_buff + (y * d->shadow_line) + (x * d->shadow_num);
         const CELL_F_S *f_ptr = d->floor_buff + (y * d->floor_line) + (x * d->floor_num);
         const CELL_W_S *w_ptr = d->wall_buff + (y * d->wall_line) + (x * d->wall_num);

         sw_cell_anchor(d, x, y, &mx, &my);

         for (n = 0; n < d->shadow_num; n++)
         {
            bt_idx = (s_ptr[n].prop4 & 0x80) ? -1 : s_ptr[n].bt_idx;
            if ((bt_idx < 0) || (bt_idx >= d->bt_num))
               continue;
            bt_ptr = d->block_table + bt_idx;
            if (bt_ptr->type != BT_SHADOW)
               continue;
            ct = sw_block_tile(bt_ptr->dt1_idx, bt_ptr->block_idx);
            if (ct != NULL)
               sw_bounds_add(&lminx, &lminy, &lmaxx, &lmaxy, mx,
                             my - bt_ptr->zero_line * mul / div + d->tile_h, ct, mul, div);
         }
         for (n = 0; n < d->floor_num; n++)
         {
            bt_idx = f_ptr[n].bt_idx;
            if ((bt_idx < 0) || (bt_idx >= d->bt_num))
               continue;
            bt_ptr = d->block_table + bt_idx;
            if ((bt_ptr->type != BT_STATIC) && (bt_ptr->type != BT_ANIMATED))
               continue;
            ct = sw_block_tile(bt_ptr->dt1_idx, bt_ptr->block_idx);
            if (ct != NULL)
               sw_bounds_add(&lminx, &lminy, &lmaxx, &lmaxy, mx,
                             my - bt_ptr->zero_line * mul / div, ct, mul, div);
         }
         for (n = 0; n < d->wall_num; n++)
         {
            bt_idx = w_ptr[n].bt_idx;
            if ((bt_idx < 0) || (bt_idx >= d->bt_num))
               continue;
            bt_ptr = d->block_table + bt_idx;
            if ((bt_ptr->type != BT_WALL_UP) && (bt_ptr->type != BT_WALL_DOWN) &&
                (bt_ptr->type != BT_ROOF) && (bt_ptr->type != BT_SPECIAL) &&
                (bt_ptr->type != BT_WALL_ANIMATED))
               continue;
            ct = sw_block_tile(bt_ptr->dt1_idx, bt_ptr->block_idx);
            if (ct != NULL)
               sw_bounds_add(&lminx, &lminy, &lmaxx, &lmaxy, mx,
                             my - bt_ptr->zero_line * mul / div + d->tile_h, ct, mul, div);
         }
      }
   }
   if ((lminx > lmaxx) || (lminy > lmaxy))
      return 0;
   *minx = (int32_t) lminx;
   *miny = (int32_t) lminy;
   *maxx = (int32_t) lmaxx;
   *maxy = (int32_t) lmaxy;
   return 1;
}
