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
 *   selection-tint-cm-trans      Selection keeps the intended 50 % look
 *                                through CM_TRANS (maintainer decision). The
 *                                GPU path draws 0.5 src + 0.5 dst, rounded
 *                                (a5_alpha_tint); CM_TRANS floors the sum and
 *                                differs from it by rounding.
 *   shadow-tile-bin-order        Shadow tiles are binned like walls (one row
 *                                up) and come first in their bin's shadow
 *                                list, before its units (D2Client 0x6fb2a5d0
 *                                appends a room's tile entries, then its
 *                                units; traced).
 *   wall-bin-row-up              GPU: a tile's upper walls, then the objects
 *                                on that tile. Here: walls are binned one
 *                                row up (map_sw_tile_bin, D2Common 10512),
 *                                so bin (c, r) draws the walls of cell
 *                                (c, r + 1) and then the objects of cell
 *                                (c, r): an object is drawn over the walls
 *                                of the next row's cell (same for shadow
 *                                tiles against unit shadows). Named by the
 *                                Task 13 gate.
 *
 * Each rule above that the parity gate can see has a MAP_SW_COMPAT_* switch
 * (map_sw.h) that puts the GPU path's behaviour back, so the gate counts the
 * pixels of each rule exactly instead of excusing them.
 *
 * Objects (the game's units; ports of wpreview_draw_an_object*):
 *
 *   unit-bin-order               GPU: per tile, objects in drawing_order
 *                                (sorted by sub-tile). Here: per bin (the DS1
 *                                tile under the object), in insertion order,
 *                                the DS1's object order (0x6fb2a500 appends;
 *                                no depth sort).
 *   floor-level-objects-in-shadow-pass
 *                                GPU: all object shadows (pass 2), then all
 *                                orderflag 1 objects (pass 3). Here: orderflag 1
 *                                (the game's floor-layer flag) objects are
 *                                drawn in the shadow pass, interleaved per bin
 *                                with the other objects' shadows, after the
 *                                bin's shadow tiles.
 *   floor-level-objects-no-shadow
 *                                GPU: orderflag 1 objects cast a shadow. Here:
 *                                none; the game queues a floor-level unit as
 *                                itself only (0x6fb2a5d0).
 *   cof-shadow-level             GPU: a black tint with alpha 1 - L/32,
 *                                L = trans_a ? 28 : 10. Here: the game's unit
 *                                shadow, dst = darkness level 8 row (= alpha75
 *                                column 0, PL2 0x3500), whatever trans_a says;
 *                                solid index 0 with Blended Shadows off.
 *   cof-shadow-shear             GPU: the sprite's own shape. Here: D2CMP
 *                                0x6fe1fec0's geometry, every second row from
 *                                the bottom (half height), each row up one
 *                                pixel further left.
 *   blend-mode-tables            GPU: Allegro blenders approximating each mode.
 *                                Here: trans_b 0-4 and 6 through the D2CMP
 *                                tables T[256*dst + src] (0x23500, 0x13500,
 *                                0x3500, add, mul, 0x5B500); 5 and no trans_a
 *                                opaque.
 *   cof-mode-7-brighten          GPU: trans_b 7 is opaque. Here: the source
 *                                through the brighten table (slot 70), then
 *                                the darkness row of the light doubled, at
 *                                least 0x40 (the game's hovered-unit mode).
 *   cof-light-mod-l              GPU: objects are never lit. Here: in MOD_L an
 *                                object is lit like a unit, one light byte at
 *                                its position (the editor's light model), the
 *                                source darkened before any blend.
 *   blended-shadows-option       The game's "Blended Shadows" option (default
 *                                on) is MAP_SW_CONTEXT.blended_shadows: off
 *                                draws unit shadows solid index 0 and copies
 *                                shadow tiles. The GPU path has no such option.
 *   oob-objects-last             Objects outside the map are drawn after the
 *                                map, shadows first, in drawing_order, as
 *                                wpreview_draw_oob_objects does; but under the
 *                                Allegro overlays (walkable info, cursor) that
 *                                the GPU path draws before them.
 *   speed-label-on-top           Speed labels are queued and drawn over the
 *                                whole canvas; on the GPU path later sprites
 *                                can cover them.
 *
 * Assumptions (inferred, not traced in the game; Task 13's live-frame parity
 * checks them):
 *   - A DS1 is one room, so floors are layer-major across the whole DS1.
 *   - The DS1's object order is the game's unit order inside a bin (the
 *     game's room unit list order is not traced).
 *   - The unit shadow stands on the sprite's bottom line, at the sprite's
 *     own x for its bottom row.
 *   - An object is lit by one light byte, taken at its sub-cell anchor.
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

/* ---- GPU-compatibility switches (parity gate) ------------------------------ */

static const char *const s_compat_names[MAP_SW_COMPAT_COUNT] = {
   "editor-pass1-interleave",
   "editor-layer-order-prop1",
   "roof-layer-major",
   "floor-layer-major",
   "iso-floor-index0-transparent",
   "wall-bin-row-up",
   "shadow-tile-bin-order",
   "unit-bin-order",
   "floor-level-objects-in-shadow-pass",
   "floor-level-objects-no-shadow",
   "cof-shadow-shear",
   "cof-shadow-level",
   "shadow-tile-table",
   "blend-mode-tables",
   "cof-mode-7-brighten",
   "zoom-decimation",
   "selection-tint-cm-trans",
};

const char *map_sw_compat_name(int i)
{
   return ((i >= 0) && (i < MAP_SW_COMPAT_COUNT)) ? s_compat_names[i] : NULL;
}

unsigned map_sw_compat_parse(const char *list, char *bad, size_t bad_cap)
{
   unsigned mask = 0;
   char     word[64];
   size_t   n;
   int      i;

   if (bad != NULL && bad_cap > 0)
      bad[0] = 0;
   if (list == NULL)
      return 0;
   while (*list)
   {
      while ((*list == ',') || (*list == ' ') || (*list == '\t'))
         list++;
      if (*list == 0)
         break;
      for (n = 0; list[n] && (list[n] != ',') && (list[n] != ' ') && (list[n] != '\t'); n++)
         ;
      if (n >= sizeof(word))
         i = -1;
      else
      {
         memcpy(word, list, n);
         word[n] = 0;
         if (strcmp(word, "all") == 0)
         {
            mask |= MAP_SW_COMPAT_ALL;
            list += n;
            continue;
         }
         for (i = 0; i < MAP_SW_COMPAT_COUNT; i++)
            if (strcmp(word, s_compat_names[i]) == 0)
               break;
      }
      if ((i < 0) || (i >= MAP_SW_COMPAT_COUNT))
      {
         if ((bad != NULL) && (bad_cap > 0))
         {
            size_t c = (n < bad_cap - 1) ? n : bad_cap - 1;
            memcpy(bad, list, c);
            bad[c] = 0;
         }
         return 0;
      }
      mask |= 1u << i;
      list += n;
   }
   return mask;
}

static int s_compat_hook = -1;

void map_sw_set_gpu_compat(int mask)
{
   s_compat_hook = (mask >= 0) ? (int) ((unsigned) mask & MAP_SW_COMPAT_ALL) : -1;
}

/* The DS1EDIT_SW_* test hooks, read once. An unknown compat name turns
   every switch off and says so on stderr; the switches in force are
   announced once on stdout so a harness can confirm them. */
static int      s_env_read = 0;
static unsigned s_env_compat = 0;
static int      s_env_hide_objects = 0;
static int      s_env_coverage = 0;
static int      s_env_block_variant = 0;
static int      s_env_variant_walls = 0;
static char     s_env_palette_out[512];
static char     s_env_blend_log[512];
static DS1_BLEND_LOG s_blend_log;
static int      s_in_banded = 0;

void map_sw_read_env(void)
{
   const char *env;
   char        bad[64];
   int         i;

   if (s_env_read)
      return;
   s_env_read = 1;
   env = getenv("DS1EDIT_SW_GPU_COMPAT");
   s_env_compat = map_sw_compat_parse((env != NULL) ? env : "", bad, sizeof(bad));
   if (bad[0])
      fprintf(stderr, "render: DS1EDIT_SW_GPU_COMPAT: unknown rule \"%s\"; no switch set\n", bad);
   if (s_env_compat)
   {
      printf("map_sw: gpu-compat");
      for (i = 0; i < MAP_SW_COMPAT_COUNT; i++)
         if (s_env_compat & (1u << i))
            printf(" %s", s_compat_names[i]);
      printf("\n");
   }
   env = getenv("DS1EDIT_SW_HIDE_OBJECTS");
   s_env_hide_objects = (env == NULL) ? 0 : (env[0] == '1') ? 1 :
                        (strcmp(env, "oob") == 0) ? 2 : 0;
   if (s_env_hide_objects)
      printf("map_sw: hide-objects %s (test hook: the output is not the shipped one)\n",
             (s_env_hide_objects == 2) ? "oob" : "all");
   env = getenv("DS1EDIT_SW_BLOCK_VARIANT");     /* "k": floors, "wk": walls */
   s_env_variant_walls = (env != NULL) && ((env[0] == 'w') || (env[0] == 'W'));
   s_env_block_variant = (env != NULL) ? atoi(env + (s_env_variant_walls ? 1 : 0)) : 0;
   if (s_env_block_variant < 0)
      s_env_block_variant = 0;
   if (s_env_block_variant)
      printf("map_sw: block-variant %d %s (test hook: the output is not the shipped one)\n",
             s_env_block_variant, s_env_variant_walls ? "walls" : "floors");
   env = getenv("DS1EDIT_SW_BLEND_LOG");
   snprintf(s_env_blend_log, sizeof(s_env_blend_log), "%s", (env != NULL) ? env : "");
   env = getenv("DS1EDIT_SW_PALETTE_OUT");
   snprintf(s_env_palette_out, sizeof(s_env_palette_out), "%s", (env != NULL) ? env : "");
   env = getenv("DS1EDIT_SW_COVERAGE");
   s_env_coverage = (env != NULL) && (env[0] == '1');
   if (s_env_coverage)
      printf("map_sw: coverage planes\n");
   fflush(stdout);
}

unsigned map_sw_gpu_compat(void)
{
   if (s_compat_hook >= 0)
      return (unsigned) s_compat_hook;
   map_sw_read_env();
   return s_env_compat;
}

int map_sw_dump_planes(int with_tags)
{
   map_sw_read_env();
   if ((with_tags & CANVAS_PLANE_TAGS) && s_env_coverage)
      with_tags |= CANVAS_PLANE_COVERAGE;
   return with_tags;
}

/* The GPU path's blends as palette tables: each continuous formula of
   preview.c (a5_alpha_tint(a) under ALPHA / INVERSE_ALPHA, the additive,
   multiply and screen blenders) evaluated on the palette's RGB and snapped
   to the nearest entry, as CM_TRANS is. Used only under the switches above. */

static MAP_SW_COMPAT_TABLES *s_compat_tab[ACT_MAX];
static const SW_TABLES      *s_compat_src[ACT_MAX];
static RGBA_PALETTE          s_compat_pal[ACT_MAX];   /* the palette they were built on */

static uint8_t sw_round_channel(double v)
{
   return (uint8_t) ((v <= 0.0) ? 0 : (v >= 255.0) ? 255 : (int) (v + 0.5));
}

static const MAP_SW_COMPAT_TABLES *sw_compat_tables(int pal_idx, const SW_TABLES *t)
{
   const RGBA_PALETTE   *pal = &glb_ds1edit.vga_pal[pal_idx];
   MAP_SW_COMPAT_TABLES *c;
   /* the tint's alpha reaches the blender as an 8-bit value (measured on
      both the memory-bitmap and the OpenGL path: 0.5 blends as 128/255) */
   static const double   alpha[3] = { 64.0 / 255.0, 128.0 / 255.0, 191.0 / 255.0 };
   int                   m, d, s, k, level;
   double                rd[3], rs[3], o[3], keep;

   if ((s_compat_tab[pal_idx] != NULL) && (s_compat_src[pal_idx] == t) &&
       (memcmp(&s_compat_pal[pal_idx], pal, sizeof(*pal)) == 0))
      return s_compat_tab[pal_idx];
   if (s_compat_tab[pal_idx] == NULL)
   {
      s_compat_tab[pal_idx] = (MAP_SW_COMPAT_TABLES *) calloc(1, sizeof(MAP_SW_COMPAT_TABLES));
      if (s_compat_tab[pal_idx] == NULL)
         return NULL;
   }
   c = s_compat_tab[pal_idx];
   for (d = 0; d < 256; d++)
   {
      rd[0] = pal->colors[d].r;
      rd[1] = pal->colors[d].g;
      rd[2] = pal->colors[d].b;
      for (s = 0; s < 256; s++)
      {
         rs[0] = pal->colors[s].r;
         rs[1] = pal->colors[s].g;
         rs[2] = pal->colors[s].b;
         for (m = 0; m < 7; m++)
         {
            if (m == 5)
               continue;
            for (k = 0; k < 3; k++)
            {
               if (m <= 2)
                  /* a5_alpha_tint(a) under ALPHA / INVERSE_ALPHA */
                  o[k] = rs[k] * alpha[m] + rd[k] * (1.0 - alpha[m]);
               else if (m == 3)
                  o[k] = rs[k] + rd[k];                      /* ONE, ONE              */
               else if (m == 4)
                  o[k] = rs[k] * rd[k] / 255.0;              /* DEST_COLOR, ZERO      */
               else
                  o[k] = rs[k] + rd[k] * (1.0 - rs[k] / 255.0); /* ONE, INV_SRC_COLOR */
            }
            c->blend[m][d * 256 + s] = palette_find_closest(pal, sw_round_channel(o[0]),
                                                            sw_round_channel(o[1]),
                                                            sw_round_channel(o[2]));
         }
      }
      for (s = 0; s < 256; s++)          /* wpreview_draw_trans_bitmap(0.5) */
         c->tint50[d * 256 + s] = palette_find_closest(
            pal, sw_round_channel(pal->colors[s].r * alpha[1] + rd[0] * (1.0 - alpha[1])),
            sw_round_channel(pal->colors[s].g * alpha[1] + rd[1] * (1.0 - alpha[1])),
            sw_round_channel(pal->colors[s].b * alpha[1] + rd[2] * (1.0 - alpha[1])));
      for (k = 0; k < 2; k++)
      {
         level = k ? 28 : 10;                               /* a5_draw_shadow_sprite */
         /* black at alpha 1 - L/32, the alpha as an 8-bit value */
         keep = 1.0 - (double) (int) ((1.0 - level / 32.0) * 255.0 + 0.5) / 255.0;
         c->shade[k][d] = palette_find_closest(pal,
                                               sw_round_channel(rd[0] * keep),
                                               sw_round_channel(rd[1] * keep),
                                               sw_round_channel(rd[2] * keep));
      }
   }
   s_compat_src[pal_idx] = t;
   s_compat_pal[pal_idx] = *pal;
   return c;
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
   ctx->blended_shadows = 1;          /* the game's default (renderer-113c.json) */
   ctx->gpu_compat  = map_sw_gpu_compat();
   map_sw_read_env();
   ctx->hide_objects = s_env_hide_objects;
   ctx->block_variant = s_env_block_variant;
   ctx->variant_walls = s_env_variant_walls;
   if (s_env_palette_out[0])
   {
      /* test hook: the RGB the presentation uses, 256 x 3 bytes, once */
      FILE *pf = fopen(s_env_palette_out, "wb");
      int   i;

      if (pf != NULL)
      {
         for (i = 0; i < 256; i++)
         {
            fputc(glb_ds1edit.vga_pal[pal_idx].colors[i].r, pf);
            fputc(glb_ds1edit.vga_pal[pal_idx].colors[i].g, pf);
            fputc(glb_ds1edit.vga_pal[pal_idx].colors[i].b, pf);
         }
         fclose(pf);
      }
      s_env_palette_out[0] = 0;
   }
   if (ctx->gpu_compat & (MAP_SW_COMPAT_SHADOW_SHEAR | MAP_SW_COMPAT_SHADOW_LEVEL |
                          MAP_SW_COMPAT_BLEND_TABLES | MAP_SW_COMPAT_SHADOW_TILE_TABLE |
                          MAP_SW_COMPAT_SELECTION_TINT))
   {
      ctx->compat = sw_compat_tables(pal_idx, ctx->tables);
      if (ctx->compat == NULL)
         return 0;
      if (ctx->gpu_compat & MAP_SW_COMPAT_SELECTION_TINT)
         ctx->trans = ctx->compat->tint50;     /* the GPU's tint as it draws it */
   }
   return 1;
}

static DS1_CANVAS s_frame;
static int        s_frame_tags;

DS1_CANVAS *map_sw_frame_canvas(int32_t w, int32_t h, int with_tags)
{
   with_tags = with_tags ? map_sw_dump_planes(CANVAS_PLANE_TAGS) : 0;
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

/* The zoom code for the sprite cache: under the zoom-decimation switch the
   copies are sampled at each pixel's centre, as the GPU samples a scaled
   bitmap (SC_ZOOM_CENTRE). */
static int sw_sprite_zoom(const MAP_SW_CONTEXT *ctx, int ds1_idx)
{
   return sw_zoom(ds1_idx) |
          ((ctx->gpu_compat & MAP_SW_COMPAT_ZOOM_CENTRE) ? SC_ZOOM_CENTRE : 0);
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
      return spritecache_get(ct, &f, sw_sprite_zoom(ctx, ds1_idx)); /* NULL = decimated to nothing */
   }
   return sw_placeholder(ctx, ds1_idx, dt1_idx, block_idx, w1);
}

/* Floor blocks: opaque inside the isometric blocks, index 0 included
   (iso-floor-index0-transparent). The shape is the decoder's own record of
   the pixels it wrote, kept on the floor tile by dt1_all_zoom_make
   (CACHED_TILE.opaque_mask); a tile without one keeps index 0 transparent,
   as in the GPU path. */
static const DS1_RLE *sw_floor_sprite(const MAP_SW_CONTEXT *ctx, int ds1_idx,
                                      int dt1_idx, int block_idx, int *w1)
{
   CACHED_TILE        *ct = sw_block_tile(dt1_idx, block_idx);
   DS1EDIT_INDEX_FRAME f, mask;
   int                 z = sw_sprite_zoom(ctx, ds1_idx);

   if (ct == NULL)
      return sw_placeholder(ctx, ds1_idx, dt1_idx, block_idx, w1);
   *w1 = ct->width;
   sw_frame_view(ct->indices, ct->width, ct->height, &f);
   if ((ct->opaque_mask == NULL) || (ctx->gpu_compat & MAP_SW_COMPAT_FLOOR_INDEX0))
      return spritecache_get(ct, &f, z);
   sw_frame_view(ct->opaque_mask, ct->width, ct->height, &mask);
   return spritecache_get_opaque_masked(ct, &f, &mask, z);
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

/* Test hook DS1EDIT_SW_BLOCK_VARIANT=k (k >= 1, the game-truth check): the
   cell's block replaced by the k-th (mod count) of the blocks the game may
   pick for the same orientation / main / sub index (used_by_game, by rarity,
   misc_check_tiles_conflicts). The block table is sorted on that key, so the
   candidates are contiguous. 0 = the editor's block, as shipped. */
static int sw_variant_bt(const MAP_SW_CONTEXT *ctx, const DS1_S *d, int bt_idx)
{
   const BLOCK_TABLE_S *bt = d->block_table, *b0;
   int lo, hi, i, n = 0, k;

   if ((ctx->block_variant <= 0) || (bt == NULL) || (bt_idx <= 0) || (bt_idx >= d->bt_num))
      return bt_idx;
   b0 = bt + bt_idx;
   for (lo = bt_idx; (lo > 1) && (bt[lo - 1].orientation == b0->orientation) &&
                     (bt[lo - 1].main_index == b0->main_index) &&
                     (bt[lo - 1].sub_index == b0->sub_index); lo--)
      ;
   for (hi = bt_idx; (hi + 1 < d->bt_num) && (bt[hi + 1].orientation == b0->orientation) &&
                     (bt[hi + 1].main_index == b0->main_index) &&
                     (bt[hi + 1].sub_index == b0->sub_index); hi++)
      ;
   for (i = lo; i <= hi; i++)
      n += bt[i].used_by_game ? 1 : 0;
   if (n <= 1)
      return bt_idx;
   k = ctx->block_variant % n;
   for (i = lo; i <= hi; i++)
      if (bt[i].used_by_game && (k-- == 0))
         return i;
   return bt_idx;
}

/* With the variant hook on: the largest number of blocks the game may pick
   for one key in this DS1, printed once, so a harness knows how many
   variants cover every candidate (k = 0 .. n - 1). */
static void sw_report_variant_groups(const MAP_SW_CONTEXT *ctx, const DS1_S *d)
{
   static int reported = 0;
   int i, n = 0, best = 1;

   if ((ctx->block_variant <= 0) || reported || (d->block_table == NULL))
      return;
   reported = 1;
   for (i = 1; i < d->bt_num; i++)
   {
      const BLOCK_TABLE_S *a = d->block_table + i, *b = a - 1;

      if ((i == 1) || (a->orientation != b->orientation) || (a->main_index != b->main_index) ||
          (a->sub_index != b->sub_index))
         n = 0;
      n += a->used_by_game ? 1 : 0;
      if (n > best)
         best = n;
   }
   printf("map_sw: block-variant candidates up to %d\n", best);
   fflush(stdout);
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
         case 3:
            if ((ctx->gpu_compat & MAP_SW_COMPAT_SHADOW_TILE_TABLE) && (ctx->compat != NULL))
               canvas_blit_rle_cmap(cv, spr, sx, y1, 0, ctx->compat->tint50); /* GPU's 50 % tint */
            else if (ctx->blended_shadows)
               canvas_blit_rle_cmap(cv, spr, sx, y1, 0, ctx->shadow);
            else
               canvas_blit_rle(cv, spr, sx, y1, 0);   /* Blended Shadows off */
            break;
         case 2:  canvas_blit_rle_cmap(cv, spr, sx, y1, 0, ctx->fade);   break;   /* editor */
         default:                                                       break;
         }
      }
   }
}

/* The order a cell's layers are drawn in: by layer index, stable
   (editor-layer-order-prop1), or under the switch the GPU path's prop1
   sort (wpreview_sort_order_data; walls of orientation 10 count as 255 in
   wpreview_draw_w, not in wpreview_draw_r). order[] gets layer indices. */
#define SW_MAX_LAYERS 8
enum { SW_LAYERS_FLOOR, SW_LAYERS_WALL, SW_LAYERS_ROOF };

static void sw_layer_order(const MAP_SW_CONTEXT *ctx, const DS1_S *d, int x, int y,
                           int which, int order[SW_MAX_LAYERS])
{
   ORDER_DATA_S od[SW_MAX_LAYERS];
   int n, num = (which == SW_LAYERS_FLOOR) ? d->floor_num : d->wall_num;

   if (num > SW_MAX_LAYERS)
      num = SW_MAX_LAYERS;
   for (n = 0; n < SW_MAX_LAYERS; n++)
      order[n] = n;
   if (!(ctx->gpu_compat & MAP_SW_COMPAT_LAYER_ORDER_PROP1))
      return;
   for (n = 0; n < num; n++)
   {
      od[n].idx = n;
      if (which == SW_LAYERS_FLOOR)
         od[n].height = d->floor_buff[(y * d->floor_line) + (x * d->floor_num) + n].prop1;
      else
      {
         const CELL_W_S *w = d->wall_buff + (y * d->wall_line) + (x * d->wall_num) + n;

         od[n].height = w->prop1;
         if ((which == SW_LAYERS_WALL) && (w->orientation == 10))
            od[n].height = 255;
      }
   }
   wpreview_sort_order_data(od, num);
   for (n = 0; n < num; n++)
      order[n] = od[n].idx;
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
   if ((bt_ptr->type == BT_STATIC) && !ctx->variant_walls)
      bt_ptr = d->block_table + sw_variant_bt(ctx, d, bt_idx);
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
   int order[SW_MAX_LAYERS], k;

   sw_layer_order(ctx, d, x, y, SW_LAYERS_WALL, order);
   for (k = 0; k < d->wall_num; k++)
   {
      n = order[k];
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
      bt_ptr = d->block_table + (ctx->variant_walls ? sw_variant_bt(ctx, d, bt_idx) : bt_idx);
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

/* ---- objects ------------------------------------------------------------------
   Ports of wpreview_draw_an_object and wpreview_draw_an_object_shad
   (preview.c) for one object, drawn the game's way: the COF layer's draw
   mode through its D2CMP table, lit in MOD_L, and the unit shadow of D2CMP
   0x6fe1fec0. Where each object goes is decided by the passes below. */

/* Solid index 0: the unit shadow with Blended Shadows off. */
static const uint8_t s_zero_row[256];

/* A sprite position in map pixels that no canvas can reach; beyond it an
   object is skipped rather than its offsets added in 32 bits. */
#define SW_OBJ_FAR ((int64_t) 1 << 28)

static long sw_floor_div5(long v)
{
   return (v >= 0) ? (v / 5L) : -((-v + 4L) / 5L);
}

/* The editor's test (editobj_is_out_of_bounds): outside width*5 x height*5. */
static int sw_object_oob(const DS1_S *d, int o)
{
   const OBJ_S *ob = &d->obj[o];

   return (ob->x < 0) || (ob->x >= (long) d->width * 5) ||
          (ob->y < 0) || (ob->y >= (long) d->height * 5);
}

/* The object's COF, or NULL when it has nothing to draw (as the GPU path). */
static COF_S *sw_object_cof(const DS1_S *d, int o)
{
   int    desc = d->obj[o].desc_idx;
   COF_S *cof;

   if ((glb_ds1edit.obj_desc == NULL) || (desc < 0) || (desc >= glb_ds1edit.obj_desc_num))
      return NULL;
   if (glb_ds1edit.obj_desc[desc].usage_count == 0)
      return NULL;
   cof = glb_ds1edit.obj_desc[desc].cof;
   if ((cof == NULL) || (cof->fpd == 0) || (cof->lay == 0) || (cof->priority == NULL))
      return NULL;
   /* priority[] holds dir * fpd * lay entries: a COF without directions, or
      a current direction outside them, would be read out of range */
   if ((cof->dir <= 0) || (cof->cur_dir < 0) || (cof->cur_dir >= cof->dir))
      return NULL;
   return cof;
}

/* Floor-level object: the game's floor-layer flag (death mode or flagged
   units, D2Client 0x6fb2a5d0), which is the editor's orderflag 1. */
static int sw_object_floor_level(const COF_S *cof)
{
   return cof->orderflag == 1;
}

/* Frame f of a layer. Without index data but with a bitmap the decode
   failed half-way: the placeholder box for the body, nothing for a shadow. */
static const DS1_RLE *sw_layer_sprite(const MAP_SW_CONTEXT *ctx, int ds1_idx,
                                      LAY_INF_S *lay, int f, int placeholder)
{
   CACHED_TILE        *ct = NULL;
   DS1EDIT_INDEX_FRAME fr;
   int                 mul, div, side;

   if ((f < 0) || (f >= lay->bmp_num))
      return NULL;
   if (lay->cache != NULL)
      ct = lay->cache[f];
   if ((ct != NULL) && (ct->indices != NULL) && (ct->width > 0) && (ct->height > 0))
   {
      sw_frame_view(ct->indices, ct->width, ct->height, &fr);
      return spritecache_get(ct, &fr, sw_sprite_zoom(ctx, ds1_idx));
   }
   if (!placeholder || (lay->bmp == NULL) || (lay->bmp[f] == NULL))
      return NULL;
   spritecache_log_failure_once(&lay->bmp[f], "a COF layer frame");
   if (!sc_zoom_ratio(sw_zoom(ds1_idx), &mul, &div))
      return NULL;
   side = 16 * mul / div;
   return spritecache_placeholder(side > 0 ? side : 1, side > 0 ? side : 1, ctx->placeholder);
}

/* One body layer in its draw mode (renderer-113c.json draw_modes): mode =
   trans_b when trans_a is set, else 5. 0-4 and 6 blend through their table,
   the source darkened first when lit; 7 remaps the source through the
   brighten table, then through the darkness row of the light doubled (at
   least 0x40); 5 and anything else is opaque, lit or not. `light` is the
   game's light byte, 255 = none. */
static void sw_draw_layer(DS1_CANVAS *cv, const MAP_SW_CONTEXT *ctx, const DS1_RLE *spr,
                          int32_t x, int32_t y, const LAY_INF_S *lay, int light)
{
   const SW_TABLES *t = ctx->tables;
   const uint8_t   *blend, *dark, *bright;
   uint8_t          src[256];
   int              mode = lay->trans_a ? lay->trans_b : 5, i;

   if ((mode == 7) && (ctx->gpu_compat & MAP_SW_COMPAT_MODE7))
      mode = 5;                                  /* GPU: trans_b 7 is opaque */
   if (mode == 7)
   {
      light = (light * 2 > 0xff) ? 0xff : (light * 2 < 0x40) ? 0x40 : light * 2;
      dark = sw_tables_dark(t, light);
      bright = sw_tables_bright(t);
      if (bright == NULL)
         return;
      if (dark != NULL)
      {
         for (i = 0; i < 256; i++)
            src[i] = dark[bright[i]];
         bright = src;
      }
      canvas_blit_rle_lit(cv, spr, x, y, 0, bright);
      return;
   }

   dark = sw_tables_dark(t, light);
   blend = ((mode >= 0) && (mode <= 6) && (mode != 5)) ? sw_tables_blend(t, mode) : NULL;
   if ((blend != NULL) && (ctx->gpu_compat & MAP_SW_COMPAT_BLEND_TABLES) && (ctx->compat != NULL))
      blend = ctx->compat->blend[mode];          /* GPU formula, snapped */
   if (blend != NULL)
   {
      if (dark != NULL)
         canvas_blit_rle_cmap_lit(cv, spr, x, y, 0, blend, dark, CANVAS_TAG_TABLE);
      else
         canvas_blit_rle_cmap(cv, spr, x, y, 0, blend);
   }
   else if (dark != NULL)
      canvas_blit_rle_lit(cv, spr, x, y, 0, dark);
   else
      canvas_blit_rle(cv, spr, x, y, 0);
}

/* Object o's body (shadow = 0) or its shadow (shadow = 1). */
static void sw_draw_object(DS1_CANVAS *cv, const MAP_SW_CONTEXT *ctx, int ds1_idx, int o,
                           int shadow)
{
   DS1_S         *d = &glb_ds1[ds1_idx];
   COF_S         *cof = sw_object_cof(d, o);
   LAY_INF_S     *lay;
   const DS1_RLE *spr;
   const uint8_t *shade;
   int            c, f, p, stretch, light = 255;
   int            mul = d->height_mul, div = d->height_div;
   int64_t        dx0, dy0, dx, dy;
   UBYTE          new_frame;
   char           label[48];

   if (cof == NULL)
      return;
   new_frame = (UBYTE) (cof->cur_frame + d->obj[o].frame_delta);
   while (new_frame >= cof->fpd)
      new_frame -= cof->fpd;

   dx0 = (((int64_t) d->obj[o].y - 2) * -d->tile_w / 10) +
         (((int64_t) d->obj[o].x + 3) * d->tile_w / 10);
   dy0 = 4 + (((int64_t) d->obj[o].y - 2) * d->tile_h / 10) +
         (((int64_t) d->obj[o].x + 3) * d->tile_h / 10);
   if ((dx0 < -SW_OBJ_FAR) || (dx0 > SW_OBJ_FAR) || (dy0 < -SW_OBJ_FAR) || (dy0 > SW_OBJ_FAR))
      return;
   stretch = !((d->cur_zoom == ZM_11) || (d->cur_zoom == ZM_21) ||
               (glb_config.stretch_sprites != TRUE));
   if (!shadow && (glb_ds1edit.mode == MOD_L))
      light = sw_light_at(ctx, (int) dx0, (int) dy0);   /* cof-light-mod-l */
   shade = ctx->blended_shadows ? ctx->tables->dark[8] : s_zero_row;

   for (c = 0; c < cof->lay; c++)
   {
      p = cof->cur_dir * cof->lay * cof->fpd + c + new_frame * cof->lay;
      p = cof->priority[p];
      if (p >= COMPOSIT_NB)
         continue;
      lay = &cof->lay_inf[p];
      if (shadow && (lay->shad_a == 0))
         continue;
      if ((lay->bmp == NULL) && (lay->cache == NULL))
         continue;
      f = (new_frame >= lay->bmp_num) ? lay->last_good_frame : new_frame;
      spr = sw_layer_sprite(ctx, ds1_idx, lay, f, !shadow);
      if (spr == NULL)
         continue;

      if (shadow || stretch)
      {
         /* the two offsets rounded separately, as the GPU stretch and
            shadow paths do */
         dx = dx0 - glb_ds1edit.win_preview.x0 + (cof->xoffset * mul / div) + (lay->off_x * mul / div);
         dy = dy0 - glb_ds1edit.win_preview.y0 + (cof->yoffset * mul / div) + (lay->off_y * mul / div);
      }
      else
      {
         dx = dx0 - glb_ds1edit.win_preview.x0 + (cof->xoffset + lay->off_x) * mul / div;
         dy = dy0 - glb_ds1edit.win_preview.y0 + (cof->yoffset + lay->off_y) * mul / div;
      }
      if ((dx < -SW_OBJ_FAR) || (dx > SW_OBJ_FAR) || (dy < -SW_OBJ_FAR) || (dy > SW_OBJ_FAR))
         continue;

      if (shadow)
      {
         const uint8_t *tab = shade;

         /* cof-shadow-level's switch: the GPU's black tint, dst * L / 32 with
            L = trans_a ? 28 : 10; cof-shadow-shear's: the sprite's own shape */
         if ((ctx->gpu_compat & MAP_SW_COMPAT_SHADOW_LEVEL) && (ctx->compat != NULL))
            tab = ctx->compat->shade[lay->trans_a ? 1 : 0];
         if (ctx->gpu_compat & MAP_SW_COMPAT_SHADOW_SHEAR)
            canvas_blit_rle_shade(cv, spr, (int32_t) dx, (int32_t) dy, 0, tab);
         else
            canvas_blit_rle_shadow(cv, spr, (int32_t) dx, (int32_t) dy, tab);
      }
      else
      {
         sw_draw_layer(cv, ctx, spr, (int32_t) dx, (int32_t) dy, lay, light);
         if (new_frame < lay->bmp_num)
            lay->last_good_frame = f;
      }
   }

   if (shadow || (glb_ds1edit.mode == MOD_O))
      return;
   if (d->objects_layer_mask == OL_SPEED)
   {
      dx = dx0 - glb_ds1edit.win_preview.x0 - 44;
      dy = dy0 - glb_ds1edit.win_preview.y0 - 8;
      snprintf(label, sizeof(label), "speed = %3li", cof->spd_mul);
      sw_text((int32_t) dx + 1, (int32_t) dy + 1, 0, label);
      sw_text((int32_t) dx, (int32_t) dy, 255, label);
   }
}

/* Objects by bin. A bin is the DS1 tile under the object (D2Client
   0x6fb2a8b4), and inside a bin objects keep insertion order (0x6fb2a500
   appends; no depth sort): here the DS1's object order. Rebuilt every
   frame over the visible tiles; objects outside the map are left to
   sw_pass_oob_objects and never index the grid. */
static int   *s_bin_head, *s_bin_next;
static size_t s_bin_head_cap, s_bin_next_cap;
static int    s_bin_x0, s_bin_y0, s_bin_w, s_bin_h;

static int sw_grow(int **buf, size_t *cap, size_t n)
{
   int *p;

   if (n <= *cap)
      return 1;
   p = (int *) realloc(*buf, n * sizeof(int));
   if (p == NULL)
      return 0;
   *buf = p;
   *cap = n;
   return 1;
}

static void sw_bin_objects(int ds1_idx, int x0, int x1, int y0, int y1, int drawing_order)
{
   const DS1_S *d = &glb_ds1[ds1_idx];
   long tx, ty;
   size_t cells, i;
   int o, k;

   s_bin_w = s_bin_h = 0;
   if ((d->obj == NULL) || (d->obj_num <= 0) || (d->animations_layer_mask == 0) ||
       (x1 < x0) || (y1 < y0))
      return;
   cells = (size_t) (x1 - x0 + 1) * (size_t) (y1 - y0 + 1);
   if (!sw_grow(&s_bin_head, &s_bin_head_cap, cells) ||
       !sw_grow(&s_bin_next, &s_bin_next_cap, (size_t) d->obj_num))
   {
      static int warned = 0;
      if (!warned)
      {
         warned = 1;
         fprintf(stderr, "render: out of memory binning %d objects; objects not drawn\n",
                 d->obj_num);
      }
      return;
   }
   for (i = 0; i < cells; i++)
      s_bin_head[i] = -1;
   for (o = 0; o < d->obj_num; o++)
      s_bin_next[o] = -2;                     /* not binned yet */
   s_bin_x0 = x0;
   s_bin_y0 = y0;
   s_bin_w  = x1 - x0 + 1;
   s_bin_h  = y1 - y0 + 1;
   for (k = d->obj_num - 1; k >= 0; k--)        /* prepend backwards = append order */
   {
      /* the unit-bin-order switch: the GPU path's sub-tile drawing_order */
      o = (drawing_order && (d->drawing_order != NULL)) ? d->drawing_order[k] : k;
      if ((o < 0) || (o >= d->obj_num) || (s_bin_next[o] != -2))
         continue;                           /* out of range, or a repeated entry:
                                                binning it twice would make a cycle */
      if (sw_object_oob(d, o))
         continue;
      tx = sw_floor_div5(d->obj[o].x) - x0;
      ty = sw_floor_div5(d->obj[o].y) - y0;
      if ((tx < 0) || (tx >= s_bin_w) || (ty < 0) || (ty >= s_bin_h))
         continue;
      i = (size_t) ty * (size_t) s_bin_w + (size_t) tx;
      s_bin_next[o] = s_bin_head[i];
      s_bin_head[i] = o;
   }
}

/* The first object of bin (c, r), -1 for none; then s_bin_next[o]. */
static int sw_bin_first_object(int c, int r)
{
   c -= s_bin_x0;
   r -= s_bin_y0;
   if ((c < 0) || (c >= s_bin_w) || (r < 0) || (r >= s_bin_h))
      return -1;
   return s_bin_head[(size_t) r * (size_t) s_bin_w + (size_t) c];
}

/* ---- passes ---------------------------------------------------------------- */

/* The visible tiles and the tile under the mouse. */
typedef struct SW_VIEW
{
   int ds1_idx;
   int x0, x1, y0, y1;
   int cx, cy;
   unsigned compat;                    /* MAP_SW_COMPAT_* */
} SW_VIEW;

static MAP_SW_WALK_FN s_walk_fn;
static void          *s_walk_user;

void map_sw_set_walk_observer(MAP_SW_WALK_FN fn, void *user)
{
   s_walk_fn   = fn;
   s_walk_user = user;
}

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
   *y = ((kind == MAP_SW_BIN_WALL) && !(v->compat & MAP_SW_COMPAT_WALL_BIN_ROW)) ? r + 1 : r;
   if ((*x < v->x0) || (*x > v->x1) || (*y < v->y0) || (*y > v->y1))
      return 0;
   sw_cell_anchor(d, *x, *y, mx, my);
   if (!((*mx >= w->x0 - d->tile_w) && (*mx < w->x0 + w->w) &&
         (*my >= w->y0 - d->tile_h * 2) && (*my < w->y0 + w->h + d->tile_h * 2)))
      return 0;
   *selected = (glb_ds1edit.mode == MOD_T) && (*x == v->cx) && (*y == v->cy);
   if (s_walk_fn != NULL)
      s_walk_fn(c, r, *x, *y, kind, s_walk_user);
   return 1;
}

/* Bins run one row above the first visible row (its walls sit there). */
#define SW_FOR_EACH_BIN(v, c, r) \
   for ((r) = (v)->y0 - 1; (r) <= (v)->y1; (r)++) \
      for ((c) = (v)->x0; (c) <= (v)->x1; (c)++)

/* Shadow pass, after the bin's shadow tiles: its units in insertion order,
   each one as the game queues it (D2Client 0x6fb2a5d0): a floor-level unit
   as itself, with no shadow; any other unit as its shadow. The tile under
   the unit must be in the view, as the GPU path's per-tile test has it. */
static void sw_bin_floor_units(DS1_CANVAS *cv, const MAP_SW_CONTEXT *ctx,
                               const SW_VIEW *v, int c, int r)
{
   const DS1_S *d = &glb_ds1[v->ds1_idx];
   const COF_S *cof;
   int o = sw_bin_first_object(c, r), x, y, mx, my, sel;

   if ((o < 0) || !sw_bin_cell(v, c, r, MAP_SW_BIN_FLOOR, &x, &y, &mx, &my, &sel))
      return;
   for (; o >= 0; o = s_bin_next[o])
   {
      cof = sw_object_cof(d, o);
      if (cof == NULL)
         continue;
      if (!sw_object_floor_level(cof))
         sw_draw_object(cv, ctx, v->ds1_idx, o, 1);
      else
      {
         if (v->compat & MAP_SW_COMPAT_FLOOR_UNITS_SHADOW)
            sw_draw_object(cv, ctx, v->ds1_idx, o, 1);     /* GPU: casts one */
         if (!(v->compat & MAP_SW_COMPAT_FLOOR_UNITS_PASS))
            sw_draw_object(cv, ctx, v->ds1_idx, o, 0);
      }
   }
}

/* Under the floor-level-objects-in-shadow-pass switch: the GPU path's pass 3,
   every orderflag 1 object after all the shadows, tile by tile. */
static void sw_pass_floor_level_objects(DS1_CANVAS *cv, const MAP_SW_CONTEXT *ctx,
                                        const SW_VIEW *v)
{
   const DS1_S *d = &glb_ds1[v->ds1_idx];
   const COF_S *cof;
   int c, r, o, x, y, mx, my, sel;

   for (r = v->y0; r <= v->y1; r++)
      for (c = v->x0; c <= v->x1; c++)
      {
         o = sw_bin_first_object(c, r);
         if ((o < 0) || !sw_bin_cell(v, c, r, MAP_SW_BIN_FLOOR, &x, &y, &mx, &my, &sel))
            continue;
         for (; o >= 0; o = s_bin_next[o])
         {
            cof = sw_object_cof(d, o);
            if ((cof != NULL) && sw_object_floor_level(cof))
               sw_draw_object(cv, ctx, v->ds1_idx, o, 0);
         }
      }
}

/* Main pass, after the bin's walls: its other units in insertion order
   (orderflag 0 and 2; any other value is never drawn, as on the GPU path). */
static void sw_bin_units(DS1_CANVAS *cv, const MAP_SW_CONTEXT *ctx,
                         const SW_VIEW *v, int c, int r)
{
   const DS1_S *d = &glb_ds1[v->ds1_idx];
   const COF_S *cof;
   int o = sw_bin_first_object(c, r), x, y, mx, my, sel;

   if ((o < 0) || !sw_bin_cell(v, c, r, MAP_SW_BIN_FLOOR, &x, &y, &mx, &my, &sel))
      return;
   for (; o >= 0; o = s_bin_next[o])
   {
      cof = sw_object_cof(d, o);
      if ((cof != NULL) && ((cof->orderflag == 0) || (cof->orderflag == 2)))
         sw_draw_object(cv, ctx, v->ds1_idx, o, 0);
   }
}

/* 1. Lower walls, orientation 16-19, every bin (0x6fb4ec10). */
static void sw_pass_lower_walls(DS1_CANVAS *cv, const MAP_SW_CONTEXT *ctx, const SW_VIEW *v)
{
   int c, r, x, y, mx, my, sel;

   SW_FOR_EACH_BIN(v, c, r)
      if (sw_bin_cell(v, c, r, MAP_SW_BIN_WALL, &x, &y, &mx, &my, &sel))
         sw_draw_w(cv, ctx, v->ds1_idx, x, y, mx, my, sel, SW_WALLS_LOWER);
}

/* A cell's floors, all layers, in sw_layer_order. */
static void sw_draw_cell_floors(DS1_CANVAS *cv, const MAP_SW_CONTEXT *ctx, int ds1_idx,
                                int x, int y, int mx, int my, int sel)
{
   int order[SW_MAX_LAYERS], n;

   sw_layer_order(ctx, &glb_ds1[ds1_idx], x, y, SW_LAYERS_FLOOR, order);
   for (n = 0; (n < glb_ds1[ds1_idx].floor_num) && (n < SW_MAX_LAYERS); n++)
      sw_draw_f(cv, ctx, ds1_idx, x, y, mx, my, sel, order[n]);
}

/* 2. Floors, layer 1 then layer 2 across the DS1 as one room (0x6fac4050);
   under the floor-layer-major switch, cell by cell, every layer of a cell. */
static void sw_pass_floors(DS1_CANVAS *cv, const MAP_SW_CONTEXT *ctx, const SW_VIEW *v)
{
   const DS1_S *d = &glb_ds1[v->ds1_idx];
   int n, c, r, x, y, mx, my, sel, order[SW_MAX_LAYERS];

   if (v->compat & MAP_SW_COMPAT_FLOOR_TILE_MAJOR)
   {
      for (r = v->y0; r <= v->y1; r++)
         for (c = v->x0; c <= v->x1; c++)
            if (sw_bin_cell(v, c, r, MAP_SW_BIN_FLOOR, &x, &y, &mx, &my, &sel))
               sw_draw_cell_floors(cv, ctx, v->ds1_idx, x, y, mx, my, sel);
      return;
   }
   for (n = 0; (n < d->floor_num) && (n < SW_MAX_LAYERS); n++)
      for (r = v->y0; r <= v->y1; r++)
         for (c = v->x0; c <= v->x1; c++)
            if (sw_bin_cell(v, c, r, MAP_SW_BIN_FLOOR, &x, &y, &mx, &my, &sel))
            {
               sw_layer_order(ctx, d, x, y, SW_LAYERS_FLOOR, order);
               sw_draw_f(cv, ctx, v->ds1_idx, x, y, mx, my, sel, order[n]);
            }
}

/* Under the editor-pass1-interleave switch, the GPU path's pass 1 in place of
   passes 1 and 2 and the shadow tiles: cell by cell, its lower walls, its
   floors, its shadow tiles. */
static void sw_pass_base_interleaved(DS1_CANVAS *cv, const MAP_SW_CONTEXT *ctx,
                                     const SW_VIEW *v)
{
   int c, r, x, y, mx, my, sel;

   for (r = v->y0; r <= v->y1; r++)
      for (c = v->x0; c <= v->x1; c++)
         if (sw_bin_cell(v, c, r, MAP_SW_BIN_FLOOR, &x, &y, &mx, &my, &sel))
         {
            sw_draw_w(cv, ctx, v->ds1_idx, x, y, mx, my, sel, SW_WALLS_LOWER);
            sw_draw_cell_floors(cv, ctx, v->ds1_idx, x, y, mx, my, sel);
            sw_draw_s(cv, ctx, v->ds1_idx, x, y, mx, my, sel);
         }
}

/* 3. Shadow pass, per bin (0x6fb4f270): the bin's list in insertion order,
   the room's shadow tiles first, then its units (0x6fb2a5d0 appends tile
   entries before unit entries). */
static void sw_pass_shadows(DS1_CANVAS *cv, const MAP_SW_CONTEXT *ctx, const SW_VIEW *v)
{
   int c, r, x, y, mx, my, sel;
   int tiles = !(v->compat & MAP_SW_COMPAT_PASS1_INTERLEAVE);    /* else in pass 1 */

   if (tiles && (v->compat & MAP_SW_COMPAT_SHADOW_TILE_ORDER))
   {
      /* GPU: every shadow tile (pass 1) before any object shadow (pass 2) */
      SW_FOR_EACH_BIN(v, c, r)
         if (sw_bin_cell(v, c, r, MAP_SW_BIN_WALL, &x, &y, &mx, &my, &sel))
            sw_draw_s(cv, ctx, v->ds1_idx, x, y, mx, my, sel);
      tiles = 0;
   }
   SW_FOR_EACH_BIN(v, c, r)
   {
      if (tiles && sw_bin_cell(v, c, r, MAP_SW_BIN_WALL, &x, &y, &mx, &my, &sel))
         sw_draw_s(cv, ctx, v->ds1_idx, x, y, mx, my, sel);
      sw_bin_floor_units(cv, ctx, v, c, r);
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
   int n, c, r, x, y, mx, my, sel, order[SW_MAX_LAYERS];

   if (v->compat & MAP_SW_COMPAT_ROOF_TILE_MAJOR)
   {
      /* GPU: tile by tile, every roof layer of a tile */
      SW_FOR_EACH_BIN(v, c, r)
         if (sw_bin_cell(v, c, r, MAP_SW_BIN_WALL, &x, &y, &mx, &my, &sel))
         {
            sw_layer_order(ctx, d, x, y, SW_LAYERS_ROOF, order);
            for (n = 0; (n < d->wall_num) && (n < SW_MAX_LAYERS); n++)
               sw_draw_r(cv, ctx, v->ds1_idx, x, y, mx, my, sel, order[n]);
         }
      return;
   }
   for (n = 0; (n < d->wall_num) && (n < SW_MAX_LAYERS); n++)
      SW_FOR_EACH_BIN(v, c, r)
         if (sw_bin_cell(v, c, r, MAP_SW_BIN_WALL, &x, &y, &mx, &my, &sel))
         {
            sw_layer_order(ctx, d, x, y, SW_LAYERS_ROOF, order);
            sw_draw_r(cv, ctx, v->ds1_idx, x, y, mx, my, sel, order[n]);
         }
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

/* Editor: objects outside the map (oob-objects-last). The game keeps them;
   the per-bin passes never reach them, so, as wpreview_draw_oob_objects
   does, every one is drawn at its real position after the map, shadows
   first, in the editor's drawing order. Nothing is looked up by tile; the
   blits clip. The warning marker and tinted labels stay the editor
   overlay's (wpreview_draw_objects, editobj_draw_obj_lab). */
static void sw_pass_oob_objects(DS1_CANVAS *cv, const MAP_SW_CONTEXT *ctx, int ds1_idx)
{
   const DS1_S *d = &glb_ds1[ds1_idx];
   int pass, i, o;

   if ((d->obj == NULL) || (d->animations_layer_mask == 0))
      return;
   for (pass = 0; pass < 2; pass++)
      for (i = 0; i < d->obj_num; i++)
      {
         o = (d->drawing_order != NULL) ? d->drawing_order[i] : i;
         if ((o < 0) || (o >= d->obj_num) || !sw_object_oob(d, o))
            continue;
         sw_draw_object(cv, ctx, ds1_idx, o, pass == 0);
      }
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
   v.compat = ctx->gpu_compat;
   sw_report_variant_groups(ctx, d);
   wpreview_get_visible_tile_bounds(ds1_idx, &v.x0, &v.x1, &v.y0, &v.y1);
   if (s_env_blend_log[0])
   {
      /* the GPU-formula tables by id (renderer_parity.py replays them) */
      if (!s_in_banded)
         canvas_blend_log_reset(&s_blend_log);
      s_blend_log.tables = 0;
      if (ctx->compat != NULL)
      {
         int m;

         for (m = 0; m < 7; m++)
            if (m != 5)
               canvas_blend_log_table(&s_blend_log, ctx->compat->blend[m], (uint8_t) m);
         canvas_blend_log_table(&s_blend_log, ctx->compat->tint50, 7);
         canvas_blend_log_table(&s_blend_log, ctx->compat->shade[0], 8);
         canvas_blend_log_table(&s_blend_log, ctx->compat->shade[1], 9);
      }
      if (!s_in_banded)
         s_blend_log.width = cv->w;
      cv->log = &s_blend_log;
   }
   if (ctx->hide_objects == 1)
      s_bin_w = s_bin_h = 0;              /* no bin holds an object */
   else
      sw_bin_objects(ds1_idx, v.x0, v.x1, v.y0, v.y1,
                     (v.compat & MAP_SW_COMPAT_UNIT_ORDER) != 0);

   if (v.compat & MAP_SW_COMPAT_PASS1_INTERLEAVE)
      sw_pass_base_interleaved(cv, ctx, &v);
   else
   {
      sw_pass_lower_walls(cv, ctx, &v);
      sw_pass_floors(cv, ctx, &v);
   }
   sw_pass_shadows(cv, ctx, &v);
   if (v.compat & MAP_SW_COMPAT_FLOOR_UNITS_PASS)
      sw_pass_floor_level_objects(cv, ctx, &v);
   if (glb_ds1edit.display_tile_grid == TG_OVERFLOOR)
      sw_tile_grid(cv, ds1_idx);        /* editor: over floors, under walls */
   sw_pass_main(cv, ctx, &v);
   sw_pass_roofs(cv, ctx, &v);
   if (d->special_layer_mask)
      sw_pass_special(cv, ctx, &v);
   if (!ctx->hide_objects)
      sw_pass_oob_objects(cv, ctx, ds1_idx);
   if (cv->log != NULL)
   {
      cv->log = NULL;
      if (!s_in_banded && !canvas_blend_log_write(&s_blend_log, s_env_blend_log))
         fprintf(stderr, "render: could not write the blend log %s\n", s_env_blend_log);
   }
}

/* ---- banded rendering ------------------------------------------------------- */

static int64_t s_single_budget = 0, s_band_budget = 0;

void map_sw_set_band_budget(int64_t single_pass_pixels, int64_t band_pixels)
{
   s_single_budget = (single_pass_pixels > 0) ? single_pass_pixels : 0;
   s_band_budget = (band_pixels > 0) ? band_pixels : 0;
}

int64_t map_sw_single_pass_budget(void)
{
   return (s_single_budget > 0) ? s_single_budget : MAP_SW_SINGLE_PASS_PIXELS;
}

static int64_t s_last_band_pixels;

int64_t map_sw_last_band_canvas_pixels(void)
{
   return s_last_band_pixels;
}

int64_t map_sw_band_budget(void)
{
   return (s_band_budget > 0) ? s_band_budget : MAP_SW_BAND_PIXELS;
}

int64_t map_sw_band_budget_for(int64_t w, int64_t h, int64_t margin, int with_tags)
{
   int64_t b = map_sw_band_budget(), planes = canvas_plane_count(with_tags), rows, need;

   if ((s_band_budget > 0) || (w <= 0) || (h <= 0))
      return b;                               /* the test hook is a hard limit */
   if (margin < 0)
      margin = 0;
   if (margin > h)
      margin = h;
   rows = (h < MAP_SW_BAND_MIN_ROWS) ? h : MAP_SW_BAND_MIN_ROWS;
   if ((w > MAP_SW_BAND_PIXELS_CEILING) || (rows + 2 * margin > MAP_SW_BAND_PIXELS_CEILING))
      return b;
   need = (rows + 2 * margin) * planes;
   if (need > MAP_SW_BAND_PIXELS_CEILING / w)
      return b;                               /* over the ceiling: refused as before */
   need *= w;
   if (need > b)
   {
      static int64_t logged = 0;

      if (need != logged)
      {
         logged = need;
         printf("map_sw: band budget grown to %lld pixel-planes (%lld x %lld, margin %lld)\n",
                (long long) need, (long long) w, (long long) h, (long long) margin);
         fflush(stdout);
      }
      return need;
   }
   return b;
}

int map_sw_plan_bands(int64_t w, int64_t h, int64_t margin, int with_tags, int32_t *band_h)
{
   int64_t band_px = map_sw_band_budget_for(w, h, margin, with_tags);
   int64_t rows, planes = canvas_plane_count(with_tags);

   if ((w <= 0) || (h <= 0))
   {
      if (band_h != NULL)
         *band_h = 1;
      return 0;
   }
   /* w and h are each far below 2^63 / 2^31 for any int32 pair, so the product
      is exact in 64 bits except at the extremes the compare below tolerates */
   if ((h <= INT64_MAX / w) && (w * h <= map_sw_single_pass_budget()))
   {
      if (band_h != NULL)
         *band_h = (int32_t) ((h > 0x7FFFFFFF) ? 0x7FFFFFFF : h);
      return 0;
   }
   if (margin < 0)
      margin = 0;
   if (margin > h)
      margin = h;
   if ((w > INT64_MAX / planes) || (w * planes > band_px))
      rows = 0;
   else
      rows = band_px / (w * planes) - 2 * margin;
   if (rows < 1)
   {
      if (band_h != NULL)
         *band_h = 0;
      return -1;
   }
   if (rows > h)
      rows = h;
   if (rows > 0x7FFFFFFF)
      rows = 0x7FFFFFFF;
   if (band_h != NULL)
      *band_h = (int32_t) rows;
   return 1;
}

static int64_t s_band_margin = -1;

void map_sw_set_band_margin(int64_t px)
{
   s_band_margin = (px >= 0) ? px : -1;
}

static int64_t sw_scaled_up(int64_t v, int mul, int div)
{
   return (v * mul + div - 1) / div;          /* v >= 0: rounded up, never short */
}

/* The reach of a sprite whose top is `top` pixels below its anchor (negative:
   above) and which is `h` high, both at 1:1: how far it can reach up or down
   from the anchor, whichever is larger, scaled and rounded up. A band needs
   that much margin on each side: up for sprites anchored below it, down for
   sprites anchored above it. */
static int64_t sw_reach(int64_t top, int64_t h, int mul, int div)
{
   int64_t up = (top < 0) ? -top : 0, down = top + h;

   if (down < 0)
      down = 0;
   return sw_scaled_up((up > down) ? up : down, mul, div);
}

int64_t map_sw_max_extent(int ds1_idx)
{
   const DS1_S *d = &glb_ds1[ds1_idx];
   int64_t best = 0, r, h;
   int mul = d->height_mul, div = d->height_div, i, o, p, f;

   if ((mul <= 0) || (div <= 0))
      return 0;

   /* DT1 blocks: drawn from the cell anchor up by zero_line (and roof_y for
      roofs) and down by the block's height, walls and shadows a tile lower;
      the reach is the larger of the parts above and below the anchor. The cache's height and the header's can differ for a
      block that failed to decode (placeholder at header size): take both. */
   for (i = 0; (d->block_table != NULL) && (i < d->bt_num); i++)
   {
      const BLOCK_TABLE_S *bt = d->block_table + i;
      const CACHED_TILE *ct = sw_block_tile(bt->dt1_idx, bt->block_idx);
      const BLOCK_S *hdr = sw_block_header(bt->dt1_idx, bt->block_idx);

      h = (ct != NULL) ? ct->height : 0;
      if ((hdr != NULL) && (-(int64_t) hdr->size_y > h))
         h = -(int64_t) hdr->size_y;
      /* top = -(zero_line + roof_y); walls and shadows sit a tile lower */
      r = sw_reach(-(int64_t) bt->zero_line - (int64_t) bt->roof_y, h, mul, div) +
          2 * (int64_t) d->tile_h;
      if (r > best)
         best = r;
   }

   /* Objects: every layer frame, from the object anchor by the COF and layer
      offsets and the frame's height (placeholders are 16 px). */
   for (o = 0; (d->obj != NULL) && (o < d->obj_num); o++)
   {
      COF_S *cof = sw_object_cof(d, o);

      if (cof == NULL)
         continue;
      for (p = 0; p < COMPOSIT_NB; p++)
      {
         const LAY_INF_S *lay = &cof->lay_inf[p];

         if ((lay->bmp == NULL) && (lay->cache == NULL))
            continue;
         for (f = 0; f < lay->bmp_num; f++)
         {
            h = 16;
            if ((lay->cache != NULL) && (lay->cache[f] != NULL) && (lay->cache[f]->height > h))
               h = lay->cache[f]->height;
            r = sw_reach((int64_t) cof->yoffset + (int64_t) lay->off_y, h, mul, div) + 8;
            if (r > best)
               best = r;
         }
      }
   }
   return best;
}

int64_t map_sw_band_margin(int ds1_idx)
{
   int64_t floor_px = (int64_t) MAP_SW_BAND_MARGIN_TILES / 2 * glb_ds1[ds1_idx].tile_h;
   int64_t m;

   if (s_band_margin >= 0)
      return s_band_margin;
   m = map_sw_max_extent(ds1_idx) + 2 * (int64_t) glb_ds1[ds1_idx].tile_h;
   return (m > floor_px) ? m : floor_px;
}

int map_sw_render_banded(int ds1_idx, const MAP_SW_CONTEXT *ctx, int32_t x0, int32_t y0,
                         int32_t w, int32_t h, int32_t band_h, int with_tags,
                         MAP_SW_BAND_FN fn, void *user)
{
   WIN_PREVIEW_S saved_view = glb_ds1edit.win_preview;
   int saved_w = glb_config.screen.width, saved_h = glb_config.screen.height;
   DS1_CANVAS cv, view;
   int64_t margin;
   int32_t y, rows, top_m, bot_m, i;
   int ok = 1;

   if ((ctx == NULL) || (fn == NULL) || (w <= 0) || (h <= 0) || (band_h <= 0))
      return 0;
   if (band_h > h)
      band_h = h;
   margin = map_sw_band_margin(ds1_idx);
   if ((margin < 0) || (margin > h))
      margin = (margin < 0) ? 0 : h;
   /* never allocate over the band budget: (band + both margins) rows, every plane */
   s_last_band_pixels = 0;
   if (((int64_t) band_h + 2 * margin > 0x7FFFFFFF) ||
       ((int64_t) band_h + 2 * margin) * w * canvas_plane_count(with_tags) >
          map_sw_band_budget_for(w, h, margin, with_tags))
      return 0;
   if (!canvas_create(&cv, w, (int32_t) (band_h + 2 * margin), with_tags))
      return 0;
   s_last_band_pixels = ((int64_t) band_h + 2 * margin) * w * canvas_plane_count(with_tags);
   if (s_env_blend_log[0])
   {
      canvas_blend_log_reset(&s_blend_log);
      s_blend_log.width = w;
      s_in_banded = 1;
   }
   for (y = 0; ok && (y < h); y += rows)
   {
      rows = (h - y < band_h) ? h - y : band_h;
      top_m = (y < margin) ? y : (int32_t) margin;
      bot_m = (h - y - rows < margin) ? h - y - rows : (int32_t) margin;
      /* the blend log keeps the band's own rows, in picture rows */
      s_blend_log.y_off = (int64_t) y - top_m;
      s_blend_log.keep_y0 = top_m;
      s_blend_log.keep_y1 = top_m + rows;
      glb_ds1edit.win_preview.x0 = x0;
      glb_ds1edit.win_preview.y0 = y0 + y - top_m;
      glb_ds1edit.win_preview.w = w;
      glb_ds1edit.win_preview.h = top_m + rows + bot_m;
      glb_config.screen.width = w;
      glb_config.screen.height = top_m + rows + bot_m;
      cv.h = top_m + rows + bot_m;             /* shorter at the picture's ends */
      map_sw_draw_view(&cv, ds1_idx, ctx, -1, -1);
      for (i = 0; i < s_text_count; i++)
         s_text[i].y -= top_m;                 /* band coordinates */
      canvas_init_view(&view, cv.pixels + (size_t) top_m * cv.stride,
                       (cv.tags != NULL) ? cv.tags + (size_t) top_m * cv.stride : NULL,
                       w, rows, cv.stride);
      if (cv.cover != NULL)
         canvas_attach_coverage(&view, cv.cover + (size_t) top_m * cv.stride,
                                cv.depth + (size_t) top_m * cv.stride);
      ok = fn(&view, y, user);
   }
   canvas_destroy(&cv);
   if (s_in_banded)
   {
      s_in_banded = 0;
      if (ok && !canvas_blend_log_write(&s_blend_log, s_env_blend_log))
         fprintf(stderr, "render: could not write the blend log %s\n", s_env_blend_log);
   }
   glb_ds1edit.win_preview = saved_view;
   glb_config.screen.width = saved_w;
   glb_config.screen.height = saved_h;
   return ok;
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
