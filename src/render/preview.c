/* Derived from win_ds1edit by Paul Siramy (originally wPreview.c).
 * See NOTICE at the repository root for attribution and license status. */

#include <math.h>
#include <limits.h>
#include <string.h>
#include "structs.h"
#include "render/gfx.h"
#include "misc.h"
#include "editor/objects.h"
#include "editor/paths.h"
#include "render/preview.h"
#include "core/dt1.h"
#include "core/palette.h"
#include "core/project.h"
#include <stdarg.h>
#include <stdlib.h>
#include "core/file_replace.h"
#include "render/bmp_stream.h"
#include "render/canvas.h"
#include "render/map_sw.h"
#include "render/present.h"
#include "render/render_select.h"

typedef struct
{
   double clear_ms_total;
   double palette_ms_total;
   double mouse_ms_total;
   double obj_anim_ms_total;
   double loop_1a_ms_total;
   double loop_1a_w_ms_total;
   double loop_1a_f_ms_total;
   double loop_1a_s_ms_total;
   double loop_1b_ms_total;
   double loop_2_ms_total;
   double loop_3_ms_total;
   double loop_3_w_ms_total;
   double loop_3_obj_ms_total;
   double loop_4_ms_total;
   double loop_5_ms_total;
   double loop_6_ms_total;
   double cursor_ms_total;
   double paths_ms_total;
   double obj_info_ms_total;
   double path_info_ms_total;
   double help_ms_total;
   double hud_ms_total;
   double present_ms_total;
   double reinit_ms_total;
   double total_ms_total;

   double clear_ms_max;
   double palette_ms_max;
   double mouse_ms_max;
   double obj_anim_ms_max;
   double loop_1a_ms_max;
   double loop_1a_w_ms_max;
   double loop_1a_f_ms_max;
   double loop_1a_s_ms_max;
   double loop_1b_ms_max;
   double loop_2_ms_max;
   double loop_3_ms_max;
   double loop_3_w_ms_max;
   double loop_3_obj_ms_max;
   double loop_4_ms_max;
   double loop_5_ms_max;
   double loop_6_ms_max;
   double cursor_ms_max;
   double paths_ms_max;
   double obj_info_ms_max;
   double path_info_ms_max;
   double help_ms_max;
   double hud_ms_max;
   double present_ms_max;
   double reinit_ms_max;
   double total_ms_max;

   int frames;
} RENDER_PERF_STATS_S;

static RENDER_PERF_STATS_S glb_render_perf_stats;

static double render_perf_now_ms(void)
{
   return al_get_time() * 1000.0;
}

static void render_perf_add(double *total, double *max, double dt_ms)
{
#ifdef DS1EDIT_PERF_LOG
   (*total) += dt_ms;
   if (dt_ms > *max)
      *max = dt_ms;
#else
   (void)total;
   (void)max;
   (void)dt_ms;
#endif
}

#ifdef DS1EDIT_PERF_LOG
static void render_perf_print_summary(void)
{
   double inv;

   if (glb_render_perf_stats.frames <= 0)
      return;

   inv = 1.0 / glb_render_perf_stats.frames;
   fprintf(stderr, "\n[render-perf] last %d frames\n", glb_render_perf_stats.frames);
   fprintf(stderr, "[render-perf] total:      avg %7.2f ms  max %7.2f ms\n",
           glb_render_perf_stats.total_ms_total * inv, glb_render_perf_stats.total_ms_max);
   fprintf(stderr, "[render-perf] clear:      avg %7.2f ms  max %7.2f ms\n",
           glb_render_perf_stats.clear_ms_total * inv, glb_render_perf_stats.clear_ms_max);
   fprintf(stderr, "[render-perf] palette:    avg %7.2f ms  max %7.2f ms\n",
           glb_render_perf_stats.palette_ms_total * inv, glb_render_perf_stats.palette_ms_max);
   fprintf(stderr, "[render-perf] mouse:      avg %7.2f ms  max %7.2f ms\n",
           glb_render_perf_stats.mouse_ms_total * inv, glb_render_perf_stats.mouse_ms_max);
   fprintf(stderr, "[render-perf] obj_anim:   avg %7.2f ms  max %7.2f ms\n",
           glb_render_perf_stats.obj_anim_ms_total * inv, glb_render_perf_stats.obj_anim_ms_max);
   fprintf(stderr, "[render-perf] loop1a:     avg %7.2f ms  max %7.2f ms\n",
           glb_render_perf_stats.loop_1a_ms_total * inv, glb_render_perf_stats.loop_1a_ms_max);
   fprintf(stderr, "[render-perf] loop1a_w:   avg %7.2f ms  max %7.2f ms\n",
           glb_render_perf_stats.loop_1a_w_ms_total * inv, glb_render_perf_stats.loop_1a_w_ms_max);
   fprintf(stderr, "[render-perf] loop1a_f:   avg %7.2f ms  max %7.2f ms\n",
           glb_render_perf_stats.loop_1a_f_ms_total * inv, glb_render_perf_stats.loop_1a_f_ms_max);
   fprintf(stderr, "[render-perf] loop1a_s:   avg %7.2f ms  max %7.2f ms\n",
           glb_render_perf_stats.loop_1a_s_ms_total * inv, glb_render_perf_stats.loop_1a_s_ms_max);
   fprintf(stderr, "[render-perf] loop1b:     avg %7.2f ms  max %7.2f ms\n",
           glb_render_perf_stats.loop_1b_ms_total * inv, glb_render_perf_stats.loop_1b_ms_max);
   fprintf(stderr, "[render-perf] loop2:      avg %7.2f ms  max %7.2f ms\n",
           glb_render_perf_stats.loop_2_ms_total * inv, glb_render_perf_stats.loop_2_ms_max);
   fprintf(stderr, "[render-perf] loop3:      avg %7.2f ms  max %7.2f ms\n",
           glb_render_perf_stats.loop_3_ms_total * inv, glb_render_perf_stats.loop_3_ms_max);
   fprintf(stderr, "[render-perf] loop3_w:    avg %7.2f ms  max %7.2f ms\n",
           glb_render_perf_stats.loop_3_w_ms_total * inv, glb_render_perf_stats.loop_3_w_ms_max);
   fprintf(stderr, "[render-perf] loop3_obj:  avg %7.2f ms  max %7.2f ms\n",
           glb_render_perf_stats.loop_3_obj_ms_total * inv, glb_render_perf_stats.loop_3_obj_ms_max);
   fprintf(stderr, "[render-perf] loop4:      avg %7.2f ms  max %7.2f ms\n",
           glb_render_perf_stats.loop_4_ms_total * inv, glb_render_perf_stats.loop_4_ms_max);
   fprintf(stderr, "[render-perf] loop5:      avg %7.2f ms  max %7.2f ms\n",
           glb_render_perf_stats.loop_5_ms_total * inv, glb_render_perf_stats.loop_5_ms_max);
   fprintf(stderr, "[render-perf] loop6:      avg %7.2f ms  max %7.2f ms\n",
           glb_render_perf_stats.loop_6_ms_total * inv, glb_render_perf_stats.loop_6_ms_max);
   fprintf(stderr, "[render-perf] cursor:     avg %7.2f ms  max %7.2f ms\n",
           glb_render_perf_stats.cursor_ms_total * inv, glb_render_perf_stats.cursor_ms_max);
   fprintf(stderr, "[render-perf] paths:      avg %7.2f ms  max %7.2f ms\n",
           glb_render_perf_stats.paths_ms_total * inv, glb_render_perf_stats.paths_ms_max);
   fprintf(stderr, "[render-perf] obj_info:   avg %7.2f ms  max %7.2f ms\n",
           glb_render_perf_stats.obj_info_ms_total * inv, glb_render_perf_stats.obj_info_ms_max);
   fprintf(stderr, "[render-perf] path_info:  avg %7.2f ms  max %7.2f ms\n",
           glb_render_perf_stats.path_info_ms_total * inv, glb_render_perf_stats.path_info_ms_max);
   fprintf(stderr, "[render-perf] help:       avg %7.2f ms  max %7.2f ms\n",
           glb_render_perf_stats.help_ms_total * inv, glb_render_perf_stats.help_ms_max);
   fprintf(stderr, "[render-perf] hud:        avg %7.2f ms  max %7.2f ms\n",
           glb_render_perf_stats.hud_ms_total * inv, glb_render_perf_stats.hud_ms_max);
   fprintf(stderr, "[render-perf] present:    avg %7.2f ms  max %7.2f ms\n",
           glb_render_perf_stats.present_ms_total * inv, glb_render_perf_stats.present_ms_max);
   fprintf(stderr, "[render-perf] reinit:     avg %7.2f ms  max %7.2f ms\n",
           glb_render_perf_stats.reinit_ms_total * inv, glb_render_perf_stats.reinit_ms_max);
   fflush(stderr);

   memset(&glb_render_perf_stats, 0, sizeof(glb_render_perf_stats));
}
#endif /* DS1EDIT_PERF_LOG */

// Palette state: tracks which palette is active to avoid redundant rebuilds.
// Initialized by wpreview_init_palette_state() before the render loop starts.
static int wpreview_old_pal = -1;

/* Software path timing of the last frame, for the --selftest report. */
double glb_sw_compose_ms = 0.0;
double glb_sw_upload_ms  = 0.0;

void wpreview_init_palette_state(int ds1_idx)
{
   if (glb_ds1edit.cmd_line.force_pal_num == -1)
   {
      wpreview_old_pal = palette_resolve_index(glb_ds1[ds1_idx].txt_act,
                                               glb_ds1[ds1_idx].act);
   }
   else
      wpreview_old_pal = glb_ds1edit.cmd_line.force_pal_num - 1;
}

/* Drawing a memory bitmap onto a video target sends Allegro down the software
   blitter, which locks the whole destination texture once per sprite. With a
   screenful of tiles that is a thousand-fold slowdown -- and the picture comes
   out perfectly correct, so the only symptom is a frame rate. This costs one
   flag test per draw, which is nothing next to what it catches, so it stays in
   release builds. Reported once; after that the flag just suppresses repeats. */
static void wpreview_warn_memory_bitmap(ALLEGRO_BITMAP *bmp)
{
   static int warned = 0;

   if (warned || bmp == NULL)
      return;
   if (!(al_get_bitmap_flags(bmp) & ALLEGRO_MEMORY_BITMAP))
      return;

   warned = 1;
   fprintf(stderr,
           "render: WARNING -- drawing a MEMORY bitmap into the map. Allegro "
           "locks the render target for every such sprite; expect a fraction "
           "of a frame per second. A sprite loaded before the display existed "
           "and never promoted is the usual cause.\n");
   fflush(stderr);
}

#ifdef DS1EDIT_PERF_LOG
static int _draw_call_count = 0;
static double _draw_call_total_ms = 0;
static double _draw_call_max_ms = 0;
static int _draw_call_mem_count = 0;

static void wpreview_draw_bitmap(ALLEGRO_BITMAP *bmp, int x, int y)
{
   double t0 = al_get_time();
   {
      int mul = 1, div = 1;
      if (glb_ds1edit.has_loaded_ds1)
      {
         mul = glb_ds1[glb_ds1edit.ds1_group_idx].height_mul;
         div = glb_ds1[glb_ds1edit.ds1_group_idx].height_div;
      }
      if (mul == 1 && div == 1)
         al_draw_bitmap(bmp, (float)x, (float)y, 0);
      else
      {
         float sw = (float)al_get_bitmap_width(bmp);
         float sh = (float)al_get_bitmap_height(bmp);
         al_draw_scaled_bitmap(bmp, a5_src_bias(sw, dw), a5_src_bias(sh, dh), sw, sh,
                               (float)x, (float)y,
                               sw * (float)mul / (float)div,
                               sh * (float)mul / (float)div, 0);
      }
   }
   {
      double dt = (al_get_time() - t0) * 1000.0;
      _draw_call_count++;
      _draw_call_total_ms += dt;
      if (dt > _draw_call_max_ms)
         _draw_call_max_ms = dt;
      if (bmp && (al_get_bitmap_flags(bmp) & ALLEGRO_MEMORY_BITMAP))
      {
         _draw_call_mem_count++;
         wpreview_warn_memory_bitmap(bmp);
      }
   }
}
#else
static void wpreview_draw_bitmap(ALLEGRO_BITMAP *bmp, int x, int y)
{
   /* All zoom levels use 1:1 bitmaps scaled by GPU */
   int mul = 1, div = 1;
   wpreview_warn_memory_bitmap(bmp);
   if (glb_ds1edit.has_loaded_ds1)
   {
      mul = glb_ds1[glb_ds1edit.ds1_group_idx].height_mul;
      div = glb_ds1[glb_ds1edit.ds1_group_idx].height_div;
   }
   if (mul == 1 && div == 1)
   {
      al_draw_bitmap(bmp, (float)x, (float)y, 0);
   }
   else
   {
      float sw = (float)al_get_bitmap_width(bmp);
      float sh = (float)al_get_bitmap_height(bmp);
      float dw = sw * (float)mul / (float)div;
      float dh = sh * (float)mul / (float)div;
      al_draw_scaled_bitmap(bmp, a5_src_bias(sw, dw), a5_src_bias(sh, dh), sw, sh,
                            (float)x, (float)y, dw, dh, 0);
   }
}
#endif /* DS1EDIT_PERF_LOG */

/* A 1:1 bitmap extent as drawn at the map's zoom, rounded up. The GPU path
   draws the 1:1 bitmaps scaled (wpreview_draw_bitmap); its off-view tests
   compared the unscaled size, so at 2:1 a sprite whose top half lies above the
   view was culled although its scaled lower half reaches into it (found by
   the Task 13 parity gate: missing floors along the top edge, windowed 2:1). */
static int wpreview_scaled_extent(int ds1_idx, int v)
{
   int mul = glb_ds1[ds1_idx].height_mul, div = glb_ds1[ds1_idx].height_div;

   if ((mul <= 0) || (div <= 0))
      return v;
   return (v * mul + div - 1) / div;
}

static void wpreview_draw_trans_bitmap(ALLEGRO_BITMAP *bmp, int x, int y, float alpha)
{
   int mul = 1, div = 1;
   if (glb_ds1edit.has_loaded_ds1)
   {
      mul = glb_ds1[glb_ds1edit.ds1_group_idx].height_mul;
      div = glb_ds1[glb_ds1edit.ds1_group_idx].height_div;
   }
   if (mul == 1 && div == 1)
   {
      al_draw_tinted_bitmap(bmp, a5_alpha_tint(alpha),
                            (float)x, (float)y, 0);
   }
   else
   {
      float sw = (float)al_get_bitmap_width(bmp);
      float sh = (float)al_get_bitmap_height(bmp);
      float dw = sw * (float)mul / (float)div;
      float dh = sh * (float)mul / (float)div;
      al_draw_tinted_scaled_bitmap(bmp, a5_alpha_tint(alpha),
                                   a5_src_bias(sw, dw), a5_src_bias(sh, dh), sw, sh, (float)x, (float)y, dw, dh, 0);
   }
}

static void wpreview_draw_blended_bitmap(ALLEGRO_BITMAP *bmp, int x, int y, int trans_b)
{
   switch (trans_b)
   {
   case 0:
      wpreview_draw_trans_bitmap(bmp, x, y, 0.25f);
      break;
   case 1:
      wpreview_draw_trans_bitmap(bmp, x, y, 0.50f);
      break;
   case 2:
      wpreview_draw_trans_bitmap(bmp, x, y, 0.75f);
      break;
   case 3:
      al_set_blender(ALLEGRO_ADD, ALLEGRO_ONE, ALLEGRO_ONE);
      wpreview_draw_bitmap(bmp, x, y);
      al_set_blender(ALLEGRO_ADD, ALLEGRO_ALPHA, ALLEGRO_INVERSE_ALPHA);
      break;
   case 4:
      al_set_blender(ALLEGRO_ADD, ALLEGRO_DEST_COLOR, ALLEGRO_ZERO);
      wpreview_draw_bitmap(bmp, x, y);
      al_set_blender(ALLEGRO_ADD, ALLEGRO_ALPHA, ALLEGRO_INVERSE_ALPHA);
      break;
   case 6:
      al_set_blender(ALLEGRO_ADD, ALLEGRO_ONE, ALLEGRO_INVERSE_SRC_COLOR);
      wpreview_draw_bitmap(bmp, x, y);
      al_set_blender(ALLEGRO_ADD, ALLEGRO_ALPHA, ALLEGRO_INVERSE_ALPHA);
      break;
   default:
      wpreview_draw_trans_bitmap(bmp, x, y, 0.50f);
      break;
   }
}

static void wpreview_draw_scaled_blended_bitmap(ALLEGRO_BITMAP *bmp, int x, int y,
                                                int div, int trans_b)
{
   float sw, sh, dw, dh;

   sw = (float)al_get_bitmap_width(bmp);
   sh = (float)al_get_bitmap_height(bmp);
   dw = sw / (float)div;
   dh = sh / (float)div;

   if (trans_b < 0)
   {
      al_draw_scaled_bitmap(bmp, a5_src_bias(sw, dw), a5_src_bias(sh, dh), sw, sh, (float)x, (float)y, dw, dh, 0);
      return;
   }

   switch (trans_b)
   {
   case 0:
      al_draw_tinted_scaled_bitmap(
          bmp, a5_alpha_tint(0.25f),
          a5_src_bias(sw, dw), a5_src_bias(sh, dh), sw, sh, (float)x, (float)y, dw, dh, 0);
      break;
   case 1:
      al_draw_tinted_scaled_bitmap(
          bmp, a5_alpha_tint(0.50f),
          a5_src_bias(sw, dw), a5_src_bias(sh, dh), sw, sh, (float)x, (float)y, dw, dh, 0);
      break;
   case 2:
      al_draw_tinted_scaled_bitmap(
          bmp, a5_alpha_tint(0.75f),
          a5_src_bias(sw, dw), a5_src_bias(sh, dh), sw, sh, (float)x, (float)y, dw, dh, 0);
      break;
   case 3:
      al_set_blender(ALLEGRO_ADD, ALLEGRO_ONE, ALLEGRO_ONE);
      al_draw_scaled_bitmap(bmp, a5_src_bias(sw, dw), a5_src_bias(sh, dh), sw, sh, (float)x, (float)y, dw, dh, 0);
      al_set_blender(ALLEGRO_ADD, ALLEGRO_ALPHA, ALLEGRO_INVERSE_ALPHA);
      break;
   case 4:
      al_set_blender(ALLEGRO_ADD, ALLEGRO_DEST_COLOR, ALLEGRO_ZERO);
      al_draw_scaled_bitmap(bmp, a5_src_bias(sw, dw), a5_src_bias(sh, dh), sw, sh, (float)x, (float)y, dw, dh, 0);
      al_set_blender(ALLEGRO_ADD, ALLEGRO_ALPHA, ALLEGRO_INVERSE_ALPHA);
      break;
   case 6:
      al_set_blender(ALLEGRO_ADD, ALLEGRO_ONE, ALLEGRO_INVERSE_SRC_COLOR);
      al_draw_scaled_bitmap(bmp, a5_src_bias(sw, dw), a5_src_bias(sh, dh), sw, sh, (float)x, (float)y, dw, dh, 0);
      al_set_blender(ALLEGRO_ADD, ALLEGRO_ALPHA, ALLEGRO_INVERSE_ALPHA);
      break;
   default:
      al_draw_tinted_scaled_bitmap(
          bmp, a5_alpha_tint(0.50f),
          a5_src_bias(sw, dw), a5_src_bias(sh, dh), sw, sh, (float)x, (float)y, dw, dh, 0);
      break;
   }
}

static void wpreview_blit_region(ALLEGRO_BITMAP *src,
                                 int sx, int sy, int dx, int dy, int w, int h)
{
   al_draw_bitmap_region(src, (float)sx, (float)sy, (float)w, (float)h,
                         (float)dx, (float)dy, 0);
}

static void wpreview_draw_line(int x1, int y1, int x2, int y2, int color)
{
   al_draw_line((float)x1 + 0.5f, (float)y1 + 0.5f,
                (float)x2 + 0.5f, (float)y2 + 0.5f,
                pal_color(color), 1.0f);
}

static void wpreview_draw_rect(int x1, int y1, int x2, int y2, int color)
{
   al_draw_rectangle((float)x1 + 0.5f, (float)y1 + 0.5f,
                     (float)x2 + 0.5f, (float)y2 + 0.5f,
                     pal_color(color), 1.0f);
}

static void wpreview_draw_rectfill(int x1, int y1, int x2, int y2, int color)
{
   al_draw_filled_rectangle((float)x1, (float)y1,
                            (float)x2 + 1.0f, (float)y2 + 1.0f,
                            pal_color(color));
}

#define wpreview_draw_hline(x1, y, x2, color) wpreview_draw_line((x1), (y), (x2), (y), (color))
#define wpreview_draw_vline(x, y1, y2, color) wpreview_draw_line((x), (y1), (x), (y2), (color))
#define wpreview_textprintf(x, y, color, ...) \
   al_draw_textf(a5_font, pal_color(color), (float)(x), (float)(y), 0, __VA_ARGS__)

#ifdef WIN32
#pragma warning(push)
#pragma warning(disable : 4244 4267)
#endif

// ==========================================================================
// draw a sprite with a tint
void wpreview_shape(ALLEGRO_BITMAP *tmp_bmp, int x0, int y0, int ds1_idx,
                    COL_E col_idx)
{
   wpreview_draw_trans_bitmap(tmp_bmp, x0, y0, a5_trans_alpha);
}

// ==========================================================================
// draw a gouraud floor sprite
// ==========================================================================
// Draw a bitmap with per-corner brightness interpolated across it.
//
// The Allegro 5 replacement for Allegro 4's draw_gouraud_sprite: a textured
// quad whose four vertices carry the corner intensities as greyscale colours.
// al_draw_prim multiplies texture by vertex colour, and the GPU interpolates
// between them, so the gradient is per-pixel rather than per-tile.
//
// Corner order matches the callers: c1 top-left, c2 top-right, c3
// bottom-right, c4 bottom-left.
static void wpreview_draw_gouraud_bitmap(ALLEGRO_BITMAP *bmp, int x, int y,
                                         int c1, int c2, int c3, int c4)
{
   ALLEGRO_VERTEX v[4];
   float sw, sh, dw, dh;
   int   mul = 1, div = 1;

   if (bmp == NULL)
      return;

   /* Same height scaling wpreview_draw_bitmap applies. */
   if (glb_ds1edit.has_loaded_ds1)
   {
      mul = glb_ds1[glb_ds1edit.ds1_group_idx].height_mul;
      div = glb_ds1[glb_ds1edit.ds1_group_idx].height_div;
   }

   sw = (float) al_get_bitmap_width(bmp);
   sh = (float) al_get_bitmap_height(bmp);
   if (sw <= 0.0f || sh <= 0.0f)
      return;

   dw = sw * (float) mul / (float) div;
   dh = sh * (float) mul / (float) div;

   /* Texture coordinates are in pixels, not normalised. */
   v[0].x = (float) x;      v[0].y = (float) y;      v[0].z = 0;
   v[0].u = 0;              v[0].v = 0;
   v[0].color = al_map_rgb(c1, c1, c1);

   v[1].x = (float) x + dw; v[1].y = (float) y;      v[1].z = 0;
   v[1].u = sw;             v[1].v = 0;
   v[1].color = al_map_rgb(c2, c2, c2);

   v[2].x = (float) x + dw; v[2].y = (float) y + dh; v[2].z = 0;
   v[2].u = sw;             v[2].v = sh;
   v[2].color = al_map_rgb(c3, c3, c3);

   v[3].x = (float) x;      v[3].y = (float) y + dh; v[3].z = 0;
   v[3].u = 0;              v[3].v = sh;
   v[3].color = al_map_rgb(c4, c4, c4);

   al_draw_prim(v, NULL, bmp, 0, 4, ALLEGRO_PRIM_TRIANGLE_FAN);
}

void wpreview_gouraud_f(ALLEGRO_BITMAP *tmp_bmp, int x0, int y0, int ds1_idx,
                        int c1, int c2, int c3, int c4)
{
   (void) ds1_idx;

   /* Fully dark on every corner: nothing to draw, and skipping is what keeps
      light mode cheap out at the edges of the map. */
   if (c1 <= 7 && c2 <= 7 && c3 <= 7 && c4 <= 7)
      return;

   /* Fully lit on every corner: the common case inside the plateau radius,
      and an ordinary blit is cheaper than a textured quad. */
   if (c1 >= 248 && c2 >= 248 && c3 >= 248 && c4 >= 248)
   {
      wpreview_draw_bitmap(tmp_bmp, x0, y0);
      return;
   }

   wpreview_draw_gouraud_bitmap(tmp_bmp, x0, y0, c1, c2, c3, c4);
}

// ==========================================================================
// draw a gouraud wall sprite
void wpreview_gouraud_w(ALLEGRO_BITMAP *tmp_bmp, int x0, int y0, int ds1_idx,
                        int c1, int c2, int c3, int c4)
{
   (void) ds1_idx;

   /* Walls have no dark skip: a wall silhouetted against a lit floor still
      needs drawing, which is why this differs from the floor path. */
   if (c1 >= 248 && c2 >= 248 && c3 >= 248 && c4 >= 248)
   {
      wpreview_draw_bitmap(tmp_bmp, x0, y0);
      return;
   }

   wpreview_draw_gouraud_bitmap(tmp_bmp, x0, y0, c1, c2, c3, c4);
}

// ==========================================================================
// helper of qsort, for tile drawing priority
int qsort_helper_order_data(const void *e1, const void *e2)
{
   ORDER_DATA_S *o1, *o2;

   o1 = (ORDER_DATA_S *)e1;
   o2 = (ORDER_DATA_S *)e2;

   // damn microsoft vc6 implementation of qsort() #=?*@!!
   if (o1->height == o2->height)
      return o1->idx - o2->idx; // else it reverse the original order !

   return o1->height - o2->height;
}

// ==========================================================================
// draw shadow layer
void wpreview_draw_s(int ds1_idx, int x, int y, int mx, int my, int z,
                     int selected)
{
   BLOCK_TABLE_S *bt_ptr;
   ALLEGRO_BITMAP *tmp_bmp;
   CELL_S_S *s_ptr;
   int n, t, bt_idx, dt1_idx, block_idx, y1, color;
   int ux1, ux2, ux3, ux4, uy1, uy2, uy3;

   t = (y * glb_ds1[ds1_idx].shadow_line) + (x * glb_ds1[ds1_idx].shadow_num);
   s_ptr = glb_ds1[ds1_idx].shadow_buff + t;

   for (n = 0; n < glb_ds1[ds1_idx].shadow_num; n++)
   {
      color = -1;
      if (glb_ds1[ds1_idx].shadow_layer_mask[n] == 0)
         continue;

      if (IS_HIDE(s_ptr[n].flags))
         continue;

      bt_idx = s_ptr[n].bt_idx; // index in block table

      if (s_ptr[n].prop4 & 0x80) // binary : 1000-0000
         bt_idx = -1;            // consider that tile as "unknown"

      if (bt_idx == -1)
      {
         /* Skip drawing unknown/hidden shadow tiles when F9 is off */
         if (!glb_ds1[ds1_idx].special_layer_mask)
            continue;

         ux1 = mx - glb_ds1edit.win_preview.x0;
         ux2 = ux1 + glb_ds1[ds1_idx].tile_w / 2 - 1;
         ux3 = ux1 + glb_ds1[ds1_idx].tile_w / 2;
         ux4 = ux1 + glb_ds1[ds1_idx].tile_w - 1;

         uy1 = my - glb_ds1edit.win_preview.y0;
         uy2 = uy1 + glb_ds1[ds1_idx].tile_h / 2 - 1;
         uy3 = uy1 + glb_ds1[ds1_idx].tile_h - 2;

         wpreview_draw_line(ux1, uy2, ux2, uy1, 168);
         wpreview_draw_line(ux3, uy1, ux4, uy2, 168);
         wpreview_draw_line(ux3, uy3, ux4, uy2, 168);
         wpreview_draw_line(ux1, uy2, ux2, uy3, 168);

         if (glb_ds1[ds1_idx].cur_zoom == ZM_11)
         {
            wpreview_textprintf(ux1 + 8, uy2 - 2, 0,
                                "%u %u %u %u",
                                s_ptr[n].prop1,
                                s_ptr[n].prop2,
                                s_ptr[n].prop3,
                                s_ptr[n].prop4);
            wpreview_textprintf(ux1 + 7, uy2 - 3, 255,
                                "%u %u %u %u",
                                s_ptr[n].prop1,
                                s_ptr[n].prop2,
                                s_ptr[n].prop3,
                                s_ptr[n].prop4);
         }
      }
      if (bt_idx <= 0)
         continue;

      bt_ptr = glb_ds1[ds1_idx].block_table + bt_idx; // pointer in block table

      if (bt_ptr->type != BT_SHADOW)
         continue; // only shadows

      dt1_idx = bt_ptr->dt1_idx;
      block_idx = bt_ptr->block_idx;

      tmp_bmp = *(glb_dt1[dt1_idx].block_zoom[z] + block_idx);

      if (tmp_bmp == NULL)
         continue;

      y1 = my - glb_ds1edit.win_preview.y0 -
           bt_ptr->zero_line * glb_ds1[ds1_idx].height_mul / glb_ds1[ds1_idx].height_div;
      y1 += glb_ds1[ds1_idx].tile_h; // shadow, like walls, are lower than floors
                                     //    (and than roofs) by 80 pixels

      if ((y1 + wpreview_scaled_extent(ds1_idx, al_get_bitmap_height(tmp_bmp))) < 0)
         continue;
      if (y1 >= glb_ds1edit.win_preview.h)
         continue;

      if (selected)
      {
         if (IS_COPY_INFO(s_ptr[n].flags))
         {
            color = COL_PASTE_OK;
            if (IS_COPY_STATE(s_ptr[n].flags))
               color = COL_PASTE_KO;
         }
         else if (IS_TMP_SELECT(s_ptr[n].flags))
            color = COL_TMPSEL_M;
         else if (IS_SELECTED(s_ptr[n].flags))
            color = COL_FLOOR_M;
         else
            color = COL_MOUSE;
      }
      else
      {
         if (IS_COPY_INFO(s_ptr[n].flags))
         {
            color = COL_PASTE_OK;
            if (IS_COPY_STATE(s_ptr[n].flags))
               color = COL_PASTE_KO;
         }
         else if (IS_TMP_SELECT(s_ptr[n].flags))
            color = COL_TMPSEL;
         else if (IS_SELECTED(s_ptr[n].flags))
            color = COL_FLOOR;
      }
      if ((color != -1) && (glb_ds1edit.mode != MOD_L))
      {
         wpreview_shape(tmp_bmp,
                        mx - glb_ds1edit.win_preview.x0, y1,
                        ds1_idx, color);
      }
      else
      {
         switch (glb_ds1[ds1_idx].shadow_layer_mask[0])
         {
         case 0: // nothing to draw
            break;

         case 1: // normal sprite
            wpreview_draw_bitmap(tmp_bmp,
                                 mx - glb_ds1edit.win_preview.x0, y1);
            break;

         case 2: // only 1 color, full white sprite
            wpreview_shape(tmp_bmp,
                           mx - glb_ds1edit.win_preview.x0, y1,
                           ds1_idx, COL_SHADOW);
            break;

         case 3: // transparent (CM_TRANS = 50% blend)
            a5_trans_alpha = 0.50f;
            wpreview_draw_trans_bitmap(
                tmp_bmp,
                mx - glb_ds1edit.win_preview.x0,
                y1,
                a5_trans_alpha);
            break;
         }
      }
   }
}

// ==========================================================================
// prepare animated floor for a frame to draw
void wpreview_reiinit_animated_floor(int ds1_idx)
{
   BLOCK_TABLE_S *bt_ptr;
   int i;

   bt_ptr = glb_ds1[ds1_idx].block_table;
   for (i = 0; i < glb_ds1[ds1_idx].bt_num; i++)
   {
      if (bt_ptr->type == BT_ANIMATED)
         bt_ptr->updated = FALSE;
      bt_ptr++;
   }
}

// ==========================================================================
// draw floor layer
void wpreview_draw_f(int ds1_idx, int x, int y, int mx, int my, int z, int selected)
{
   BLOCK_TABLE_S *bt_ptr;
   ALLEGRO_BITMAP *tmp_bmp;
   CELL_F_S *f_ptr;
   int n, t, bt_idx, dt1_idx, block_idx, y1, color;
   ORDER_DATA_S order_data[4];
   int dist, c1, c2, c3, c4;
   int ux1, ux2, ux3, ux4, uy1, uy2, uy3;

   t = (y * glb_ds1[ds1_idx].floor_line) + (x * glb_ds1[ds1_idx].floor_num);
   f_ptr = glb_ds1[ds1_idx].floor_buff + t;

   // search the order in which to draw the 4 floor layers of this tile
   for (n = 0; n < glb_ds1[ds1_idx].floor_num; n++)
   {
      order_data[n].idx = n;
      order_data[n].height = f_ptr[n].prop1;
   }
   wpreview_sort_order_data(order_data, glb_ds1[ds1_idx].floor_num);

   for (n = 0; n < glb_ds1[ds1_idx].floor_num; n++)
   {
      color = -1;
      if (glb_ds1[ds1_idx].floor_layer_mask[order_data[n].idx] == 0)
         continue;

      if (IS_HIDE(f_ptr[order_data[n].idx].flags))
         continue;

      bt_idx = f_ptr[order_data[n].idx].bt_idx; // index in block table

      if (bt_idx == 0) // no tiles here
         continue;

      if (f_ptr[order_data[n].idx].prop4 & 0x80) // binary : 1000-0000
         bt_idx = -1;                            // consider that tile as "unknown"

      if (bt_idx == -1)
      {
         /* Skip drawing unknown/hidden floor tiles when F9 is off */
         if (!glb_ds1[ds1_idx].special_layer_mask)
            continue;

         ux1 = mx - glb_ds1edit.win_preview.x0;
         ux2 = ux1 + glb_ds1[ds1_idx].tile_w / 2 - 1;
         ux3 = ux1 + glb_ds1[ds1_idx].tile_w / 2;
         ux4 = ux1 + glb_ds1[ds1_idx].tile_w - 1;

         uy1 = my - glb_ds1edit.win_preview.y0;
         uy2 = uy1 + glb_ds1[ds1_idx].tile_h / 2 - 1;
         uy3 = uy1 + glb_ds1[ds1_idx].tile_h - 2;

         wpreview_draw_line(ux1, uy2, ux2, uy1, 168);
         wpreview_draw_line(ux3, uy1, ux4, uy2, 168);
         wpreview_draw_line(ux3, uy3, ux4, uy2, 168);
         wpreview_draw_line(ux1, uy2, ux2, uy3, 168);

         if (glb_ds1[ds1_idx].cur_zoom == ZM_11)
         {
            wpreview_textprintf(ux1 + 8, uy2 - 2, 0,
                                "%u %u %u %u",
                                f_ptr[order_data[n].idx].prop1,
                                f_ptr[order_data[n].idx].prop2,
                                f_ptr[order_data[n].idx].prop3,
                                f_ptr[order_data[n].idx].prop4);
            wpreview_textprintf(ux1 + 7, uy2 - 3, 255,
                                "%u %u %u %u",
                                f_ptr[order_data[n].idx].prop1,
                                f_ptr[order_data[n].idx].prop2,
                                f_ptr[order_data[n].idx].prop3,
                                f_ptr[order_data[n].idx].prop4);
         }
      }
      if (bt_idx <= 0)
         continue;

      bt_ptr = glb_ds1[ds1_idx].block_table + bt_idx; // pointer in block table

      if ((bt_ptr->type != BT_STATIC) && (bt_ptr->type != BT_ANIMATED))
         continue; // only floors

      if (bt_ptr->type == BT_ANIMATED)
      {
         // find the frame of an animated floor to draw
         if (bt_ptr->updated == FALSE)
         {
            bt_ptr->curr_frame =
                (glb_ds1[ds1_idx].cur_anim_floor_frame / 5) % (bt_ptr->rarity + 1);
            bt_ptr->updated = TRUE;
         }
         bt_ptr += bt_ptr->curr_frame - bt_ptr->rarity;
      }

      dt1_idx = bt_ptr->dt1_idx;
      block_idx = bt_ptr->block_idx;

      tmp_bmp = *(glb_dt1[dt1_idx].block_zoom[z] + block_idx);

      if (tmp_bmp == NULL)
         continue;

      y1 = my - glb_ds1edit.win_preview.y0 -
           bt_ptr->zero_line * glb_ds1[ds1_idx].height_mul / glb_ds1[ds1_idx].height_div;
      if ((y1 + wpreview_scaled_extent(ds1_idx, al_get_bitmap_height(tmp_bmp))) < 0)
         continue;
      if (y1 >= glb_ds1edit.win_preview.h)
         continue;

      if (glb_ds1edit.mode == MOD_L)
      {
         // c1
         dist = wpreview_light_dist(
             mx,
             my,
             glb_ds1edit.win_preview.x0 + a5_mouse_x,
             glb_ds1edit.win_preview.y0 + a5_mouse_y);
         if (dist < 200)
            c1 = 255;
         else if (dist > 500)
            c1 = 0;
         else
            c1 = 255 - ((dist - 200) * 255 / (500 - 200));

         // c2
         dist = wpreview_light_dist(
             mx + al_get_bitmap_width(tmp_bmp),
             my,
             glb_ds1edit.win_preview.x0 + a5_mouse_x,
             glb_ds1edit.win_preview.y0 + a5_mouse_y);
         if (dist < 200)
            c2 = 255;
         else if (dist > 500)
            c2 = 0;
         else
            c2 = 255 - ((dist - 200) * 255 / (500 - 200));

         // c3
         dist = wpreview_light_dist(
             mx + al_get_bitmap_width(tmp_bmp),
             my + glb_ds1[ds1_idx].tile_h,
             glb_ds1edit.win_preview.x0 + a5_mouse_x,
             glb_ds1edit.win_preview.y0 + a5_mouse_y);
         if (dist < 200)
            c3 = 255;
         else if (dist > 500)
            c3 = 0;
         else
            c3 = 255 - ((dist - 200) * 255 / (500 - 200));

         // c4
         dist = wpreview_light_dist(
             mx,
             my + glb_ds1[ds1_idx].tile_h,
             glb_ds1edit.win_preview.x0 + a5_mouse_x,
             glb_ds1edit.win_preview.y0 + a5_mouse_y);
         if (dist < 200)
            c4 = 255;
         else if (dist > 500)
            c4 = 0;
         else
            c4 = 255 - ((dist - 200) * 255 / (500 - 200));

         // draw it
         wpreview_gouraud_f(tmp_bmp,
                            mx - glb_ds1edit.win_preview.x0, y1,
                            ds1_idx,
                            c1, c2, c3, c4);
      }
      else
      {
         if (selected)
         {
            if (IS_COPY_INFO(f_ptr[order_data[n].idx].flags))
            {
               color = COL_PASTE_OK;
               if (IS_COPY_STATE(f_ptr[order_data[n].idx].flags))
                  color = COL_PASTE_KO;
            }
            else if (IS_TMP_SELECT(f_ptr[order_data[n].idx].flags))
               color = COL_TMPSEL_M;
            else if (IS_SELECTED(f_ptr[order_data[n].idx].flags))
               color = COL_FLOOR_M;
            else
               color = COL_MOUSE;
         }
         else
         {
            if (IS_COPY_INFO(f_ptr[order_data[n].idx].flags))
            {
               color = COL_PASTE_OK;
               if (IS_COPY_STATE(f_ptr[order_data[n].idx].flags))
                  color = COL_PASTE_KO;
            }
            else if (IS_TMP_SELECT(f_ptr[order_data[n].idx].flags))
               color = COL_TMPSEL;
            else if (IS_SELECTED(f_ptr[order_data[n].idx].flags))
               color = COL_FLOOR;
         }

         if (color != -1)
         {
            wpreview_shape(tmp_bmp,
                           mx - glb_ds1edit.win_preview.x0, y1,
                           ds1_idx, color);
         }
         else
         {
            wpreview_draw_bitmap(tmp_bmp,
                                 mx - glb_ds1edit.win_preview.x0, y1);
         }
      }
   }
}

// ==========================================================================
// draw wall layer
void wpreview_draw_w(int ds1_idx, int x, int y, int mx, int my, int z,
                     int selected, int upper)
{
   BLOCK_TABLE_S *bt_ptr;
   ALLEGRO_BITMAP *tmp_bmp;
   CELL_W_S *w_ptr;
   int n, t, bt_idx, dt1_idx, block_idx, y1;
   int o, color;
   ORDER_DATA_S order_data[4];
   int dist, c1 = 0, c2 = 0;
   int ux1, ux2, ux3, ux4, uy1, uy2, uy3;

   t = (y * glb_ds1[ds1_idx].wall_line) + (x * glb_ds1[ds1_idx].wall_num);
   w_ptr = glb_ds1[ds1_idx].wall_buff + t;

   for (n = 0; n < glb_ds1[ds1_idx].wall_num; n++)
   {
      order_data[n].idx = n;
      order_data[n].height = w_ptr[n].prop1;
      if (w_ptr[n].orientation == 10)
         order_data[n].height = 255;
   }
   wpreview_sort_order_data(order_data, glb_ds1[ds1_idx].wall_num);

   for (n = 0; n < glb_ds1[ds1_idx].wall_num; n++)
   {
      color = -1;
      if (glb_ds1[ds1_idx].wall_layer_mask[order_data[n].idx] == 0)
         continue;

      if (IS_HIDE(w_ptr[order_data[n].idx].flags))
         continue;

      // draw only lower or upper wall, according to 'upper' param
      o = w_ptr[order_data[n].idx].orientation;
      if ((upper == TRUE) && (o >= 15))
         continue;
      if ((upper == FALSE) && (o <= 15))
         continue;

      bt_idx = w_ptr[order_data[n].idx].bt_idx; // index in block table

      if (bt_idx == 0) // no tiles here
         continue;

      if ((o == 10) || (o == 11))
      {
         if (glb_ds1[ds1_idx].special_layer_mask)
            continue; /* draw later in Pass 6 as special tiles */
         else
            continue; /* hidden — F9 toggled off */
      }

      if (w_ptr[order_data[n].idx].prop4 & 0x80) // binary : 1000-0000
      {
         // hidden
         if ((o != 10) && (o != 11))
            bt_idx = -1; // a hidden floor --> "unknown"
      }

      if (bt_idx == -1)
      {
         /* Skip drawing unknown/hidden wall tiles when F9 is off */
         if (!glb_ds1[ds1_idx].special_layer_mask)
            continue;

         ux1 = mx - glb_ds1edit.win_preview.x0;
         ux2 = ux1 + glb_ds1[ds1_idx].tile_w / 2 - 1;
         ux3 = ux1 + glb_ds1[ds1_idx].tile_w / 2;
         ux4 = ux1 + glb_ds1[ds1_idx].tile_w - 1;

         uy1 = my - glb_ds1edit.win_preview.y0;
         uy2 = uy1 + glb_ds1[ds1_idx].tile_h / 2 - 1;
         uy3 = uy1 + glb_ds1[ds1_idx].tile_h - 2;

         wpreview_draw_line(ux1, uy2, ux2, uy1, 168);
         wpreview_draw_line(ux3, uy1, ux4, uy2, 168);
         wpreview_draw_line(ux3, uy3, ux4, uy2, 168);
         wpreview_draw_line(ux1, uy2, ux2, uy3, 168);

         if (glb_ds1[ds1_idx].cur_zoom == ZM_11)
         {
            wpreview_textprintf(ux1 + 8, uy2 - 2, 0,
                                "(%u) %u %u %u %u",
                                w_ptr[order_data[n].idx].orientation,
                                w_ptr[order_data[n].idx].prop1,
                                w_ptr[order_data[n].idx].prop2,
                                w_ptr[order_data[n].idx].prop3,
                                w_ptr[order_data[n].idx].prop4);
            wpreview_textprintf(ux1 + 7, uy2 - 3, 255,
                                "(%u) %u %u %u %u",
                                w_ptr[order_data[n].idx].orientation,
                                w_ptr[order_data[n].idx].prop1,
                                w_ptr[order_data[n].idx].prop2,
                                w_ptr[order_data[n].idx].prop3,
                                w_ptr[order_data[n].idx].prop4);
         }
         continue;
      }

      bt_ptr = glb_ds1[ds1_idx].block_table + bt_idx; // pointer in block table
      if ((bt_ptr->type != BT_WALL_UP) &&
          (bt_ptr->type != BT_WALL_DOWN) &&
          (bt_ptr->type != BT_SPECIAL))
      {
         // only walls or special tiles, but no roof
         continue;
      }

      dt1_idx = bt_ptr->dt1_idx;
      block_idx = bt_ptr->block_idx;

      tmp_bmp = *(glb_dt1[dt1_idx].block_zoom[z] + block_idx);

      if (tmp_bmp == NULL)
         continue;

      y1 = my - glb_ds1edit.win_preview.y0 -
           bt_ptr->zero_line * glb_ds1[ds1_idx].height_mul / glb_ds1[ds1_idx].height_div;
      y1 += glb_ds1[ds1_idx].tile_h; // walls are lower than floors (and than roofs) by 80 pixels
      if ((y1 + wpreview_scaled_extent(ds1_idx, al_get_bitmap_height(tmp_bmp))) < 0)
         continue;
      if (y1 >= glb_ds1edit.win_preview.h)
         continue;

      if (glb_ds1edit.mode == MOD_L)
      {
         // c1
         dist = wpreview_light_dist(
             mx,
             my + (glb_ds1[ds1_idx].tile_h / 2),
             glb_ds1edit.win_preview.x0 + a5_mouse_x,
             glb_ds1edit.win_preview.y0 + a5_mouse_y);
         if (dist < 200)
            c1 = 255;
         else if (dist > 500)
            c1 = 0;
         else
            c1 = 255 - ((dist - 200) * 255 / (500 - 200));

         // c2
         dist = wpreview_light_dist(
             mx + al_get_bitmap_width(tmp_bmp),
             my + (glb_ds1[ds1_idx].tile_h / 2),
             glb_ds1edit.win_preview.x0 + a5_mouse_x,
             glb_ds1edit.win_preview.y0 + a5_mouse_y);
         if (dist < 200)
            c2 = 255;
         else if (dist > 500)
            c2 = 0;
         else
            c2 = 255 - ((dist - 200) * 255 / (500 - 200));

         // draw it
         wpreview_gouraud_w(tmp_bmp,
                            mx - glb_ds1edit.win_preview.x0, y1,
                            ds1_idx,
                            c1, c2, c2, c1);
      }
      else
      {
         if (selected)
         {
            if (IS_COPY_INFO(w_ptr[order_data[n].idx].flags))
            {
               color = COL_PASTE_OK;
               if (IS_COPY_STATE(w_ptr[order_data[n].idx].flags))
                  color = COL_PASTE_KO;
            }
            else if (IS_TMP_SELECT(w_ptr[order_data[n].idx].flags))
               color = COL_TMPSEL_M;
            else if (IS_SELECTED(w_ptr[order_data[n].idx].flags))
               color = COL_WALL_M;
            else
               color = COL_MOUSE;
         }
         else
         {
            if (IS_COPY_INFO(w_ptr[order_data[n].idx].flags))
            {
               color = COL_PASTE_OK;
               if (IS_COPY_STATE(w_ptr[order_data[n].idx].flags))
                  color = COL_PASTE_KO;
            }
            else if (IS_TMP_SELECT(w_ptr[order_data[n].idx].flags))
               color = COL_TMPSEL;
            else if (IS_SELECTED(w_ptr[order_data[n].idx].flags))
               color = COL_WALL;
         }
         if (color != -1)
            wpreview_shape(tmp_bmp,
                           mx - glb_ds1edit.win_preview.x0, y1,
                           ds1_idx, color);
         else
            wpreview_draw_bitmap(tmp_bmp,
                                 mx - glb_ds1edit.win_preview.x0, y1);
      }

      // // upper-left corner
      if (bt_ptr->orientation == 3)
      {
         if (bt_ptr->corner_pair_idx >= 0)
         {
            bt_ptr = glb_ds1[ds1_idx].block_table + bt_ptr->corner_pair_idx;
            dt1_idx = bt_ptr->dt1_idx;
            block_idx = bt_ptr->block_idx;
            tmp_bmp = *(glb_dt1[dt1_idx].block_zoom[z] + block_idx);

            if (tmp_bmp == NULL)
               continue;

            y1 = my - glb_ds1edit.win_preview.y0 -
                 bt_ptr->zero_line * glb_ds1[ds1_idx].height_mul / glb_ds1[ds1_idx].height_div;
            y1 += glb_ds1[ds1_idx].tile_h; // walls are lower than floors (and than roofs) by 80 pixels
            if ((y1 + wpreview_scaled_extent(ds1_idx, al_get_bitmap_height(tmp_bmp))) < 0)
               continue;
            if (y1 >= glb_ds1edit.win_preview.h)
               continue;

            if (glb_ds1edit.mode == MOD_L)
            {
               wpreview_gouraud_w(tmp_bmp,
                                  mx - glb_ds1edit.win_preview.x0, y1,
                                  ds1_idx,
                                  c1, c2, c2, c1);
            }
            else
            {
               if (color != -1)
                  wpreview_shape(tmp_bmp,
                                 mx - glb_ds1edit.win_preview.x0, y1,
                                 ds1_idx, color);
               else
                  wpreview_draw_bitmap(tmp_bmp,
                                       mx - glb_ds1edit.win_preview.x0, y1);
            }
         }
      }
   }
}

// ==========================================================================
// draw roof layer
void wpreview_draw_r(int ds1_idx, int x, int y, int mx, int my, int z,
                     int selected)
{
   BLOCK_TABLE_S *bt_ptr;
   ALLEGRO_BITMAP *tmp_bmp;
   CELL_W_S *r_ptr;
   int n, t, bt_idx, dt1_idx, block_idx, y1, color;
   ORDER_DATA_S order_data[4];

   t = (y * glb_ds1[ds1_idx].wall_line) + (x * glb_ds1[ds1_idx].wall_num);
   r_ptr = glb_ds1[ds1_idx].wall_buff + t;

   for (n = 0; n < glb_ds1[ds1_idx].wall_num; n++)
   {
      order_data[n].idx = n;
      order_data[n].height = r_ptr[n].prop1;
   }
   wpreview_sort_order_data(order_data, glb_ds1[ds1_idx].wall_num);

   for (n = 0; n < glb_ds1[ds1_idx].wall_num; n++)
   {
      color = -1;
      if (glb_ds1[ds1_idx].wall_layer_mask[order_data[n].idx] == 0)
         continue;

      if (IS_HIDE(r_ptr[order_data[n].idx].flags))
         continue;

      bt_idx = r_ptr[order_data[n].idx].bt_idx; // index in block table

      if (bt_idx <= 0) // no tiles here
         continue;

      if (r_ptr[order_data[n].idx].prop4 & 0x80) // binary : 1000-0000
         bt_idx = -1;                            // consider this tile as "unknown"

      if (bt_idx <= 0)
         continue;

      bt_ptr = glb_ds1[ds1_idx].block_table + bt_idx; // pointer in block table

      if (bt_ptr->type != BT_ROOF)
         continue; // only roof

      dt1_idx = bt_ptr->dt1_idx;
      block_idx = bt_ptr->block_idx;

      tmp_bmp = *(glb_dt1[dt1_idx].block_zoom[z] + block_idx);

      if (tmp_bmp == NULL)
         continue;

      y1 = my - glb_ds1edit.win_preview.y0 -
           bt_ptr->zero_line * glb_ds1[ds1_idx].height_mul / glb_ds1[ds1_idx].height_div;

      // roof height
      y1 -= bt_ptr->roof_y * glb_ds1[ds1_idx].height_mul / glb_ds1[ds1_idx].height_div;

      if ((y1 + wpreview_scaled_extent(ds1_idx, al_get_bitmap_height(tmp_bmp))) < 0)
         continue;
      if (y1 >= glb_ds1edit.win_preview.h)
         continue;

      if (glb_ds1edit.mode == MOD_L)
      {
         // draw it
         wpreview_draw_trans_bitmap(
             tmp_bmp,
             mx - glb_ds1edit.win_preview.x0,
             y1,
             a5_trans_alpha);
      }
      else
      {
         if (selected)
         {
            if (IS_COPY_INFO(r_ptr[order_data[n].idx].flags))
            {
               color = COL_PASTE_OK;
               if (IS_COPY_STATE(r_ptr[order_data[n].idx].flags))
                  color = COL_PASTE_KO;
            }
            else if (IS_TMP_SELECT(r_ptr[order_data[n].idx].flags))
               color = COL_TMPSEL_M;
            else if (IS_SELECTED(r_ptr[order_data[n].idx].flags))
               color = COL_WALL_M;
            else
               color = COL_MOUSE;
         }
         else
         {
            if (IS_COPY_INFO(r_ptr[order_data[n].idx].flags))
            {
               color = COL_PASTE_OK;
               if (IS_COPY_STATE(r_ptr[order_data[n].idx].flags))
                  color = COL_PASTE_KO;
            }
            else if (IS_TMP_SELECT(r_ptr[order_data[n].idx].flags))
               color = COL_TMPSEL;
            else if (IS_SELECTED(r_ptr[order_data[n].idx].flags))
               color = COL_WALL;
         }
         if (color != -1)
            wpreview_shape(tmp_bmp,
                           mx - glb_ds1edit.win_preview.x0, y1,
                           ds1_idx, color);
         else
            wpreview_draw_bitmap(tmp_bmp,
                                 mx - glb_ds1edit.win_preview.x0, y1);
      }
   }
}

// ==========================================================================
// draw special tiles
void wpreview_draw_sp(int ds1_idx, int x, int y, int mx, int my, int z,
                      int selected)
{
   BLOCK_TABLE_S *bt_ptr;
   ALLEGRO_BITMAP *tmp_bmp;
   CELL_W_S *w_ptr;
   int n, t, bt_idx, dt1_idx, block_idx, y1, o;
   int color;
   ORDER_DATA_S order_data[4];
   int dist, c1, c2;
   int ux1, ux2, ux3, ux4, uy1, uy2, uy3;

   t = (y * glb_ds1[ds1_idx].wall_line) + (x * glb_ds1[ds1_idx].wall_num);
   w_ptr = glb_ds1[ds1_idx].wall_buff + t;

   for (n = 0; n < glb_ds1[ds1_idx].wall_num; n++)
   {
      order_data[n].idx = n;
      order_data[n].height = w_ptr[n].prop1;
      if (w_ptr[n].orientation == 10)
         order_data[n].height = 255;
   }
   wpreview_sort_order_data(order_data, glb_ds1[ds1_idx].wall_num);

   for (n = 0; n < glb_ds1[ds1_idx].wall_num; n++)
   {
      color = -1;
      if (glb_ds1[ds1_idx].wall_layer_mask[order_data[n].idx] == 0)
         continue;

      if (IS_HIDE(w_ptr[order_data[n].idx].flags))
         continue;

      bt_idx = w_ptr[order_data[n].idx].bt_idx; // index in block table

      if (bt_idx == 0) // no tile here
         continue;

      o = w_ptr[order_data[n].idx].orientation;

      if ((o != 10) && (o != 11))
      {
         // not a special tile
         continue;
      }
      else
      {
         // special tile

         if (bt_idx <= 0)
         {
            // unknown special tile
            ux1 = mx - glb_ds1edit.win_preview.x0;
            ux2 = ux1 + glb_ds1[ds1_idx].tile_w / 2 - 1;
            ux3 = ux1 + glb_ds1[ds1_idx].tile_w / 2;
            ux4 = ux1 + glb_ds1[ds1_idx].tile_w - 1;

            uy1 = my - glb_ds1edit.win_preview.y0;
            uy2 = uy1 + glb_ds1[ds1_idx].tile_h / 2 - 1;
            uy3 = uy1 + glb_ds1[ds1_idx].tile_h - 2;

            wpreview_draw_line(ux1, uy2, ux2, uy1, 168);
            wpreview_draw_line(ux3, uy1, ux4, uy2, 168);
            wpreview_draw_line(ux3, uy3, ux4, uy2, 168);
            wpreview_draw_line(ux1, uy2, ux2, uy3, 168);

            if (glb_ds1[ds1_idx].cur_zoom == ZM_11)
            {
               wpreview_textprintf(ux1 + 8, uy2 - 2, 0,
                                   "(%u) %u %u %u %u",
                                   w_ptr[order_data[n].idx].orientation,
                                   w_ptr[order_data[n].idx].prop1,
                                   w_ptr[order_data[n].idx].prop2,
                                   w_ptr[order_data[n].idx].prop3,
                                   w_ptr[order_data[n].idx].prop4);
               wpreview_textprintf(ux1 + 7, uy2 - 3, 255,
                                   "(%u) %u %u %u %u",
                                   w_ptr[order_data[n].idx].orientation,
                                   w_ptr[order_data[n].idx].prop1,
                                   w_ptr[order_data[n].idx].prop2,
                                   w_ptr[order_data[n].idx].prop3,
                                   w_ptr[order_data[n].idx].prop4);
            }
            continue;
         }
      }

      bt_ptr = glb_ds1[ds1_idx].block_table + bt_idx; // pointer in block table
      dt1_idx = bt_ptr->dt1_idx;
      block_idx = bt_ptr->block_idx;

      tmp_bmp = *(glb_dt1[dt1_idx].block_zoom[z] + block_idx);

      if (tmp_bmp == NULL)
         continue;

      y1 = my - glb_ds1edit.win_preview.y0 -
           bt_ptr->zero_line * glb_ds1[ds1_idx].height_mul / glb_ds1[ds1_idx].height_div;
      y1 += glb_ds1[ds1_idx].tile_h; // walls are lower than floors (and than roofs) by 80 pixels
      if ((y1 + wpreview_scaled_extent(ds1_idx, al_get_bitmap_height(tmp_bmp))) < 0)
         continue;
      if (y1 >= glb_ds1edit.win_preview.h)
         continue;

      if (glb_ds1edit.mode == MOD_L)
      {
         // c1
         dist = wpreview_light_dist(
             mx,
             my + (glb_ds1[ds1_idx].tile_h / 2),
             glb_ds1edit.win_preview.x0 + a5_mouse_x,
             glb_ds1edit.win_preview.y0 + a5_mouse_y);
         if (dist < 200)
            c1 = 255;
         else if (dist > 500)
            c1 = 0;
         else
            c1 = 255 - ((dist - 200) * 255 / (500 - 200));

         // c2
         dist = wpreview_light_dist(
             mx + al_get_bitmap_width(tmp_bmp),
             my + (glb_ds1[ds1_idx].tile_h / 2),
             glb_ds1edit.win_preview.x0 + a5_mouse_x,
             glb_ds1edit.win_preview.y0 + a5_mouse_y);
         if (dist < 200)
            c2 = 255;
         else if (dist > 500)
            c2 = 0;
         else
            c2 = 255 - ((dist - 200) * 255 / (500 - 200));

         // draw it
         wpreview_gouraud_w(tmp_bmp,
                            mx - glb_ds1edit.win_preview.x0, y1,
                            ds1_idx,
                            c1, c2, c2, c1);
      }
      else
      {
         if (selected)
         {
            if (IS_COPY_INFO(w_ptr[order_data[n].idx].flags))
            {
               color = COL_PASTE_OK;
               if (IS_COPY_STATE(w_ptr[order_data[n].idx].flags))
                  color = COL_PASTE_KO;
            }
            else if (IS_TMP_SELECT(w_ptr[order_data[n].idx].flags))
               color = COL_TMPSEL_M;
            else if (IS_SELECTED(w_ptr[order_data[n].idx].flags))
               color = COL_WALL_M;
            else
               color = COL_MOUSE;
         }
         else
         {
            if (IS_COPY_INFO(w_ptr[order_data[n].idx].flags))
            {
               color = COL_PASTE_OK;
               if (IS_COPY_STATE(w_ptr[order_data[n].idx].flags))
                  color = COL_PASTE_KO;
            }
            else if (IS_TMP_SELECT(w_ptr[order_data[n].idx].flags))
               color = COL_TMPSEL;
            else if (IS_SELECTED(w_ptr[order_data[n].idx].flags))
               color = COL_WALL;
         }
         if (color != -1)
            wpreview_shape(tmp_bmp,
                           mx - glb_ds1edit.win_preview.x0, y1,
                           ds1_idx, color);
         else
            wpreview_draw_bitmap(tmp_bmp,
                                 mx - glb_ds1edit.win_preview.x0, y1);
      }
   }
}

// ==========================================================================
// which tile (or sub-tile) is under the mouse ?
void mouse_to_tile(int ds1_idx, int *layer_x, int *layer_y)
{
   int ax, ay;

   // tile under mouse
   ax = glb_ds1edit.win_preview.x0 + a5_mouse_x;
   ay = glb_ds1edit.win_preview.y0 + a5_mouse_y;

   coord_to_tile(ds1_idx, ax, ay, layer_x, layer_y);
}

// ==========================================================================
// as expected, change zoom of 1 ds1
void change_zoom(int ds1_idx, ZOOM_E z)
{
   int mul, div, dx, dy, cx, cy;

   if (z < ZM_21)
      z = ZM_21;
   else if (z > ZM_116)
      z = ZM_116;

   dx = glb_ds1[ds1_idx].own_wpreview.x0 + glb_ds1[ds1_idx].own_wpreview.w / 2;
   dy = glb_ds1[ds1_idx].own_wpreview.y0 + glb_ds1[ds1_idx].own_wpreview.h / 2;
   coord_to_tile(ds1_idx, dx, dy, &cx, &cy);
   cx++; // don't know why, but it is needed to keep the zoom centered

   switch (z)
   {
   case ZM_21:
      mul = 2, div = 1;
      break;
   case ZM_11:
      mul = 1, div = 1;
      break;
   case ZM_12:
      mul = 1, div = 2;
      break;
   case ZM_14:
      mul = 1, div = 4;
      break;
   case ZM_18:
      mul = 1, div = 8;
      break;
   case ZM_116:
      mul = 1, div = 16;
      break;
   default:
      mul = 1, div = 1;
      break;
   }

   glb_ds1[ds1_idx].cur_zoom = z;
   glb_ds1[ds1_idx].height_mul = mul;
   glb_ds1[ds1_idx].height_div = div;
   glb_ds1[ds1_idx].tile_w = 160 * mul / div;
   glb_ds1[ds1_idx].tile_h = 80 * mul / div;
   if (glb_config.lower_speed_zoom_out)
   {
      glb_ds1[ds1_idx].cur_scroll.keyb.x = glb_config.scroll.keyb.x * mul / div;
      glb_ds1[ds1_idx].cur_scroll.keyb.y = glb_config.scroll.keyb.y * mul / div;
      glb_ds1[ds1_idx].cur_scroll.mouse.x = glb_config.scroll.mouse.x * mul / div;
      glb_ds1[ds1_idx].cur_scroll.mouse.y = glb_config.scroll.mouse.y * mul / div;
   }

   if (glb_ds1edit.mode == MOD_T)
   {
      dx = (cy * -glb_ds1[ds1_idx].tile_w / 2) + (cx * glb_ds1[ds1_idx].tile_w / 2);
      dy = (cy * glb_ds1[ds1_idx].tile_h / 2) + (cx * glb_ds1[ds1_idx].tile_h / 2);
   }
   else
   {
      dx = (cy * -glb_ds1[ds1_idx].tile_w / 10) + (cx * glb_ds1[ds1_idx].tile_w / 10);
      dy = (cy * glb_ds1[ds1_idx].tile_h / 10) + (cx * glb_ds1[ds1_idx].tile_h / 10);
   }

   glb_ds1[ds1_idx].own_wpreview.x0 = dx - glb_ds1[ds1_idx].own_wpreview.w / 2;
   glb_ds1[ds1_idx].own_wpreview.y0 = dy - glb_ds1[ds1_idx].own_wpreview.h / 2;
}

// ==========================================================================
// draw paths lines
void wpreview_draw_paths(int ds1_idx)
{
   int x, y, dx, dy, o, p, x1, y1, x2, y2, color1, color2;

   for (o = 0; o < glb_ds1[ds1_idx].obj_num; o++)
   {
      if (glb_ds1[ds1_idx].obj[o].path_num == 0)
         continue;

      // color of path lines
      if (IS_SELECTED(glb_ds1[ds1_idx].obj[o].flags) || IS_SELECTED(glb_ds1[ds1_idx].obj[o].label.flags))
      {
         color1 = 255; // white
         color2 = 10;  // dark red
      }
      else
      {
         color1 = 219; // gray
         color2 = 155; // dark magenta
      }

      // npc position to 1st path

      if (glb_ds1[ds1_idx].obj[o].path_num)
      {
         // 1st point
         x = glb_ds1[ds1_idx].obj[o].x;
         y = glb_ds1[ds1_idx].obj[o].y;

         dx = ((y - 2) * -glb_ds1[ds1_idx].tile_w / 10) + ((x + 3) * glb_ds1[ds1_idx].tile_w / 10);
         dy = ((y - 2) * glb_ds1[ds1_idx].tile_h / 10) + ((x + 3) * glb_ds1[ds1_idx].tile_h / 10);

         x1 = dx - glb_ds1edit.win_preview.x0;
         y1 = dy - glb_ds1edit.win_preview.y0 - 1;

         // 2nd point
         x = glb_ds1[ds1_idx].obj[o].path[0].x;
         y = glb_ds1[ds1_idx].obj[o].path[0].y;

         dx = ((y - 2) * -glb_ds1[ds1_idx].tile_w / 10) + ((x + 3) * glb_ds1[ds1_idx].tile_w / 10);
         dy = ((y - 2) * glb_ds1[ds1_idx].tile_h / 10) + ((x + 3) * glb_ds1[ds1_idx].tile_h / 10);

         x2 = dx - glb_ds1edit.win_preview.x0;
         y2 = dy - glb_ds1edit.win_preview.y0 - 1;

         // line
         wpreview_draw_line(x1 + 1, y1 + 1, x2 + 1, y2 + 1, 0);
         wpreview_draw_line(x1, y1, x2, y2, color1);
      }

      // paths
      for (p = 0; p < glb_ds1[ds1_idx].obj[o].path_num; p++)
      {
         // 1st point
         x = glb_ds1[ds1_idx].obj[o].path[p].x;
         y = glb_ds1[ds1_idx].obj[o].path[p].y;

         dx = ((y - 2) * -glb_ds1[ds1_idx].tile_w / 10) + ((x + 3) * glb_ds1[ds1_idx].tile_w / 10);
         dy = ((y - 2) * glb_ds1[ds1_idx].tile_h / 10) + ((x + 3) * glb_ds1[ds1_idx].tile_h / 10);

         x1 = dx - glb_ds1edit.win_preview.x0;
         y1 = dy - glb_ds1edit.win_preview.y0 - 1;

         // 2nd point
         if (p == glb_ds1[ds1_idx].obj[o].path_num - 1)
         {
            x = glb_ds1[ds1_idx].obj[o].path[0].x;
            y = glb_ds1[ds1_idx].obj[o].path[0].y;
         }
         else
         {
            x = glb_ds1[ds1_idx].obj[o].path[p + 1].x;
            y = glb_ds1[ds1_idx].obj[o].path[p + 1].y;
         }

         dx = ((y - 2) * -glb_ds1[ds1_idx].tile_w / 10) + ((x + 3) * glb_ds1[ds1_idx].tile_w / 10);
         dy = ((y - 2) * glb_ds1[ds1_idx].tile_h / 10) + ((x + 3) * glb_ds1[ds1_idx].tile_h / 10);

         x2 = dx - glb_ds1edit.win_preview.x0;
         y2 = dy - glb_ds1edit.win_preview.y0 - 1;

         // line
         wpreview_draw_line(x1 + 1, y1 + 1, x2 + 1, y2 + 1, 0);
         wpreview_draw_line(x1, y1, x2, y2, color2);

         // big point
         wpreview_draw_rectfill(x1, y1, x1 + 2, y1 + 2, 0);
         wpreview_draw_rectfill(x1 - 1, y1 - 1, x1 + 1, y1 + 1, 157);
      }
   }
}

// ==========================================================================
// draw paths lines of 1 object
void wpreview_draw_paths_1obj(int ds1_idx, int o)
{
   int x, y, dx, dy, p, x1, y1, x2, y2, color;

   if ((o < 0) || (o >= glb_ds1[ds1_idx].current_obj_max))
      return;

   if (glb_ds1[ds1_idx].obj[o].path_num == 0)
      return;

   // npc position to 1st path
   if (glb_ds1[ds1_idx].obj[o].path_num)
   {
      // 1st point
      x = glb_ds1[ds1_idx].obj[o].x;
      y = glb_ds1[ds1_idx].obj[o].y;

      dx = ((y - 2) * -glb_ds1[ds1_idx].tile_w / 10) + ((x + 3) * glb_ds1[ds1_idx].tile_w / 10);
      dy = ((y - 2) * glb_ds1[ds1_idx].tile_h / 10) + ((x + 3) * glb_ds1[ds1_idx].tile_h / 10);

      x1 = dx - glb_ds1edit.win_preview.x0;
      y1 = dy - glb_ds1edit.win_preview.y0 - 1;

      // 2nd point
      x = glb_ds1[ds1_idx].obj[o].path[0].x;
      y = glb_ds1[ds1_idx].obj[o].path[0].y;

      dx = ((y - 2) * -glb_ds1[ds1_idx].tile_w / 10) + ((x + 3) * glb_ds1[ds1_idx].tile_w / 10);
      dy = ((y - 2) * glb_ds1[ds1_idx].tile_h / 10) + ((x + 3) * glb_ds1[ds1_idx].tile_h / 10);

      x2 = dx - glb_ds1edit.win_preview.x0;
      y2 = dy - glb_ds1edit.win_preview.y0 - 1;

      // line
      color = 219; // grey
      wpreview_draw_line(x1 + 1, y1 + 1, x2 + 1, y2 + 1, 0);
      wpreview_draw_line(x1, y1, x2, y2, color);
   }

   // paths
   for (p = 0; p < glb_ds1[ds1_idx].obj[o].path_num; p++)
   {
      // 1st point
      x = glb_ds1[ds1_idx].obj[o].path[p].x;
      y = glb_ds1[ds1_idx].obj[o].path[p].y;

      dx = ((y - 2) * -glb_ds1[ds1_idx].tile_w / 10) + ((x + 3) * glb_ds1[ds1_idx].tile_w / 10);
      dy = ((y - 2) * glb_ds1[ds1_idx].tile_h / 10) + ((x + 3) * glb_ds1[ds1_idx].tile_h / 10);

      x1 = dx - glb_ds1edit.win_preview.x0;
      y1 = dy - glb_ds1edit.win_preview.y0 - 1;

      // 2nd point
      if (p == glb_ds1[ds1_idx].obj[o].path_num - 1)
      {
         x = glb_ds1[ds1_idx].obj[o].path[0].x;
         y = glb_ds1[ds1_idx].obj[o].path[0].y;
      }
      else
      {
         x = glb_ds1[ds1_idx].obj[o].path[p + 1].x;
         y = glb_ds1[ds1_idx].obj[o].path[p + 1].y;
      }

      dx = ((y - 2) * -glb_ds1[ds1_idx].tile_w / 10) + ((x + 3) * glb_ds1[ds1_idx].tile_w / 10);
      dy = ((y - 2) * glb_ds1[ds1_idx].tile_h / 10) + ((x + 3) * glb_ds1[ds1_idx].tile_h / 10);

      x2 = dx - glb_ds1edit.win_preview.x0;
      y2 = dy - glb_ds1edit.win_preview.y0 - 1;

      // line
      color = 155; // dark magenta
      wpreview_draw_line(x1 + 1, y1 + 1, x2 + 1, y2 + 1, 0);
      wpreview_draw_line(x1, y1, x2, y2, color);

      // big point
      wpreview_draw_rectfill(x1, y1, x1 + 2, y1 + 2, 0);
      wpreview_draw_rectfill(x1 - 1, y1 - 1, x1 + 1, y1 + 1, 157);
   }
}

// ==========================================================================
void wpreview_obj_animate(void)
{
   TXT_S *txt = glb_ds1edit.obj_buff;
   COF_S *cof;
   int o;
   long n, nb_ticks = glb_ds1edit.ticks_elapsed;

   glb_ds1edit.ticks_elapsed = 0;

   if (txt == NULL)
      return;

   // search frame number to draw for all TYPE of object
   for (o = 0; o < txt->line_num; o++)
   {
      if (glb_ds1edit.obj_desc[o].usage_count)
      {
         cof = glb_ds1edit.obj_desc[o].cof;
         if (cof == NULL)
            continue;
         if (cof->fpd == 0)
            continue;
         if (cof->spd_div == 0)
            continue;
         n = nb_ticks * cof->spd_mul + cof->spd_mod;
         cof->cur_frame += n / cof->spd_div;
         cof->spd_mod = n % cof->spd_div;
         while (cof->cur_frame >= cof->fpd)
            cof->cur_frame -= cof->fpd;
      }
   }
}

// ==========================================================================
// draw objects while in Tile mode (just simple text)
void wpreview_draw_objects(int ds1_idx)
{
   int dx, dy, o, x1, y1, d, oob, col_name, col_id;
   long type, id, x, y;

   for (o = 0; o < glb_ds1[ds1_idx].obj_num; o++)
   {
      oob = editobj_is_out_of_bounds(ds1_idx, o);
      col_name = oob ? OBJ_OOB_COLOR : 255;
      col_id = oob ? OBJ_OOB_COLOR : 255;
      type = glb_ds1[ds1_idx].obj[o].type;
      id = glb_ds1[ds1_idx].obj[o].id;
      x = glb_ds1[ds1_idx].obj[o].x;
      y = glb_ds1[ds1_idx].obj[o].y;
      d = glb_ds1[ds1_idx].obj[o].desc_idx;

      dx = ((y - 2) * -glb_ds1[ds1_idx].tile_w / 10) + ((x + 3) * glb_ds1[ds1_idx].tile_w / 10);
      dy = ((y - 2) * glb_ds1[ds1_idx].tile_h / 10) + ((x + 3) * glb_ds1[ds1_idx].tile_h / 10);

      if (glb_ds1[ds1_idx].objects_layer_mask == OL_DESC)
      {
         // draw name, except if "?"
         if (d != -1)
         {
            if (glb_ds1edit.obj_desc[d].desc[0] == '?')
               d = -1;
            else
            {
               // draw name
               x1 = dx - glb_ds1edit.win_preview.x0 -
                    (8 * strlen(glb_ds1edit.obj_desc[d].desc) / 2);
               y1 = dy - glb_ds1edit.win_preview.y0 - 4;

               wpreview_textprintf(x1 + 1, y1 + 1, 0, "%s",
                                   glb_ds1edit.obj_desc[d].desc);

               wpreview_textprintf(x1, y1, col_name, "%s",
                                   glb_ds1edit.obj_desc[d].desc);
            }
         }
      }

      if ((glb_ds1[ds1_idx].objects_layer_mask == OL_TYPEID) || (d == -1))
      {
         // draw Type-Id
         x1 = dx - glb_ds1edit.win_preview.x0 - 20;
         y1 = dy - glb_ds1edit.win_preview.y0 - 4;

         wpreview_textprintf(x1 + 1, y1 + 1, 0, "%i,%3i",
                             (int)glb_ds1[ds1_idx].obj[o].type, (int)glb_ds1[ds1_idx].obj[o].id);

         wpreview_textprintf(x1, y1, 11, "%i",
                             (int)glb_ds1[ds1_idx].obj[o].type);

         wpreview_textprintf(x1 + 8, y1, col_id, ",%3i",
                             (int)glb_ds1[ds1_idx].obj[o].id);
      }

      if (oob)
      {
         // warning marker: an X at the object's real position, outside the map
         int mx0 = dx - glb_ds1edit.win_preview.x0;
         int my0 = dy - glb_ds1edit.win_preview.y0;
         wpreview_draw_line(mx0 - 4, my0 - 4, mx0 + 4, my0 + 4, OBJ_OOB_COLOR);
         wpreview_draw_line(mx0 - 4, my0 + 4, mx0 + 4, my0 - 4, OBJ_OOB_COLOR);
      }
   }
}

// ==========================================================================
// draw simple walkable infos of 1 cell (only walk & jump infos)
void wpreview_draw_simple_wi(int mx, int my, int z, UBYTE *walkinfo)
{
   int i;

   for (i = 0; i < 25; i++)
   {
      if (walkinfo[i] & 0x04)
      {
         wpreview_draw_bitmap(
             glb_ds1edit.subtile_nojump[z][i],
             mx - glb_ds1edit.win_preview.x0,
             my - glb_ds1edit.win_preview.y0);
      }
      else if (walkinfo[i] & 0x09)
      {
         wpreview_draw_bitmap(
             glb_ds1edit.subtile_nowalk[z][i],
             mx - glb_ds1edit.win_preview.x0,
             my - glb_ds1edit.win_preview.y0);
      }
   }
}

// ==========================================================================
// draw accurate walkable infos of 1 cell (all flags appear)
void wpreview_draw_wi(int mx, int my, int z, UBYTE *walkinfo)
{
   int i;

   for (i = 0; i < 25; i++)
   {
      if (walkinfo[i])
      {
         /* Built on demand, and NULL if the source images are missing --
          * wpreview_draw_bitmap does not check, so this must. */
         ALLEGRO_BITMAP *wi = misc_walkable_combination(walkinfo[i], z, i);
         if (wi != NULL)
         {
            wpreview_draw_bitmap(
                wi,
                mx - glb_ds1edit.win_preview.x0,
                my - glb_ds1edit.win_preview.y0);
         }
      }
   }
}

// ==========================================================================
void wpreview_draw_an_object(int ds1_idx, int o)
{
   COF_S *cof;
   LAY_INF_S *lay;
   ALLEGRO_BITMAP **bmp_ptr, *bmp;
   int c, f, x, y, d, dx0, dy0, dx, dy, p, col_black, col_white;
   UBYTE *bptr;
   UBYTE new_frame;

   d = glb_ds1[ds1_idx].obj[o].desc_idx;

   if (d == -1)
      return;

   if (glb_ds1edit.obj_desc[d].usage_count == 0)
      return;

   cof = glb_ds1edit.obj_desc[d].cof;
   if (cof == NULL)
      return;
   if (cof->fpd == 0)
      return;

   new_frame = cof->cur_frame + glb_ds1[ds1_idx].obj[o].frame_delta;
   while (new_frame >= cof->fpd)
      new_frame -= cof->fpd;

   x = glb_ds1[ds1_idx].obj[o].x;
   y = glb_ds1[ds1_idx].obj[o].y;
   dx0 = ((y - 2) * -glb_ds1[ds1_idx].tile_w / 10) + ((x + 3) * glb_ds1[ds1_idx].tile_w / 10);
   dy0 = 4 + ((y - 2) * glb_ds1[ds1_idx].tile_h / 10) + ((x + 3) * glb_ds1[ds1_idx].tile_h / 10);

   col_black = 0;   /* palette index for black */
   col_white = 255; /* palette index for white */

   // body
   for (c = 0; c < cof->lay; c++)
   {
      p = (cof->cur_dir * cof->lay * cof->fpd);
      p += c + (new_frame * cof->lay);
      p = cof->priority[p];
      if (p >= COMPOSIT_NB)
         continue;

      lay = &cof->lay_inf[p];
      if (lay == NULL)
         continue;
      bmp_ptr = lay->bmp;
      if (bmp_ptr == NULL)
         continue;
      if (new_frame >= lay->bmp_num)
         f = lay->last_good_frame;
      else
         f = new_frame;
      bmp = bmp_ptr[f];
      if (bmp == NULL)
         continue;
      {
         int o_mul = glb_ds1[ds1_idx].height_mul;
         int o_div = glb_ds1[ds1_idx].height_div;
         dx = dx0 - glb_ds1edit.win_preview.x0 +
              (cof->xoffset + lay->off_x) * o_mul / o_div;
         dy = dy0 - glb_ds1edit.win_preview.y0 +
              (cof->yoffset + lay->off_y) * o_mul / o_div;
      }
      if (((dx + wpreview_scaled_extent(ds1_idx, al_get_bitmap_width(bmp))) < 0) ||
          ((dy + wpreview_scaled_extent(ds1_idx, al_get_bitmap_height(bmp))) < 0))
         continue;
      if ((dx >= glb_ds1edit.win_preview.w) ||
          (dy >= glb_ds1edit.win_preview.h))
         continue;

      if ((glb_ds1[ds1_idx].cur_zoom == ZM_11) || (glb_ds1[ds1_idx].cur_zoom == ZM_21) || (glb_config.stretch_sprites != TRUE))
      {
         // normal drawing — wpreview_draw_bitmap/trans handles GPU scaling
         if ((lay->trans_a) && (lay->trans_b <= 6) && (lay->trans_b != 5))
         {
            wpreview_draw_blended_bitmap(bmp, dx, dy, lay->trans_b);
         }
         else
         {
            wpreview_draw_bitmap(bmp, dx, dy);
         }
      }
      else
      {
         // stretch drawing
         dx = dx0 - glb_ds1edit.win_preview.x0 +
              (cof->xoffset * glb_ds1[ds1_idx].height_mul / glb_ds1[ds1_idx].height_div) +
              (lay->off_x * glb_ds1[ds1_idx].height_mul / glb_ds1[ds1_idx].height_div);

         dy = dy0 - glb_ds1edit.win_preview.y0 +
              (cof->yoffset * glb_ds1[ds1_idx].height_mul / glb_ds1[ds1_idx].height_div) +
              (lay->off_y * glb_ds1[ds1_idx].height_mul / glb_ds1[ds1_idx].height_div);

         if ((lay->trans_a) && (lay->trans_b <= 6) && (lay->trans_b != 5))
         {
            wpreview_draw_scaled_blended_bitmap(
                bmp, dx, dy, glb_ds1[ds1_idx].height_div, lay->trans_b);
         }
         else
         {
            // normal colors — opaque scaled drawing
            wpreview_draw_scaled_blended_bitmap(
                bmp, dx, dy, glb_ds1[ds1_idx].height_div, -1);
         }
      }

      // end
      if (new_frame < lay->bmp_num)
         lay->last_good_frame = f;
   }

   // if Object editing mode, no speed info
   if (glb_ds1edit.mode == MOD_O)
      return;

   // speed info
   if (glb_ds1[ds1_idx].objects_layer_mask == OL_SPEED)
   {
      dx = dx0 - glb_ds1edit.win_preview.x0 - 44;
      dy = dy0 - glb_ds1edit.win_preview.y0 - 8; // + cof->yoffset;

      wpreview_textprintf(dx + 1, dy + 1, col_black,
                          "speed = %3li", cof->spd_mul);

      wpreview_textprintf(dx, dy, col_white,
                          "speed = %3li", cof->spd_mul);
   }
}

// ==========================================================================
void wpreview_draw_an_object_shad(int ds1_idx, int o)
{
   COF_S *cof;
   LAY_INF_S *lay;
   ALLEGRO_BITMAP **bmp_ptr, *bmp;
   int c, f, x, y, d, dx0, dy0, dx, dy, p, offx, offy;
   UBYTE *bptr;
   UBYTE new_frame;

   d = glb_ds1[ds1_idx].obj[o].desc_idx;

   if (d == -1)
      return;

   if (glb_ds1edit.obj_desc[d].usage_count == 0)
      return;

   cof = glb_ds1edit.obj_desc[d].cof;
   if (cof == NULL)
      return;
   if (cof->fpd == 0)
      return;

   new_frame = cof->cur_frame + glb_ds1[ds1_idx].obj[o].frame_delta;
   while (new_frame >= cof->fpd)
      new_frame -= cof->fpd;

   x = glb_ds1[ds1_idx].obj[o].x;
   y = glb_ds1[ds1_idx].obj[o].y;

   dx0 = ((y - 2) * -glb_ds1[ds1_idx].tile_w / 10) + ((x + 3) * glb_ds1[ds1_idx].tile_w / 10);
   dy0 = 4 + ((y - 2) * glb_ds1[ds1_idx].tile_h / 10) + ((x + 3) * glb_ds1[ds1_idx].tile_h / 10);

   // only projected shadow
   for (c = 0; c < cof->lay; c++)
   {
      p = (cof->cur_dir * cof->lay * cof->fpd);
      p += c + (new_frame * cof->lay);
      p = cof->priority[p];
      if (p >= COMPOSIT_NB)
         continue;

      lay = &cof->lay_inf[p];
      if (lay == NULL)
         continue;

      // shadow for this layer ?
      if (lay->shad_a == 0)
         continue;

      bmp_ptr = lay->bmp;
      if (bmp_ptr == NULL)
         continue;
      if (new_frame >= lay->bmp_num)
         f = lay->last_good_frame;
      else
         f = new_frame;
      bmp = bmp_ptr[f];
      if (bmp == NULL)
         continue;
      /* cull where it is drawn: the offsets scaled as below (they were the
         1:1 offsets, which at 2:1 culled shadows that reach into the view) */
      dx = dx0 - glb_ds1edit.win_preview.x0 +
           cof->xoffset * glb_ds1[ds1_idx].height_mul / glb_ds1[ds1_idx].height_div +
           lay->off_x * glb_ds1[ds1_idx].height_mul / glb_ds1[ds1_idx].height_div;
      dy = dy0 - glb_ds1edit.win_preview.y0 +
           cof->yoffset * glb_ds1[ds1_idx].height_mul / glb_ds1[ds1_idx].height_div +
           lay->off_y * glb_ds1[ds1_idx].height_mul / glb_ds1[ds1_idx].height_div;
      if (((dx + wpreview_scaled_extent(ds1_idx, al_get_bitmap_width(bmp))) < 0) ||
          ((dy + wpreview_scaled_extent(ds1_idx, al_get_bitmap_height(bmp))) < 0))
         continue;
      if ((dx >= glb_ds1edit.win_preview.w) ||
          (dy >= glb_ds1edit.win_preview.h))
         continue;

      // Shadow rendering using D2 darkness levels (0-32 scale from D2CMP)
      // Transparent layers get a faint shadow (level 28), opaque layers get a dark one (level 10)
      {
         int shadow_level = lay->trans_a ? 28 : 10;

         if ((glb_ds1[ds1_idx].cur_zoom == ZM_11) || (glb_ds1[ds1_idx].cur_zoom == ZM_21) || (glb_config.stretch_sprites != TRUE))
         {
            int s_mul = glb_ds1[ds1_idx].height_mul;
            int s_div = glb_ds1[ds1_idx].height_div;

            offx = cof->xoffset * s_mul / s_div + lay->off_x * s_mul / s_div;
            offy = cof->yoffset * s_mul / s_div + lay->off_y * s_mul / s_div;

            dx = dx0 - glb_ds1edit.win_preview.x0 + offx;
            dy = dy0 - glb_ds1edit.win_preview.y0 + offy;

            if (s_mul == 1 && s_div == 1)
               a5_draw_shadow_sprite(glb_ds1edit.screen_buff, bmp, dx, dy, shadow_level);
            else
            {
               /* Scale shadow sprite using tinted scaled bitmap */
               float alpha = 1.0f - (float)shadow_level / 32.0f;
               float sw = (float)al_get_bitmap_width(bmp);
               float sh = (float)al_get_bitmap_height(bmp);
               float dw = sw * (float)s_mul / (float)s_div;
               float dh = sh * (float)s_mul / (float)s_div;
               al_draw_tinted_scaled_bitmap(bmp, al_map_rgba_f(0, 0, 0, alpha),
                                            a5_src_bias(sw, dw), a5_src_bias(sh, dh), sw, sh, (float)dx, (float)dy, dw, dh, 0);
            }
         }
         else
         {
            offx = (cof->xoffset * glb_ds1[ds1_idx].height_mul / glb_ds1[ds1_idx].height_div) +
                   (lay->off_x * glb_ds1[ds1_idx].height_mul / glb_ds1[ds1_idx].height_div);

            offy = (cof->yoffset * glb_ds1[ds1_idx].height_mul / glb_ds1[ds1_idx].height_div) +
                   (lay->off_y * glb_ds1[ds1_idx].height_mul / glb_ds1[ds1_idx].height_div);

            dx = dx0 - glb_ds1edit.win_preview.x0 + offx;
            dy = dy0 - glb_ds1edit.win_preview.y0 + offy;

            a5_draw_scaled_shadow_sprite(
                glb_ds1edit.screen_buff, bmp, dx, dy,
                glb_ds1[ds1_idx].height_div, shadow_level);
         }
      }
   }
}

// ==========================================================================
void wpreview_draw_obj_tile_shad(int ds1_idx, int x, int y, int *cur_idx)
{
   OBJ_S *obj;
   int o;

   // 1st quick check
   if ((*cur_idx) >= glb_ds1[ds1_idx].obj_num)
      return;

   // go on 1st potential object to draw
   o = glb_ds1[ds1_idx].drawing_order[*cur_idx];
   obj = &glb_ds1[ds1_idx].obj[o];
   while (obj->ty < y) // search line
   {
      (*cur_idx)++;
      if ((*cur_idx) >= glb_ds1[ds1_idx].obj_num)
         return;
      o = glb_ds1[ds1_idx].drawing_order[*cur_idx];
      obj = &glb_ds1[ds1_idx].obj[o];
   }
   if (obj->ty == y)
   {
      while (obj->tx < x) // search column
      {
         (*cur_idx)++;
         if ((*cur_idx) >= glb_ds1[ds1_idx].obj_num)
            return;
         o = glb_ds1[ds1_idx].drawing_order[*cur_idx];
         obj = &glb_ds1[ds1_idx].obj[o];
      }
   }
   else
      return;

   // draw all objects on this tile, if any
   for (;;)
   {
      if ((obj->tx == x) && (obj->ty == y))
      {
         // draw this obj
         wpreview_draw_an_object_shad(ds1_idx, o);

         // next obj
         (*cur_idx)++;
         if ((*cur_idx) >= glb_ds1[ds1_idx].obj_num)
            return;
         o = glb_ds1[ds1_idx].drawing_order[*cur_idx];
         obj = &glb_ds1[ds1_idx].obj[o];
      }
      else
         return;
   }
}

// ==========================================================================
void wpreview_draw_obj_tile_0_2(int ds1_idx, int x, int y, int *cur_idx)
{
   OBJ_S *obj;
   int o, d;
   COF_S *cof;

   // 1st quick check
   if ((*cur_idx) >= glb_ds1[ds1_idx].obj_num)
      return;

   // go on 1st potential object to draw
   o = glb_ds1[ds1_idx].drawing_order[*cur_idx];
   obj = &glb_ds1[ds1_idx].obj[o];
   while (obj->ty < y) // search line
   {
      (*cur_idx)++;
      if ((*cur_idx) >= glb_ds1[ds1_idx].obj_num)
         return;
      o = glb_ds1[ds1_idx].drawing_order[*cur_idx];
      obj = &glb_ds1[ds1_idx].obj[o];
   }
   if (obj->ty == y)
   {
      while (obj->tx < x) // search column
      {
         (*cur_idx)++;
         if ((*cur_idx) >= glb_ds1[ds1_idx].obj_num)
            return;
         o = glb_ds1[ds1_idx].drawing_order[*cur_idx];
         obj = &glb_ds1[ds1_idx].obj[o];
      }
   }
   else
      return;

   // draw all objects on this tile, if any
   for (;;)
   {
      if ((obj->tx == x) && (obj->ty == y))
      {
         // draw this obj
         d = glb_ds1[ds1_idx].obj[o].desc_idx;
         if (d != -1)
         {
            if (glb_ds1edit.obj_desc[d].usage_count)
            {
               cof = glb_ds1edit.obj_desc[d].cof;
               if (cof != NULL)
               {
                  if ((cof->orderflag == 0) || (cof->orderflag == 2))
                     wpreview_draw_an_object(ds1_idx, o);
               }
            }
         }

         // next obj
         (*cur_idx)++;
         if ((*cur_idx) >= glb_ds1[ds1_idx].obj_num)
            return;
         o = glb_ds1[ds1_idx].drawing_order[*cur_idx];
         obj = &glb_ds1[ds1_idx].obj[o];
      }
      else
         return;
   }
}

// ==========================================================================
void wpreview_draw_obj_tile_1(int ds1_idx, int x, int y, int *cur_idx)
{
   OBJ_S *obj;
   int o, d;
   COF_S *cof;

   // 1st quick check
   if ((*cur_idx) >= glb_ds1[ds1_idx].obj_num)
      return;

   // go on 1st potential object to draw
   o = glb_ds1[ds1_idx].drawing_order[*cur_idx];
   obj = &glb_ds1[ds1_idx].obj[o];
   while (obj->ty < y) // search line
   {
      (*cur_idx)++;
      if ((*cur_idx) >= glb_ds1[ds1_idx].obj_num)
         return;
      o = glb_ds1[ds1_idx].drawing_order[*cur_idx];
      obj = &glb_ds1[ds1_idx].obj[o];
   }
   if (obj->ty == y)
   {
      while (obj->tx < x) // search column
      {
         (*cur_idx)++;
         if ((*cur_idx) >= glb_ds1[ds1_idx].obj_num)
            return;
         o = glb_ds1[ds1_idx].drawing_order[*cur_idx];
         obj = &glb_ds1[ds1_idx].obj[o];
      }
   }
   else
      return;

   // draw all objects on this tile, if any
   for (;;)
   {
      if ((obj->tx == x) && (obj->ty == y))
      {
         // draw this obj
         d = glb_ds1[ds1_idx].obj[o].desc_idx;
         if (d != -1)
         {
            if (glb_ds1edit.obj_desc[d].usage_count)
            {
               cof = glb_ds1edit.obj_desc[d].cof;
               if (cof != NULL)
               {
                  if (cof->orderflag == 1)
                     wpreview_draw_an_object(ds1_idx, o);
               }
            }
         }

         // next obj
         (*cur_idx)++;
         if ((*cur_idx) >= glb_ds1[ds1_idx].obj_num)
            return;
         o = glb_ds1[ds1_idx].drawing_order[*cur_idx];
         obj = &glb_ds1[ds1_idx].obj[o];
      }
      else
         return;
   }
}

// ==========================================================================
// Objects outside the map (kept like the game does) are never reached by the
// per-tile object passes above, which only visit tiles of the map. Draw their
// shadow and sprite here, at their real position (the drawing is clipped to
// the window by the sprite code; nothing is looked up by tile).
void wpreview_draw_oob_objects(int ds1_idx)
{
   int o_idx, o, pass;

   /* renderer = software: map_sw already drew every out-of-bounds sprite into
      the canvas; drawing them again here would blend them twice. */
   if (!render_select_gpu_draws_map())
      return;
   if (glb_ds1[ds1_idx].animations_layer_mask == 0)
      return;

   for (pass = 0; pass < 2; pass++)
   {
      for (o_idx = 0; o_idx < glb_ds1[ds1_idx].obj_num; o_idx++)
      {
         o = glb_ds1[ds1_idx].drawing_order[o_idx];
         if (! editobj_is_out_of_bounds(ds1_idx, o))
            continue;
         if (pass == 0)
            wpreview_draw_an_object_shad(ds1_idx, o);
         else
            wpreview_draw_an_object(ds1_idx, o);
      }
   }
}

// ==========================================================================
// draw the tile grid for this ds1
void wpreview_draw_tile_grid(int ds1_idx)
{
   int tw, th, dw, dh, px, py, base_x, base_y, mx, my, c, i, x1, y1, x2, y2;
   int min_x, min_y, max_x, max_y, dummy;

   tw = glb_ds1[ds1_idx].tile_w;
   th = glb_ds1[ds1_idx].tile_h;
   dw = glb_ds1[ds1_idx].width;
   dh = glb_ds1[ds1_idx].height;
   px = glb_ds1edit.win_preview.x0;
   py = glb_ds1edit.win_preview.y0;
   c = 255; /* palette index for white */

   base_x = tw / 2 - px - 1;
   base_y = -py - 1;
   mx = base_x - (tw * dh / 2);
   my = base_y + (th * dh / 2);

   x1 = px;
   y1 = py;
   coord_to_tile(ds1_idx, x1, y1, &min_x, &dummy);

   x1 = px + glb_config.screen.width;
   coord_to_tile(ds1_idx, x1, y1, &dummy, &min_y);

   x1 = px;
   y1 = py + glb_config.screen.height;
   coord_to_tile(ds1_idx, x1, y1, &dummy, &max_y);

   x1 = px + glb_config.screen.width;
   coord_to_tile(ds1_idx, x1, y1, &max_x, &dummy);

   if ((glb_ds1edit.mode == MOD_O) ||
       (glb_ds1edit.mode == MOD_P) ||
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
   if (max_x > glb_ds1[ds1_idx].width)
      max_x = glb_ds1[ds1_idx].width;
   if (max_y > glb_ds1[ds1_idx].height)
      max_y = glb_ds1[ds1_idx].height;

   //   for (i=0; i <= dw ; i++)
   for (i = min_x; i <= max_x; i++)
   {
      x1 = base_x + i * tw / 2;
      y1 = base_y + i * th / 2;
      x2 = mx + i * tw / 2;
      y2 = my + i * th / 2;
      wpreview_draw_line(x1, y1, x2, y2, c);
   }

   base_x = tw / 2 - px - 1;
   base_y = -py - 1;
   mx = base_x + (tw * dw / 2);
   my = base_y + (th * dw / 2);
   for (i = min_y; i <= max_y; i++)
   {
      x1 = base_x - i * tw / 2;
      y1 = base_y + i * th / 2;
      x2 = mx - i * tw / 2;
      y2 = my + i * th / 2;
      wpreview_draw_line(x1, y1, x2, y2, c);
   }
}

// ==========================================================================
// draw all tiles of this ds1

// ==========================================================================
// renderer = software: passes 1-6 composed into the 8-bit canvas, uploaded
// into screen_buff with one write-only lock, then the labels the passes
// queued. Everything after pass 6 is still drawn by Allegro on top (phase 1
// of the software renderer; the UI port is phase 2).
/* Why the last software frame could not be composed ("" when it could). */
static char wpreview_sw_unavailable[96];

static void wpreview_compose_software(int ds1_idx, int cx, int cy)
{
   static int warned = 0;
   MAP_SW_CONTEXT ctx;
   DS1_CANVAS *cv;
   double t0, t1;
   int i, w, h;

   glb_sw_compose_ms = 0.0;
   glb_sw_upload_ms = 0.0;
   w = al_get_bitmap_width(glb_ds1edit.screen_buff);
   h = al_get_bitmap_height(glb_ds1edit.screen_buff);
   cv = map_sw_frame_canvas(w, h, glb_ds1edit.cmd_line.selftest_indices != NULL);
   if (cv == NULL)
      snprintf(wpreview_sw_unavailable, sizeof(wpreview_sw_unavailable),
               "cannot allocate a %dx%d canvas", w, h);
   else if (!map_sw_prepare_context(&ctx, wpreview_old_pal,
                                    glb_ds1edit.win_preview.x0 + a5_mouse_x,
                                    glb_ds1edit.win_preview.y0 + a5_mouse_y))
      snprintf(wpreview_sw_unavailable, sizeof(wpreview_sw_unavailable),
               "colour tables for palette %d unavailable", wpreview_old_pal + 1);
   else
      wpreview_sw_unavailable[0] = 0;
   if (wpreview_sw_unavailable[0])
   {
      /* Nothing was drawn: black out the map area (no stale frame under the
         HUD) and let the HUD say why. */
      al_set_target_bitmap(glb_ds1edit.screen_buff);
      al_clear_to_color(al_map_rgb(0, 0, 0));
      if (!warned)
      {
         warned = 1;
         fprintf(stderr, "render: software compositor unavailable: %s; the map is not drawn\n",
                 wpreview_sw_unavailable);
      }
      return;
   }

   t0 = al_get_time();
   map_sw_draw_view(cv, ds1_idx, &ctx, cx, cy);
   t1 = al_get_time();
   present_canvas_to_bitmap(glb_ds1edit.screen_buff, cv,
                            &glb_ds1edit.vga_pal[wpreview_old_pal]);
   glb_sw_compose_ms = (t1 - t0) * 1000.0;
   glb_sw_upload_ms = (al_get_time() - t1) * 1000.0;

   al_set_target_bitmap(glb_ds1edit.screen_buff);
   for (i = 0; i < map_sw_text_count(); i++)
   {
      const MAP_SW_TEXT *t = map_sw_text_at(i);
      wpreview_textprintf(t->x, t->y, t->color, "%s", t->text);
   }
}

// ==========================================================================
void wpreview_draw_tiles(int ds1_idx)
{
   int x, y, base_x = 0, base_y = 0, mx, my;
   int cx, cy, dx, dy, z, x1, x2, x3, x4, y1, y2, y3, i, select;
   int min_tile_x, max_tile_x, min_tile_y, max_tile_y;
   char *mode;
   UBYTE walkinfo[25];
   int objdraw_cur_idx = 0;
   void (*fptr_wi)(int, int, int, UBYTE *);
   PATH_EDIT_WIN_S *pwin = &glb_ds1[ds1_idx].path_edit_win;
   double perf_total_start_ms, perf_section_start_ms, perf_call_start_ms;

   z = ZM_11; /* Always use 1:1 bitmaps — GPU scales at draw time */
   perf_total_start_ms = render_perf_now_ms();
   perf_section_start_ms = render_perf_now_ms();
   a5_clear(glb_ds1edit.screen_buff);
   render_perf_add(
       &glb_render_perf_stats.clear_ms_total,
       &glb_render_perf_stats.clear_ms_max,
       render_perf_now_ms() - perf_section_start_ms);

   // handle palette
   perf_section_start_ms = render_perf_now_ms();
   if (glb_ds1edit.cmd_line.force_pal_num == -1)
   {
      int cur_pal = palette_resolve_index(glb_ds1[ds1_idx].txt_act,
                                          glb_ds1[ds1_idx].act);
      if (wpreview_old_pal != cur_pal)
      {
         wpreview_old_pal = cur_pal;
         a5_current_palette = &glb_ds1edit.vga_pal[wpreview_old_pal];
         if (render_select_active() != DS1EDIT_RENDERER_SOFTWARE)
            dt1_rebuild_bitmaps_from_cache(a5_current_palette);
      }
   }
   else
   {
      // use force_pal value for palette
      if (wpreview_old_pal != glb_ds1edit.cmd_line.force_pal_num - 1)
      {
         wpreview_old_pal = glb_ds1edit.cmd_line.force_pal_num - 1;
         a5_current_palette = &glb_ds1edit.vga_pal[wpreview_old_pal];
         if (render_select_active() != DS1EDIT_RENDERER_SOFTWARE)
            dt1_rebuild_bitmaps_from_cache(a5_current_palette);
      }
   }
   render_perf_add(
       &glb_render_perf_stats.palette_ms_total,
       &glb_render_perf_stats.palette_ms_max,
       render_perf_now_ms() - perf_section_start_ms);

   // which tile is under the mouse ?
   perf_section_start_ms = render_perf_now_ms();
   mouse_to_tile(ds1_idx, &cx, &cy);
   if (glb_ds1edit.mode == MOD_T)
   {
      if (cx < 0)
         cx = 0;
      else if (cx >= glb_ds1[ds1_idx].width)
         cx = glb_ds1[ds1_idx].width - 1;
      if (cy < 0)
         cy = 0;
      else if (cy >= glb_ds1[ds1_idx].height)
         cy = glb_ds1[ds1_idx].height - 1;
   }
   else
   {
      // the 2 folowing lines... maybe because floors are not
      // displayed at the same height of walls ?
      // ... then why in TILE mode it's ok ? weird.
      cx -= 2;
      cy += 2;

      // restrict the range only if NOT in paths editing mode
      // (paths can be out of the ds1 borders)
      if (glb_ds1edit.mode != MOD_P)
      {
         if (cx < 0)
            cx = 0;
         else if (cx >= glb_ds1[ds1_idx].width * 5 - 1)
            cx = glb_ds1[ds1_idx].width * 5 - 1;
         if (cy < 0)
            cy = 0;
         else if (cy >= glb_ds1[ds1_idx].height * 5 - 1)
            cy = glb_ds1[ds1_idx].height * 5 - 1;
      }
   }
   render_perf_add(
       &glb_render_perf_stats.mouse_ms_total,
       &glb_render_perf_stats.mouse_ms_max,
       render_perf_now_ms() - perf_section_start_ms);

   // update objects animation, only if in 'running' animation mode
   perf_section_start_ms = render_perf_now_ms();
   if (glb_ds1[ds1_idx].animations_layer_mask == 1)
   {
      wpreview_obj_animate();
   }
   render_perf_add(
       &glb_render_perf_stats.obj_anim_ms_total,
       &glb_render_perf_stats.obj_anim_ms_max,
       render_perf_now_ms() - perf_section_start_ms);

   wpreview_get_visible_tile_bounds(
       ds1_idx,
       &min_tile_x,
       &max_tile_x,
       &min_tile_y,
       &max_tile_y);

   // Pre-set target bitmap for ALL rendering — avoids thousands of FBO rebinds.
   // All a5_draw_* helpers use a5_begin/end_target_bitmap which skip the switch
   // when the target is already correct.
   al_set_target_bitmap(glb_ds1edit.screen_buff);

   if (render_select_active() == DS1EDIT_RENDERER_SOFTWARE)
   {
      wpreview_compose_software(ds1_idx, cx, cy);
      goto overlays;
   }

   // Pass 1: Base terrain (lower walls, floors, tile shadows)
   perf_section_start_ms = render_perf_now_ms();
   for (y = min_tile_y; y <= max_tile_y; y++)
   {
      base_x = y * -glb_ds1[ds1_idx].tile_w / 2;
      base_y = y * glb_ds1[ds1_idx].tile_h / 2;
      for (x = min_tile_x; x <= max_tile_x; x++)
      {
         select = FALSE;
         if ((glb_ds1edit.mode == MOD_T) && (x == cx) && (y == cy))
            select = TRUE;
         mx = base_x + x * glb_ds1[ds1_idx].tile_w / 2;
         my = base_y + x * glb_ds1[ds1_idx].tile_h / 2;
         if ((mx >= glb_ds1edit.win_preview.x0 - glb_ds1[ds1_idx].tile_w) &&
             (mx < glb_ds1edit.win_preview.x0 + glb_ds1edit.win_preview.w) &&
             (my >= glb_ds1edit.win_preview.y0 - glb_ds1[ds1_idx].tile_h * 2) &&
             (my < glb_ds1edit.win_preview.y0 + glb_ds1edit.win_preview.h + glb_ds1[ds1_idx].tile_h * 2))
         {
            perf_call_start_ms = render_perf_now_ms();
            wpreview_draw_w(ds1_idx, x, y, mx, my, z, select, FALSE); // lower walls
            render_perf_add(
                &glb_render_perf_stats.loop_1a_w_ms_total,
                &glb_render_perf_stats.loop_1a_w_ms_max,
                render_perf_now_ms() - perf_call_start_ms);
            perf_call_start_ms = render_perf_now_ms();
            wpreview_draw_f(ds1_idx, x, y, mx, my, z, select); // floors
            render_perf_add(
                &glb_render_perf_stats.loop_1a_f_ms_total,
                &glb_render_perf_stats.loop_1a_f_ms_max,
                render_perf_now_ms() - perf_call_start_ms);
            perf_call_start_ms = render_perf_now_ms();
            wpreview_draw_s(ds1_idx, x, y, mx, my, z, select); // shadows of dt1
            render_perf_add(
                &glb_render_perf_stats.loop_1a_s_ms_total,
                &glb_render_perf_stats.loop_1a_s_ms_max,
                render_perf_now_ms() - perf_call_start_ms);
         }
      }
   }
   render_perf_add(
       &glb_render_perf_stats.loop_1a_ms_total,
       &glb_render_perf_stats.loop_1a_ms_max,
       render_perf_now_ms() - perf_section_start_ms);

   // Pass 2: Object shadows (uses tinted drawing)
   perf_section_start_ms = render_perf_now_ms();
   objdraw_cur_idx = 0;
   for (y = min_tile_y; y <= max_tile_y; y++)
   {
      base_x = y * -glb_ds1[ds1_idx].tile_w / 2;
      base_y = y * glb_ds1[ds1_idx].tile_h / 2;
      for (x = min_tile_x; x <= max_tile_x; x++)
      {
         select = FALSE;
         if ((glb_ds1edit.mode == MOD_T) && (x == cx) && (y == cy))
            select = TRUE;
         mx = base_x + x * glb_ds1[ds1_idx].tile_w / 2;
         my = base_y + x * glb_ds1[ds1_idx].tile_h / 2;
         if ((mx >= glb_ds1edit.win_preview.x0 - glb_ds1[ds1_idx].tile_w) &&
             (mx < glb_ds1edit.win_preview.x0 + glb_ds1edit.win_preview.w) &&
             (my >= glb_ds1edit.win_preview.y0 - glb_ds1[ds1_idx].tile_h * 2) &&
             (my < glb_ds1edit.win_preview.y0 + glb_ds1edit.win_preview.h + glb_ds1[ds1_idx].tile_h * 2))
         {
            // shadows of objects
            if (glb_ds1[ds1_idx].animations_layer_mask)
               wpreview_draw_obj_tile_shad(ds1_idx, x, y, &objdraw_cur_idx);
         }
      }
   }
   render_perf_add(
       &glb_render_perf_stats.loop_1b_ms_total,
       &glb_render_perf_stats.loop_1b_ms_max,
       render_perf_now_ms() - perf_section_start_ms);

   // Pass 3: Objects behind walls (orderflag=1)
   perf_section_start_ms = render_perf_now_ms();
   objdraw_cur_idx = 0;
   if (glb_ds1[ds1_idx].animations_layer_mask)
   {
      for (y = min_tile_y; y <= max_tile_y; y++)
      {
         base_x = y * -glb_ds1[ds1_idx].tile_w / 2;
         base_y = y * glb_ds1[ds1_idx].tile_h / 2;
         for (x = min_tile_x; x <= max_tile_x; x++)
         {
            select = FALSE;
            if ((glb_ds1edit.mode == MOD_T) && (x == cx) && (y == cy))
               select = TRUE;
            mx = base_x + x * glb_ds1[ds1_idx].tile_w / 2;
            my = base_y + x * glb_ds1[ds1_idx].tile_h / 2;
            if ((mx >= glb_ds1edit.win_preview.x0 - glb_ds1[ds1_idx].tile_w) &&
                (mx < glb_ds1edit.win_preview.x0 + glb_ds1edit.win_preview.w) &&
                (my >= glb_ds1edit.win_preview.y0 - glb_ds1[ds1_idx].tile_h * 2) &&
                (my < glb_ds1edit.win_preview.y0 + glb_ds1edit.win_preview.h + glb_ds1[ds1_idx].tile_h * 2))
            {
               wpreview_draw_obj_tile_1(ds1_idx, x, y, &objdraw_cur_idx);
            }
         }
      }
   }
   render_perf_add(
       &glb_render_perf_stats.loop_2_ms_total,
       &glb_render_perf_stats.loop_2_ms_max,
       render_perf_now_ms() - perf_section_start_ms);

   // Tile grid overlay (if configured to draw between floors and walls)
   if (glb_ds1edit.display_tile_grid == TG_OVERFLOOR)
      if (glb_ds1edit.display_tile_grid == TG_OVERFLOOR)
         wpreview_draw_tile_grid(ds1_idx);

   // Pass 4: Upper walls + objects in front (orderflag 0/2)
   perf_section_start_ms = render_perf_now_ms();
   objdraw_cur_idx = 0;
   for (y = min_tile_y; y <= max_tile_y; y++)
   {
      base_x = y * -glb_ds1[ds1_idx].tile_w / 2;
      base_y = y * glb_ds1[ds1_idx].tile_h / 2;
      for (x = min_tile_x; x <= max_tile_x; x++)
      {
         select = FALSE;
         if ((glb_ds1edit.mode == MOD_T) && (x == cx) && (y == cy))
            select = TRUE;
         mx = base_x + x * glb_ds1[ds1_idx].tile_w / 2;
         my = base_y + x * glb_ds1[ds1_idx].tile_h / 2;
         if ((mx >= glb_ds1edit.win_preview.x0 - glb_ds1[ds1_idx].tile_w) &&
             (mx < glb_ds1edit.win_preview.x0 + glb_ds1edit.win_preview.w) &&
             (my >= glb_ds1edit.win_preview.y0 - glb_ds1[ds1_idx].tile_h * 2) &&
             (my < glb_ds1edit.win_preview.y0 + glb_ds1edit.win_preview.h + glb_ds1[ds1_idx].tile_h * 2))
         {
            perf_call_start_ms = render_perf_now_ms();
            wpreview_draw_w(ds1_idx, x, y, mx, my, z, select, TRUE); // upper walls
            render_perf_add(
                &glb_render_perf_stats.loop_3_w_ms_total,
                &glb_render_perf_stats.loop_3_w_ms_max,
                render_perf_now_ms() - perf_call_start_ms);

            // objects of this tile
            if (glb_ds1[ds1_idx].animations_layer_mask)
            {
               perf_call_start_ms = render_perf_now_ms();
               wpreview_draw_obj_tile_0_2(ds1_idx, x, y, &objdraw_cur_idx);
               render_perf_add(
                   &glb_render_perf_stats.loop_3_obj_ms_total,
                   &glb_render_perf_stats.loop_3_obj_ms_max,
                   render_perf_now_ms() - perf_call_start_ms);
            }
         }
      }
   }
   render_perf_add(
       &glb_render_perf_stats.loop_3_ms_total,
       &glb_render_perf_stats.loop_3_ms_max,
       render_perf_now_ms() - perf_section_start_ms);

   // Pass 5: Roofs
   perf_section_start_ms = render_perf_now_ms();
   for (y = min_tile_y; y <= max_tile_y; y++)
   {
      base_x = y * -glb_ds1[ds1_idx].tile_w / 2;
      base_y = y * glb_ds1[ds1_idx].tile_h / 2;
      for (x = min_tile_x; x <= max_tile_x; x++)
      {
         select = FALSE;
         if ((glb_ds1edit.mode == MOD_T) && (x == cx) && (y == cy))
            select = TRUE;
         mx = base_x + x * glb_ds1[ds1_idx].tile_w / 2;
         my = base_y + x * glb_ds1[ds1_idx].tile_h / 2;
         if ((mx >= glb_ds1edit.win_preview.x0 - glb_ds1[ds1_idx].tile_w) &&
             (mx < glb_ds1edit.win_preview.x0 + glb_ds1edit.win_preview.w) &&
             (my >= glb_ds1edit.win_preview.y0 - glb_ds1[ds1_idx].tile_h * 2) &&
             (my < glb_ds1edit.win_preview.y0 + glb_ds1edit.win_preview.h + glb_ds1[ds1_idx].tile_h * 2))
         {
            wpreview_draw_r(ds1_idx, x, y, mx, my, z, select); // roofs
         }
      }
   }
   render_perf_add(
       &glb_render_perf_stats.loop_4_ms_total,
       &glb_render_perf_stats.loop_4_ms_max,
       render_perf_now_ms() - perf_section_start_ms);

   // Pass 6: Special tiles — orientation 10/11 (optional)
   perf_section_start_ms = render_perf_now_ms();
   if (glb_ds1[ds1_idx].special_layer_mask)
   {
      for (y = min_tile_y; y <= max_tile_y; y++)
      {
         base_x = y * -glb_ds1[ds1_idx].tile_w / 2;
         base_y = y * glb_ds1[ds1_idx].tile_h / 2;
         for (x = min_tile_x; x <= max_tile_x; x++)
         {
            select = FALSE;
            if ((glb_ds1edit.mode == MOD_T) && (x == cx) && (y == cy))
               select = TRUE;
            mx = base_x + x * glb_ds1[ds1_idx].tile_w / 2;
            my = base_y + x * glb_ds1[ds1_idx].tile_h / 2;
            if ((mx >= glb_ds1edit.win_preview.x0 - glb_ds1[ds1_idx].tile_w) &&
                (mx < glb_ds1edit.win_preview.x0 + glb_ds1edit.win_preview.w) &&
                (my >= glb_ds1edit.win_preview.y0 - glb_ds1[ds1_idx].tile_h * 2) &&
                (my < glb_ds1edit.win_preview.y0 + glb_ds1edit.win_preview.h + glb_ds1[ds1_idx].tile_h * 2))
            {
               wpreview_draw_sp(ds1_idx, x, y, mx, my, z, select); // special
            }
         }
      }
   }
   render_perf_add(
       &glb_render_perf_stats.loop_5_ms_total,
       &glb_render_perf_stats.loop_5_ms_max,
       render_perf_now_ms() - perf_section_start_ms);

overlays:
   // Pass 7: Walkable info overlay (optional debug view)
   perf_section_start_ms = render_perf_now_ms();
   switch (glb_ds1[ds1_idx].walkable_layer_mask)
   {
   case 1:
      fptr_wi = wpreview_draw_simple_wi;
      break;
   case 2:
      fptr_wi = wpreview_draw_wi;
      break;
   default:
      fptr_wi = NULL;
   }
   if (fptr_wi != NULL)
   {
      for (y = min_tile_y; y <= max_tile_y; y++)
      {
         base_x = y * -glb_ds1[ds1_idx].tile_w / 2;
         base_y = y * glb_ds1[ds1_idx].tile_h / 2;
         for (x = min_tile_x; x <= max_tile_x; x++)
         {
            mx = base_x + x * glb_ds1[ds1_idx].tile_w / 2;
            if ((mx >= glb_ds1edit.win_preview.x0 - glb_ds1[ds1_idx].tile_w) &&
                (mx < glb_ds1edit.win_preview.x0 + glb_ds1edit.win_preview.w))
            {
               my = base_y + x * glb_ds1[ds1_idx].tile_h / 2;
               if ((my >= glb_ds1edit.win_preview.y0 - glb_ds1[ds1_idx].tile_h) &&
                   (my < glb_ds1edit.win_preview.y0 + glb_ds1edit.win_preview.h))
               {
                  misc_search_walk_infos(ds1_idx, x, y, walkinfo);
                  fptr_wi(mx, my, z, walkinfo);
               }
            }
         }
      }
   }
   render_perf_add(
       &glb_render_perf_stats.loop_6_ms_total,
       &glb_render_perf_stats.loop_6_ms_max,
       render_perf_now_ms() - perf_section_start_ms);

   // tile grid : if over floor and walls, draw it now
   if (glb_ds1edit.display_tile_grid == TG_OVERWALL)
      wpreview_draw_tile_grid(ds1_idx);

   // mouse floor cursor
   perf_section_start_ms = render_perf_now_ms();
   if (glb_ds1edit.mode == MOD_T)
   {
      // tile cursor
      dx = (cy * -glb_ds1[ds1_idx].tile_w / 2) + (cx * glb_ds1[ds1_idx].tile_w / 2);
      dy = (cy * glb_ds1[ds1_idx].tile_h / 2) + (cx * glb_ds1[ds1_idx].tile_h / 2);

      x1 = dx - glb_ds1edit.win_preview.x0;
      x2 = x1 + glb_ds1[ds1_idx].tile_w / 2 - 1;
      x3 = x1 + glb_ds1[ds1_idx].tile_w / 2;
      x4 = x1 + glb_ds1[ds1_idx].tile_w - 1;

      y1 = dy - glb_ds1edit.win_preview.y0;
      y2 = y1 + glb_ds1[ds1_idx].tile_h / 2 - 1;
      y3 = y1 + glb_ds1[ds1_idx].tile_h - 2;

      wpreview_draw_line(x1, y2, x2, y1, 129);
      wpreview_draw_line(x3, y1, x4, y2, 129);
      wpreview_draw_line(x3, y3, x4, y2, 129);
      wpreview_draw_line(x1, y2, x2, y3, 129);
   }
   else // if (glb_ds1edit.mode != MOD_L)
   {
      // sub-cell cursor

      // invert the change
      cx += 2;
      cy -= 2;

      // compute the pixels position
      dx = (cy * -glb_ds1[ds1_idx].tile_w / 10) + (cx * glb_ds1[ds1_idx].tile_w / 10);
      dy = (cy * glb_ds1[ds1_idx].tile_h / 10) + (cx * glb_ds1[ds1_idx].tile_h / 10);

      // redo it
      cx -= 2;
      cy += 2;

      x1 = dx - glb_ds1edit.win_preview.x0;
      x2 = x1 + glb_ds1[ds1_idx].tile_w / 10 - 1;
      x3 = x1 + glb_ds1[ds1_idx].tile_w / 10;
      x4 = x1 + glb_ds1[ds1_idx].tile_w / 5 - 1;

      y1 = dy - glb_ds1edit.win_preview.y0;
      y2 = y1 + glb_ds1[ds1_idx].tile_h / 10 - 1;
      y3 = y1 + glb_ds1[ds1_idx].tile_h / 5 - 2;

      wpreview_draw_line(x1, y2, x2, y1, 129);
      wpreview_draw_line(x3, y1, x4, y2, 129);
      wpreview_draw_line(x3, y3, x4, y2, 129);
      wpreview_draw_line(x1, y2, x2, y3, 129);
   }
   render_perf_add(
       &glb_render_perf_stats.cursor_ms_total,
       &glb_render_perf_stats.cursor_ms_max,
       render_perf_now_ms() - perf_section_start_ms);

   // objects outside the map (not reached by the tile passes)
   wpreview_draw_oob_objects(ds1_idx);

   // npc paths
   perf_section_start_ms = render_perf_now_ms();
   if (glb_ds1edit.mode == MOD_P)
      wpreview_draw_paths_1obj(ds1_idx, pwin->obj_idx);
   else if (glb_ds1[ds1_idx].paths_layer_mask)
      wpreview_draw_paths(ds1_idx);
   render_perf_add(
       &glb_render_perf_stats.paths_ms_total,
       &glb_render_perf_stats.paths_ms_max,
       render_perf_now_ms() - perf_section_start_ms);

   // objects infos
   perf_section_start_ms = render_perf_now_ms();
   if (glb_ds1edit.mode == MOD_O)
   {
      editobj_draw_obj_lab(ds1_idx, TRUE);
      editobj_draw_obj_lab(ds1_idx, FALSE);
      if (glb_ds1[ds1_idx].draw_edit_obj)
         editobj_draw_edit_obj(ds1_idx);
   }
   else if (glb_ds1[ds1_idx].objects_layer_mask != OL_NONE)
      wpreview_draw_objects(ds1_idx);
   render_perf_add(
       &glb_render_perf_stats.obj_info_ms_total,
       &glb_render_perf_stats.obj_info_ms_max,
       render_perf_now_ms() - perf_section_start_ms);

   // path infos window
   perf_section_start_ms = render_perf_now_ms();
   if (glb_ds1edit.mode == MOD_P)
   {
      editpath_draw(ds1_idx, a5_mouse_x, a5_mouse_y, a5_mouse_b, cx, cy);
   }
   render_perf_add(
       &glb_render_perf_stats.path_info_ms_total,
       &glb_render_perf_stats.path_info_ms_max,
       render_perf_now_ms() - perf_section_start_ms);

   // help window for accurate sub-tile flags
   perf_section_start_ms = render_perf_now_ms();
   if ((glb_ds1[ds1_idx].walkable_layer_mask == 2) &&
       (glb_ds1[ds1_idx].subtile_help_display))
   {
      x1 = al_get_bitmap_width(glb_ds1edit.screen_buff) - al_get_bitmap_width(glb_ds1edit.subtile_help) - 10;
      x2 = x1 + al_get_bitmap_width(glb_ds1edit.subtile_help);
      y1 = al_get_bitmap_height(glb_ds1edit.screen_buff) - al_get_bitmap_height(glb_ds1edit.subtile_help) - 20;
      y2 = y1 + al_get_bitmap_height(glb_ds1edit.subtile_help);
      wpreview_blit_region(glb_ds1edit.subtile_help,
                           0, 0, x1, y1, x2, y2);
      wpreview_draw_rect(x1 - 1, y1 - 1, x2 + 1, y2 + 1, 255);
   }
   render_perf_add(
       &glb_render_perf_stats.help_ms_total,
       &glb_render_perf_stats.help_ms_max,
       render_perf_now_ms() - perf_section_start_ms);

   // make up & bottom border black, with white line
   perf_section_start_ms = render_perf_now_ms();
   if (glb_ds1edit.show_2nd_row == TRUE)
   {
      wpreview_draw_rectfill(0, 0, glb_config.screen.width, 19, 0);
      wpreview_draw_hline(0, 9, glb_config.screen.width, 29);
      wpreview_draw_hline(0, 20, glb_config.screen.width, 255);

      // 2nd row datas
      wpreview_textprintf(0, 11, 255, "Set:");
      wpreview_textprintf(32, 11, 109, "%i", glb_ds1edit.ds1_group_idx + 1);

      wpreview_textprintf(65, 11, 255, "Ds1Index:");
      wpreview_textprintf(137, 11, 109, "%i", ds1_idx + 1);

      wpreview_textprintf(175, 11, 255, "File:");
      wpreview_textprintf(215, 11, 109, "%s", glb_ds1[ds1_idx].name);
   }
   else
   {
      wpreview_draw_rectfill(0, 0, glb_config.screen.width, 8, 0);
      wpreview_draw_hline(0, 9, glb_config.screen.width, 255);
   }

   // bottom row background
   wpreview_draw_rectfill(0, glb_config.screen.height - 9, glb_config.screen.width, glb_config.screen.height, 0);
   wpreview_draw_hline(0, glb_config.screen.height - 10, glb_config.screen.width, 255);

   // layers toggle

   // floor layers (F1, F2)
   for (i = 0; i < glb_ds1[ds1_idx].floor_num; i++)
   {
      if (glb_ds1[ds1_idx].floor_layer_mask[i] == 0)
         wpreview_textprintf(20 * i, 0, 98, "f%i", i + 1);
      else
         wpreview_textprintf(20 * i, 0, 132, "f%i", i + 1);
   }

   // animation layer (F3)
   switch (glb_ds1[ds1_idx].animations_layer_mask)
   {
   case 0:
      wpreview_textprintf(50, 0, 98, "anims");
      break;

   case 1:
      wpreview_textprintf(50, 0, 132, "anims");
      break;

   default:
      wpreview_textprintf(50, 0, 108, "anims");
      break;
   }

   // objects layer (F4)
   switch (glb_ds1[ds1_idx].objects_layer_mask)
   {
   case OL_NONE:
      wpreview_textprintf(100, 0, 98, "obj");
      break;

   case OL_TYPEID:
      wpreview_textprintf(100, 0, 210, "obj");
      break;

   case OL_SPEED:
      wpreview_textprintf(100, 0, 108, "obj");
      break;

   case OL_DESC:
      wpreview_textprintf(100, 0, 132, "obj");
      break;

   default:
      break;
   }

   // drawing order for special tiles (F9)
   switch (glb_ds1[ds1_idx].special_layer_mask)
   {
   case 0:
      wpreview_textprintf(240, 0, 98, "spl");
      break;

   default:
      wpreview_textprintf(240, 0, 132, "spl");
      break;
   }

   // wall layers (F5, F6, F7 F8)
   for (i = 0; i < glb_ds1[ds1_idx].wall_num; i++)
   {
      if (glb_ds1[ds1_idx].wall_layer_mask[i] == 0)
         wpreview_textprintf(140 + 20 * i, 0, 98, "w%i", i + 1);
      else
         wpreview_textprintf(140 + 20 * i, 0, 132, "w%i", i + 1);
   }

   // paths layer (F10)
   if (glb_ds1[ds1_idx].paths_layer_mask == 0)
      wpreview_textprintf(280, 0, 98, "path");
   else
      wpreview_textprintf(280, 0, 132, "path");

   // shadow layer (F11)
   switch (glb_ds1[ds1_idx].shadow_layer_mask[0])
   {
   case 1:
      wpreview_textprintf(340, 0, 210, "shad");
      break;

   case 2:
      wpreview_textprintf(340, 0, 255, "shad");
      break;

   case 3:
      wpreview_textprintf(340, 0, 132, "shad");
      break;

   default:
      wpreview_textprintf(340, 0, 98, "shad");
      break;
   }

   // other infos

   // zoom (+, -)
   wpreview_textprintf(390, 0, 255, "zoom=%i:%i",
                       glb_ds1[ds1_idx].height_mul, glb_ds1[ds1_idx].height_div);

   // gamma (F12)
   wpreview_textprintf(490, 0, 255, "gamma=%s",
                       glb_gamma_str[glb_ds1edit.cur_gamma].str);

   // the map renderer in use (renderer = in the INI; auto shows its choice)
   wpreview_textprintf(582, 0, 255, "%s",
                       render_select_hud_label(glb_config.renderer, render_select_active()));

   // ds1 file name
   wpreview_textprintf(674, 0, 109, "%s",
                       glb_ds1[ds1_idx].filename);

   // cell coordinates
   if (glb_ds1edit.mode == MOD_T)
   {
      // mode Tiles, 1 cell = 1 Tile
      wpreview_textprintf(
          0, glb_config.screen.height - 8, 255,
          "Cell (%3i, %3i)",
          cx, cy);
   }
   else
   {
      // mode Objects or Paths, 1 cell = 1 sub-Tile
      wpreview_textprintf(
          0, glb_config.screen.height - 8, 255,
          "Sub-Cell (%3i, %3i)",
          cx, cy);
   }

   // frames per second
   wpreview_textprintf(
       glb_config.screen.width - 80, 0, 255,
       "  fps=%i",
       glb_ds1edit.cmd_line.deterministic ? 0 : glb_ds1edit.old_fps);

   // refresh rate
   wpreview_textprintf(
       glb_config.screen.width - 168, glb_config.screen.height - 8,
       92,
       "%iHz",
       glb_ds1edit.current_refresh_rate);

   // current number of objects / max number of objects
   wpreview_textprintf(
       200, glb_config.screen.height - 8,
       92,
       "[Objects : %ld / %ld]",
       glb_ds1[ds1_idx].obj_num,
       glb_ds1[ds1_idx].current_obj_max);

   // active project (when one is open); sits between [Objects] and Mode
   if (glb_project.is_open)
   {
      wpreview_textprintf(
          420, glb_config.screen.height - 8,
          109,
          "Proj:%.40s",
          glb_project.name[0] ? glb_project.name : "<unnamed>");
   }

   // editing mode
   switch (glb_ds1edit.mode)
   {
   case MOD_T:
      mode = "Tiles  ";
      break;
   case MOD_O:
      mode = "Objects";
      break;
   case MOD_P:
      mode = "Paths  ";
      break;

   case MOD_L:
      if (glb_ds1edit.night_mode == 0)
         mode = "Night 1";
      else
         mode = "Night 2";
      break;

   default:
      mode = "?      ";
      break;
   }
   wpreview_textprintf(
       glb_config.screen.width - 112, glb_config.screen.height - 8, 255, "Mode :");
   wpreview_textprintf(
       glb_config.screen.width - 56, glb_config.screen.height - 8, 108, "%s", mode);

   if ((render_select_active() == DS1EDIT_RENDERER_SOFTWARE) && wpreview_sw_unavailable[0])
      wpreview_textprintf(
          0, glb_config.screen.height / 2, 98,
          "software compositor unavailable: %s", wpreview_sw_unavailable);

   /* The one-time present fallback, in the status line as well as stderr. */
   if ((render_select_active() == DS1EDIT_RENDERER_SOFTWARE) && (present_warning() != NULL))
      wpreview_textprintf(
          glb_config.screen.width - 400, glb_config.screen.height - 8, 98,
          "slow present (see stderr.txt)");
   render_perf_add(
       &glb_render_perf_stats.hud_ms_total,
       &glb_render_perf_stats.hud_ms_max,
       render_perf_now_ms() - perf_section_start_ms);

   // uncomment this part to understand the axis and
   // glb_ds1edit.win_preview.x0 (and y0) relations, at different zooms
   /*
      wpreview_textprintf(0, 40, 255, "prev x0, y0  = "
         "%i, %i", glb_ds1edit.win_preview.x0, glb_ds1edit.win_preview.y0);
      wpreview_draw_hline(0, - glb_ds1edit.win_preview.y0, glb_config.screen.width, 255);
      wpreview_draw_vline(- glb_ds1edit.win_preview.x0, 0, glb_config.screen.height, 255);
   */

   // draw screen
   perf_section_start_ms = render_perf_now_ms();
   misc_draw_screen(a5_mouse_x, a5_mouse_y);
   render_perf_add(
       &glb_render_perf_stats.present_ms_total,
       &glb_render_perf_stats.present_ms_max,
       render_perf_now_ms() - perf_section_start_ms);

   perf_section_start_ms = render_perf_now_ms();
   wpreview_reiinit_animated_floor(ds1_idx);
   render_perf_add(
       &glb_render_perf_stats.reinit_ms_total,
       &glb_render_perf_stats.reinit_ms_max,
       render_perf_now_ms() - perf_section_start_ms);

   render_perf_add(
       &glb_render_perf_stats.total_ms_total,
       &glb_render_perf_stats.total_ms_max,
       render_perf_now_ms() - perf_total_start_ms);
#ifdef DS1EDIT_PERF_LOG
   glb_render_perf_stats.frames++;
   if (glb_render_perf_stats.frames >= 30)
      render_perf_print_summary();

   // Per-frame perf log — writes directly to file (not stderr which has flush issues)
   {
      static FILE *_plog = NULL;
      static int _pframe = 0;
      static double _prev_clear = 0, _prev_pal = 0, _prev_1a = 0, _prev_1b = 0;
      static double _prev_3 = 0, _prev_4 = 0, _prev_present = 0;
      double frame_ms = render_perf_now_ms() - perf_total_start_ms;
      // Compute per-frame deltas from cumulative totals
      double d_clear = glb_render_perf_stats.clear_ms_total - _prev_clear;
      double d_pal = glb_render_perf_stats.palette_ms_total - _prev_pal;
      double d_1a = glb_render_perf_stats.loop_1a_ms_total - _prev_1a;
      double d_1b = glb_render_perf_stats.loop_1b_ms_total - _prev_1b;
      double d_3 = glb_render_perf_stats.loop_3_ms_total - _prev_3;
      double d_4 = glb_render_perf_stats.loop_4_ms_total - _prev_4;
      double d_present = glb_render_perf_stats.present_ms_total - _prev_present;
      _prev_clear = glb_render_perf_stats.clear_ms_total;
      _prev_pal = glb_render_perf_stats.palette_ms_total;
      _prev_1a = glb_render_perf_stats.loop_1a_ms_total;
      _prev_1b = glb_render_perf_stats.loop_1b_ms_total;
      _prev_3 = glb_render_perf_stats.loop_3_ms_total;
      _prev_4 = glb_render_perf_stats.loop_4_ms_total;
      _prev_present = glb_render_perf_stats.present_ms_total;
      _pframe++;
      if (_plog == NULL)
      {
         _plog = fopen("perf_log.csv", "w");
         if (_plog)
         {
            fprintf(_plog, "frame,time_s,total_ms,terrain_ms,present_ms,draw_calls,draw_total_ms,draw_max_ms,draw_avg_us,mem_draws,target_flags\n");
            fflush(_plog);
         }
      }
      if (_plog && _pframe <= 120)
      {
         double draw_avg_us = _draw_call_count > 0 ? (_draw_call_total_ms * 1000.0 / _draw_call_count) : 0;
         fprintf(_plog, "%d,%.3f,%.1f,%.2f,%.2f,%d,%.2f,%.3f,%.1f,%d,0x%x\n",
                 _pframe, al_get_time(), frame_ms,
                 d_1a, d_present,
                 _draw_call_count, _draw_call_total_ms, _draw_call_max_ms,
                 draw_avg_us, _draw_call_mem_count,
                 al_get_bitmap_flags(glb_ds1edit.screen_buff));
         fflush(_plog);
      }
      // Reset per-frame draw call stats
      _draw_call_count = 0;
      _draw_call_total_ms = 0;
      _draw_call_max_ms = 0;
      _draw_call_mem_count = 0;
   }
#endif /* DS1EDIT_PERF_LOG */
}

// ==========================================================================
// draw all tiles of this ds1
int wpreview_draw_tiles_big_screenshot(int ds1_idx)
{
   int x, y, base_x = 0, base_y = 0, mx, my;
   int cx, cy, z, x1, x2, y1, y2, select;
   static int old_pal = -1;
   UBYTE walkinfo[25];
   int objdraw_cur_idx = 0;
   void (*fptr_wi)(int, int, int, UBYTE *);
   PATH_EDIT_WIN_S *pwin = &glb_ds1[ds1_idx].path_edit_win;

   long minx, miny, maxx, maxy, tmpw, tmph;
   BLOCK_TABLE_S *bt_ptr;
   ALLEGRO_BITMAP *tmp_bmp;
   CELL_S_S *s_ptr;
   CELL_F_S *f_ptr;
   CELL_W_S *w_ptr;
   int n, t, bt_idx, dt1_idx, block_idx;
   int old_screen_width, old_screen_height,
       old_screen_x0, old_screen_y0;

   // some inits
   //
   // Only ZM_11 bitmaps exist -- see dt1_all_zoom_make -- and the draw path
   // scales them by height_mul/height_div in wpreview_draw_bitmap, exactly as
   // the interactive renderer does. Indexing block_zoom by cur_zoom found
   // nothing but NULLs at any other zoom, so the whole map came out 1x1.
   z = ZM_11;

   // init coordinates
   /* Sentinels for a running min/max. These were 0x7FFFFFFF / 0x80000000,
      which only behave as "highest" and "lowest" while long is 32 bits: under
      LP64 0x80000000 is +2147483648, so maxx/maxy started positive, no tile
      ever exceeded them, and the computed bounds came out nonsense --
      --headless has been failing with "empty map?" ever since. */
   minx = miny = LONG_MAX;
   maxx = maxy = LONG_MIN;

   // find coordinates
   for (y = 0; y < glb_ds1[ds1_idx].height; y++)
   {
      base_x = y * -glb_ds1[ds1_idx].tile_w / 2;
      base_y = y * glb_ds1[ds1_idx].tile_h / 2;
      for (x = 0; x < glb_ds1[ds1_idx].width; x++)
      {
         mx = base_x + x * glb_ds1[ds1_idx].tile_w / 2;
         my = base_y + x * glb_ds1[ds1_idx].tile_h / 2;

         // for all shadow layers of that tile
         t = (y * glb_ds1[ds1_idx].shadow_line) + (x * glb_ds1[ds1_idx].shadow_num);
         s_ptr = glb_ds1[ds1_idx].shadow_buff + t;
         for (n = 0; n < glb_ds1[ds1_idx].shadow_num; n++)
         {
            bt_idx = s_ptr[n].bt_idx; // index in block table

            if (s_ptr[n].prop4 & 0x80) // binary : 1000-0000
               bt_idx = -1;            // consider that tile as "unknown"

            if (bt_idx != -1)
            {
               bt_ptr = glb_ds1[ds1_idx].block_table + bt_idx; // pointer in block table

               if (bt_ptr->type != BT_SHADOW)
                  continue; // only shadows

               dt1_idx = bt_ptr->dt1_idx;
               block_idx = bt_ptr->block_idx;

               tmp_bmp = *(glb_dt1[dt1_idx].block_zoom[z] + block_idx);

               if (tmp_bmp == NULL)
                  continue;

               y1 = my -
                    bt_ptr->zero_line * glb_ds1[ds1_idx].height_mul / glb_ds1[ds1_idx].height_div;
               y1 += glb_ds1[ds1_idx].tile_h; // shadow, like walls, are lower than floors
                                              //    (and than roofs) by 80 pixels
               y2 = y1 + al_get_bitmap_height(tmp_bmp) *
                         glb_ds1[ds1_idx].height_mul / glb_ds1[ds1_idx].height_div;
               x1 = mx;
               x2 = x1 + al_get_bitmap_width(tmp_bmp) *
                         glb_ds1[ds1_idx].height_mul / glb_ds1[ds1_idx].height_div;
               if (x1 < minx)
                  minx = x1;
               if (x2 > maxx)
                  maxx = x2;
               if (y1 < miny)
                  miny = y1;
               if (y2 > maxy)
                  maxy = y2;
            }
         }

         // for all floor layers of that tile
         t = (y * glb_ds1[ds1_idx].floor_line) + (x * glb_ds1[ds1_idx].floor_num);
         f_ptr = glb_ds1[ds1_idx].floor_buff + t;
         for (n = 0; n < glb_ds1[ds1_idx].floor_num; n++)
         {
            bt_idx = f_ptr[n].bt_idx; // index in block table

            if (bt_idx != -1)
            {
               bt_ptr = glb_ds1[ds1_idx].block_table + bt_idx; // pointer in block table

               if ((bt_ptr->type != BT_STATIC) && (bt_ptr->type != BT_ANIMATED))
                  continue; // only floors

               dt1_idx = bt_ptr->dt1_idx;
               block_idx = bt_ptr->block_idx;

               tmp_bmp = *(glb_dt1[dt1_idx].block_zoom[z] + block_idx);

               if (tmp_bmp == NULL)
                  continue;

               y1 = my -
                    bt_ptr->zero_line * glb_ds1[ds1_idx].height_mul / glb_ds1[ds1_idx].height_div;
               y2 = y1 + al_get_bitmap_height(tmp_bmp) *
                         glb_ds1[ds1_idx].height_mul / glb_ds1[ds1_idx].height_div;
               x1 = mx;
               x2 = x1 + al_get_bitmap_width(tmp_bmp) *
                         glb_ds1[ds1_idx].height_mul / glb_ds1[ds1_idx].height_div;
               if (x1 < minx)
                  minx = x1;
               if (x2 > maxx)
                  maxx = x2;
               if (y1 < miny)
                  miny = y1;
               if (y2 > maxy)
                  maxy = y2;
            }
         }

         // for all wall layers of that tile
         t = (y * glb_ds1[ds1_idx].wall_line) + (x * glb_ds1[ds1_idx].wall_num);
         w_ptr = glb_ds1[ds1_idx].wall_buff + t;
         for (n = 0; n < glb_ds1[ds1_idx].wall_num; n++)
         {
            bt_idx = w_ptr[n].bt_idx; // index in block table

            if (bt_idx != -1)
            {
               bt_ptr = glb_ds1[ds1_idx].block_table + bt_idx; // pointer in block table

               if ((bt_ptr->type != BT_WALL_UP) &&
                   (bt_ptr->type != BT_WALL_DOWN) &&
                   (bt_ptr->type != BT_ROOF) &&
                   (bt_ptr->type != BT_SPECIAL) &&
                   (bt_ptr->type != BT_WALL_ANIMATED))
               {
                  continue; // only walls
               }

               dt1_idx = bt_ptr->dt1_idx;
               block_idx = bt_ptr->block_idx;

               tmp_bmp = *(glb_dt1[dt1_idx].block_zoom[z] + block_idx);

               if (tmp_bmp == NULL)
                  continue;

               y1 = my -
                    bt_ptr->zero_line * glb_ds1[ds1_idx].height_mul / glb_ds1[ds1_idx].height_div;
               y1 += glb_ds1[ds1_idx].tile_h; // shadow, like walls, are lower than floors
                                              //    (and than roofs) by 80 pixels
               y2 = y1 + al_get_bitmap_height(tmp_bmp) *
                         glb_ds1[ds1_idx].height_mul / glb_ds1[ds1_idx].height_div;
               x1 = mx;
               x2 = x1 + al_get_bitmap_width(tmp_bmp) *
                         glb_ds1[ds1_idx].height_mul / glb_ds1[ds1_idx].height_div;
               if (x1 < minx)
                  minx = x1;
               if (x2 > maxx)
                  maxx = x2;
               if (y1 < miny)
                  miny = y1;
               if (y2 > maxy)
                  maxy = y2;
            }
         }
      }
   }

   // deduce BIG screenshot dimensions
   tmpw = maxx - minx;
   tmph = maxy - miny;
   /*
      printf("bigscreenshot : (%i, %i) - (%i, %i) = %i * %i pixels\n",
             minx, miny, maxx, maxy, tmpw, tmph
      );
   */

   // make a temporary new screen buffer
   if ((tmpw <= 0) || (tmph <= 0))
      return -1;
   tmp_bmp = al_create_bitmap(tmpw, tmph);
   if (tmp_bmp == NULL)
      return -1;

   // swap it with the normal one
   glb_ds1edit.screen_buff = tmp_bmp;

   old_screen_width = glb_ds1edit.win_preview.w;
   old_screen_height = glb_ds1edit.win_preview.h;
   old_screen_x0 = glb_ds1edit.win_preview.x0;
   old_screen_y0 = glb_ds1edit.win_preview.y0;

   glb_ds1edit.win_preview.w = tmpw;
   glb_ds1edit.win_preview.h = tmph;
   glb_ds1edit.win_preview.x0 = minx;
   glb_ds1edit.win_preview.y0 = miny;
   glb_config.screen.width = tmpw;
   glb_config.screen.height = tmph;

   // let's go
   a5_clear(glb_ds1edit.screen_buff);
   al_set_target_bitmap(glb_ds1edit.screen_buff);

   // handle palette
   if (glb_ds1edit.cmd_line.force_pal_num == -1)
   {
      int cur_pal = palette_resolve_index(glb_ds1[ds1_idx].txt_act,
                                          glb_ds1[ds1_idx].act);
      if (old_pal != cur_pal)
      {
         old_pal = cur_pal;
         a5_current_palette = &glb_ds1edit.vga_pal[old_pal];
         dt1_rebuild_bitmaps_from_cache(a5_current_palette);
      }
   }
   else
   {
      // use force_pal value for palette
      if (old_pal != glb_ds1edit.cmd_line.force_pal_num - 1)
      {
         old_pal = glb_ds1edit.cmd_line.force_pal_num - 1;
         a5_current_palette = &glb_ds1edit.vga_pal[old_pal];
         dt1_rebuild_bitmaps_from_cache(a5_current_palette);
      }
   }

   // tile cursor under the mouse
   cx = cy = -1;

   // loop 1A : lower walls, floors, shadows of dt1
   for (y = 0; y < glb_ds1[ds1_idx].height; y++)
   {
      base_x = y * -glb_ds1[ds1_idx].tile_w / 2;
      base_y = y * glb_ds1[ds1_idx].tile_h / 2;
      for (x = 0; x < glb_ds1[ds1_idx].width; x++)
      {
         select = FALSE;
         if ((glb_ds1edit.mode == MOD_T) && (x == cx) && (y == cy))
            select = TRUE;
         mx = base_x + x * glb_ds1[ds1_idx].tile_w / 2;
         if ((mx >= glb_ds1edit.win_preview.x0 - glb_ds1[ds1_idx].tile_w) &&
             (mx < glb_ds1edit.win_preview.x0 + glb_ds1edit.win_preview.w))
         {
            my = base_y + x * glb_ds1[ds1_idx].tile_h / 2;
            wpreview_draw_w(ds1_idx, x, y, mx, my, z, select, FALSE); // lower walls
            wpreview_draw_f(ds1_idx, x, y, mx, my, z, select);        // floors
            wpreview_draw_s(ds1_idx, x, y, mx, my, z, select);        // shadows of dt1
         }
      }
   }

   // loop 1B : shadows of objects
   objdraw_cur_idx = 0;
   for (y = 0; y < glb_ds1[ds1_idx].height; y++)
   {
      base_x = y * -glb_ds1[ds1_idx].tile_w / 2;
      base_y = y * glb_ds1[ds1_idx].tile_h / 2;
      for (x = 0; x < glb_ds1[ds1_idx].width; x++)
      {
         select = FALSE;
         if ((glb_ds1edit.mode == MOD_T) && (x == cx) && (y == cy))
            select = TRUE;
         mx = base_x + x * glb_ds1[ds1_idx].tile_w / 2;
         if ((mx >= glb_ds1edit.win_preview.x0 - glb_ds1[ds1_idx].tile_w) &&
             (mx < glb_ds1edit.win_preview.x0 + glb_ds1edit.win_preview.w))
         {
            // shadows of objects
            if (glb_ds1[ds1_idx].animations_layer_mask)
               wpreview_draw_obj_tile_shad(ds1_idx, x, y, &objdraw_cur_idx);
         }
      }
   }

   // loop 2 : objects with orderflag set to 1 (optional)
   objdraw_cur_idx = 0;
   if (glb_ds1[ds1_idx].animations_layer_mask)
   {
      for (y = 0; y < glb_ds1[ds1_idx].height; y++)
      {
         base_x = y * -glb_ds1[ds1_idx].tile_w / 2;
         base_y = y * glb_ds1[ds1_idx].tile_h / 2;
         for (x = 0; x < glb_ds1[ds1_idx].width; x++)
         {
            select = FALSE;
            if ((glb_ds1edit.mode == MOD_T) && (x == cx) && (y == cy))
               select = TRUE;
            mx = base_x + x * glb_ds1[ds1_idx].tile_w / 2;
            if ((mx >= glb_ds1edit.win_preview.x0 - glb_ds1[ds1_idx].tile_w) &&
                (mx < glb_ds1edit.win_preview.x0 + glb_ds1edit.win_preview.w))
            {
               // objects of this tile
               wpreview_draw_obj_tile_1(ds1_idx, x, y, &objdraw_cur_idx);
            }
         }
      }
   }

   // loop 3 : upper walls, objects with orderflag set to 0 or 2
   objdraw_cur_idx = 0;
   for (y = 0; y < glb_ds1[ds1_idx].height; y++)
   {
      base_x = y * -glb_ds1[ds1_idx].tile_w / 2;
      base_y = y * glb_ds1[ds1_idx].tile_h / 2;
      for (x = 0; x < glb_ds1[ds1_idx].width; x++)
      {
         select = FALSE;
         if ((glb_ds1edit.mode == MOD_T) && (x == cx) && (y == cy))
            select = TRUE;
         mx = base_x + x * glb_ds1[ds1_idx].tile_w / 2;
         if ((mx >= glb_ds1edit.win_preview.x0 - glb_ds1[ds1_idx].tile_w) &&
             (mx < glb_ds1edit.win_preview.x0 + glb_ds1edit.win_preview.w))
         {
            my = base_y + x * glb_ds1[ds1_idx].tile_h / 2;
            wpreview_draw_w(ds1_idx, x, y, mx, my, z, select, TRUE); // upper walls

            // objects of this tile
            if (glb_ds1[ds1_idx].animations_layer_mask)
               wpreview_draw_obj_tile_0_2(ds1_idx, x, y, &objdraw_cur_idx);
         }
      }
   }

   // loop 4 : roofs
   for (y = 0; y < glb_ds1[ds1_idx].height; y++)
   {
      base_x = y * -glb_ds1[ds1_idx].tile_w / 2;
      base_y = y * glb_ds1[ds1_idx].tile_h / 2;
      for (x = 0; x < glb_ds1[ds1_idx].width; x++)
      {
         select = FALSE;
         if ((glb_ds1edit.mode == MOD_T) && (x == cx) && (y == cy))
            select = TRUE;
         mx = base_x + x * glb_ds1[ds1_idx].tile_w / 2;
         if ((mx >= glb_ds1edit.win_preview.x0 - glb_ds1[ds1_idx].tile_w) &&
             (mx < glb_ds1edit.win_preview.x0 + glb_ds1edit.win_preview.w))
         {
            my = base_y + x * glb_ds1[ds1_idx].tile_h / 2;
            wpreview_draw_r(ds1_idx, x, y, mx, my, z, select); // roofs
         }
      }
   }

   // loop 5 : special tiles (optional)
   if (glb_ds1[ds1_idx].special_layer_mask)
   {
      for (y = 0; y < glb_ds1[ds1_idx].height; y++)
      {
         base_x = y * -glb_ds1[ds1_idx].tile_w / 2;
         base_y = y * glb_ds1[ds1_idx].tile_h / 2;
         for (x = 0; x < glb_ds1[ds1_idx].width; x++)
         {
            select = FALSE;
            if ((glb_ds1edit.mode == MOD_T) && (x == cx) && (y == cy))
               select = TRUE;
            mx = base_x + x * glb_ds1[ds1_idx].tile_w / 2;
            if ((mx >= glb_ds1edit.win_preview.x0 - glb_ds1[ds1_idx].tile_w) &&
                (mx < glb_ds1edit.win_preview.x0 + glb_ds1edit.win_preview.w))
            {
               my = base_y + x * glb_ds1[ds1_idx].tile_h / 2;
               wpreview_draw_sp(ds1_idx, x, y, mx, my, z, select); // special
            }
         }
      }
   }

   // loop 6 : walkable infos (optional)
   switch (glb_ds1[ds1_idx].walkable_layer_mask)
   {
   case 1:
      fptr_wi = wpreview_draw_simple_wi;
      break;
   case 2:
      fptr_wi = wpreview_draw_wi;
      break;
   default:
      fptr_wi = NULL;
   }
   if (fptr_wi != NULL)
   {
      for (y = 0; y < glb_ds1[ds1_idx].height; y++)
      {
         base_x = y * -glb_ds1[ds1_idx].tile_w / 2;
         base_y = y * glb_ds1[ds1_idx].tile_h / 2;
         for (x = 0; x < glb_ds1[ds1_idx].width; x++)
         {
            mx = base_x + x * glb_ds1[ds1_idx].tile_w / 2;
            if ((mx >= glb_ds1edit.win_preview.x0 - glb_ds1[ds1_idx].tile_w) &&
                (mx < glb_ds1edit.win_preview.x0 + glb_ds1edit.win_preview.w))
            {
               my = base_y + x * glb_ds1[ds1_idx].tile_h / 2;
               if ((my >= glb_ds1edit.win_preview.y0 - glb_ds1[ds1_idx].tile_h) &&
                   (my < glb_ds1edit.win_preview.y0 + glb_ds1edit.win_preview.h))
               {
                  misc_search_walk_infos(ds1_idx, x, y, walkinfo);
                  fptr_wi(mx, my, z, walkinfo);
               }
            }
         }
      }
   }

   // tile grid
   if (glb_ds1edit.display_tile_grid == TRUE)
      wpreview_draw_tile_grid(ds1_idx);

   // objects outside the map (not reached by the tile passes)
   wpreview_draw_oob_objects(ds1_idx);

   // npc paths
   if (glb_ds1edit.mode == MOD_P)
      wpreview_draw_paths_1obj(ds1_idx, pwin->obj_idx);
   else if (glb_ds1[ds1_idx].paths_layer_mask)
      wpreview_draw_paths(ds1_idx);

   // objects infos
   if (glb_ds1edit.mode == MOD_O)
   {
      editobj_draw_obj_lab(ds1_idx, TRUE);
      editobj_draw_obj_lab(ds1_idx, FALSE);
      if (glb_ds1[ds1_idx].draw_edit_obj)
         editobj_draw_edit_obj(ds1_idx);
   }
   else if (glb_ds1[ds1_idx].objects_layer_mask != OL_NONE)
      wpreview_draw_objects(ds1_idx);

   // path infos window
   if (glb_ds1edit.mode == MOD_P)
   {
      editpath_draw(ds1_idx, a5_mouse_x, a5_mouse_y, a5_mouse_b, cx, cy);
   }

   // help window for accurate sub-tile flags
   if ((glb_ds1[ds1_idx].walkable_layer_mask == 2) &&
       (glb_ds1[ds1_idx].subtile_help_display))
   {
      x1 = al_get_bitmap_width(glb_ds1edit.screen_buff) - al_get_bitmap_width(glb_ds1edit.subtile_help) - 10;
      x2 = x1 + al_get_bitmap_width(glb_ds1edit.subtile_help);
      y1 = al_get_bitmap_height(glb_ds1edit.screen_buff) - al_get_bitmap_height(glb_ds1edit.subtile_help) - 20;
      y2 = y1 + al_get_bitmap_height(glb_ds1edit.subtile_help);
      wpreview_blit_region(glb_ds1edit.subtile_help,
                           0, 0, x1, y1, x2, y2);
      wpreview_draw_rect(x1 - 1, y1 - 1, x2 + 1, y2 + 1, 255);
   }

   glb_ds1edit.win_preview.w = old_screen_width;
   glb_ds1edit.win_preview.h = old_screen_height;
   glb_ds1edit.win_preview.x0 = old_screen_x0;
   glb_ds1edit.win_preview.y0 = old_screen_y0;
   glb_config.screen.width = old_screen_width;
   glb_config.screen.height = old_screen_height;

   return 0;
}

// ==========================================================================
// renderer = software, --headless: the whole map at the current zoom, indices
// composed into canvases, expanded through the act palette and saved.
// out_indices (may be NULL) also gets the indices and tags for
// scripts/equivalence/renderer_parity.py. Like the GPU big screenshot it draws
// the map and its labels, not the editor overlays that are off by default
// (walkable info, grid, paths, object info).
//
// A map up to map_sw_single_pass_budget() pixels is one canvas, one memory
// bitmap and al_save_bitmap (any image format). A larger one is composed in
// horizontal bands (map_sw_render_banded): each band is expanded into a small
// memory bitmap and appended to a streamed .bmp and .idx, so the full image
// never exists in memory. DS1EDIT_SW_BAND_PIXELS=<n>[,<band>] forces banding with n
// pixels per band, for testing the banded path on a small map.
// Returns 0 on success, -1 on failure with wpreview_sw_shot_error() saying why.
static char wpreview_sw_error[3000];   /* may name two outputs and their kept parts */

const char *wpreview_sw_shot_error(void)
{
   return wpreview_sw_error[0] ? wpreview_sw_error : "unknown error";
}

static int wpreview_sw_fail(const char *fmt, ...)
{
   va_list ap;

   va_start(ap, fmt);
   vsnprintf(wpreview_sw_error, sizeof(wpreview_sw_error), fmt, ap);
   va_end(ap);
   return -1;
}

static int wpreview_sw_has_bmp_extension(const char *path)
{
   size_t n = (path != NULL) ? strlen(path) : 0;

   return (n >= 4) && (stricmp(path + n - 4, ".bmp") == 0);
}

typedef struct SW_SHOT_BANDS
{
   ALLEGRO_BITMAP    *bmp;           /* memory, ABGR_8888_LE, w x band_h */
   BMP_STREAM         bmpw;
   DS1_CANVAS_DUMP    idx;
   int                want_idx;
   const RGBA_PALETTE *pal;
   int                rows_written;
} SW_SHOT_BANDS;

static int wpreview_sw_band_out(const DS1_CANVAS *band, int32_t y_off, void *user)
{
   SW_SHOT_BANDS *sb = (SW_SHOT_BANDS *) user;
   ALLEGRO_LOCKED_REGION *lr;
   int i, ok;

   (void) y_off;
   if (present_canvas_to_bitmap(sb->bmp, band, sb->pal) <= 0)
      return 0;
   al_set_target_bitmap(sb->bmp);
   for (i = 0; i < map_sw_text_count(); i++)
   {
      const MAP_SW_TEXT *t = map_sw_text_at(i);
      wpreview_textprintf(t->x, t->y, t->color, "%s", t->text);
   }
   al_set_target_bitmap(NULL);
   lr = al_lock_bitmap_region(sb->bmp, 0, 0, band->w, band->h,
                              ALLEGRO_PIXEL_FORMAT_ABGR_8888_LE, ALLEGRO_LOCK_READONLY);
   if (lr == NULL)
      return 0;
   ok = bmp_stream_rows(&sb->bmpw, (const uint8_t *) lr->data, band->h, (size_t) lr->pitch);
   al_unlock_bitmap(sb->bmp);
   if (ok && sb->want_idx)
      ok = canvas_dump_band(&sb->idx, band);
   sb->rows_written += band->h;
   return ok;
}

/* An ALLEGRO_FILE over a C FILE *, so al_save_bitmap_f() writes a part file
   opened by core/file_replace, with the same path decoding as the move that
   publishes it (Allegro's own al_fopen reads every path as UTF-8). */
static FILE *wpreview_cf(ALLEGRO_FILE *f) { return (FILE *) al_get_file_userdata(f); }
static void *wpreview_cf_open(const char *path, const char *mode)
{
   (void) path;
   (void) mode;
   return NULL;                                 /* handles come from al_create_file_handle */
}
static bool wpreview_cf_close(ALLEGRO_FILE *f) { return fclose(wpreview_cf(f)) == 0; }
static size_t wpreview_cf_read(ALLEGRO_FILE *f, void *p, size_t n)
{
   return fread(p, 1, n, wpreview_cf(f));
}
static size_t wpreview_cf_write(ALLEGRO_FILE *f, const void *p, size_t n)
{
   return fwrite(p, 1, n, wpreview_cf(f));
}
static bool wpreview_cf_flush(ALLEGRO_FILE *f) { return fflush(wpreview_cf(f)) == 0; }
static int64_t wpreview_cf_tell(ALLEGRO_FILE *f) { return (int64_t) ftell(wpreview_cf(f)); }
static bool wpreview_cf_seek(ALLEGRO_FILE *f, int64_t off, int whence)
{
   int w = (whence == ALLEGRO_SEEK_CUR) ? SEEK_CUR : (whence == ALLEGRO_SEEK_END) ? SEEK_END
                                                                                   : SEEK_SET;
   return fseek(wpreview_cf(f), (long) off, w) == 0;
}
static bool wpreview_cf_eof(ALLEGRO_FILE *f) { return feof(wpreview_cf(f)) != 0; }
static int wpreview_cf_error(ALLEGRO_FILE *f) { return ferror(wpreview_cf(f)); }
static const char *wpreview_cf_errmsg(ALLEGRO_FILE *f)
{
   return ferror(wpreview_cf(f)) ? "write error" : "";
}
static void wpreview_cf_clearerr(ALLEGRO_FILE *f) { clearerr(wpreview_cf(f)); }
static int wpreview_cf_ungetc(ALLEGRO_FILE *f, int c) { return ungetc(c, wpreview_cf(f)); }
static off_t wpreview_cf_size(ALLEGRO_FILE *f)
{
   (void) f;
   return -1;                                   /* unknown; only writes happen here */
}

static const ALLEGRO_FILE_INTERFACE wpreview_cf_vt = {
   wpreview_cf_open, wpreview_cf_close, wpreview_cf_read, wpreview_cf_write,
   wpreview_cf_flush, wpreview_cf_tell, wpreview_cf_seek, wpreview_cf_eof,
   wpreview_cf_error, wpreview_cf_errmsg, wpreview_cf_clearerr, wpreview_cf_ungetc,
   wpreview_cf_size
};

typedef struct SW_IMAGE_OUT
{
   ALLEGRO_BITMAP *bmp;
   const char     *dest;                        /* the name the user asked for */
} SW_IMAGE_OUT;

/* FILE_PART_WRITER: save the image to `part` in the format of dest's
   extension. */
static int wpreview_sw_write_image(const char *part, void *user, char *err, size_t cap)
{
   const SW_IMAGE_OUT *o = (const SW_IMAGE_OUT *) user;
   const char *dot = strrchr(o->dest, '.');
   const char *slash = strrchr(o->dest, '/'), *bslash = strrchr(o->dest, '\\');
   FILE *cf;
   ALLEGRO_FILE *af;
   bool ok;

   if ((dot == NULL) || ((slash != NULL) && (slash > dot)) || ((bslash != NULL) && (bslash > dot)))
   {
      snprintf(err, cap, "could not save %s: the name has no image extension", o->dest);
      return 0;
   }
   cf = file_replace_fopen(part, "wb");
   if (cf == NULL)
   {
      snprintf(err, cap, "could not open %s for writing", part);
      return 0;
   }
   af = al_create_file_handle(&wpreview_cf_vt, cf);
   if (af == NULL)
   {
      fclose(cf);
      snprintf(err, cap, "could not save %s: out of memory", o->dest);
      return 0;
   }
   ok = al_save_bitmap_f(af, dot, o->bmp);
   if (!al_fclose(af))
      ok = false;
   if (!ok)
      snprintf(err, cap, "could not save %s (unsupported image type, or a write error)",
               o->dest);
   return ok ? 1 : 0;
}

/* FILE_PART_WRITER: the index dump of a canvas to `part`. */
static int wpreview_sw_write_indices(const char *part, void *user, char *err, size_t cap)
{
   if (canvas_write_dump_file((const DS1_CANVAS *) user, part))
      return 1;
   snprintf(err, cap, "could not write %s", part);
   return 0;
}

static int wpreview_sw_shot(int ds1_idx, const char *out_image, const char *out_indices);

/* DS1EDIT_SW_BAND_PIXELS=<single>[,<band>] (test hook) lowers the single-pass
   budget to <single> pixels, so a small map is banded, and optionally the band
   budget to <band>. The budgets are put back afterwards. */
int wpreview_draw_tiles_big_screenshot_sw(int ds1_idx, const char *out_image,
                                          const char *out_indices)
{
   const char *env = getenv("DS1EDIT_SW_BAND_PIXELS");
   int rc;

   if ((env != NULL) && (atoll(env) > 0))
   {
      const char *comma = strchr(env, ',');
      long long single = atoll(env);
      long long band = (comma != NULL) ? atoll(comma + 1) : single;

      map_sw_set_band_budget(single, (band > 0) ? band : single);
   }
   rc = wpreview_sw_shot(ds1_idx, out_image, out_indices);
   map_sw_set_band_budget(0, 0);
   return rc;
}

static int wpreview_sw_shot(int ds1_idx, const char *out_image, const char *out_indices)
{
   int32_t minx, miny, maxx, maxy, w, h, band_h = 0;
   int64_t w64, h64;
   MAP_SW_CONTEXT ctx;
   const char *problem;
   int prev_flags = al_get_new_bitmap_flags(), prev_format = al_get_new_bitmap_format();
   int pal, banded, planes, rc = -1;

   wpreview_sw_error[0] = 0;
   /* Outputs: every file is written in full as <name>.ds1part, and only when
      all of them are complete is each moved over its name in one step
      (core/file_replace.h), image first, then indices. A failure before that
      removes only the parts, so a file already at either name keeps its bytes.
      If the image move succeeds and the index move then fails, the image is
      new, the index file is unchanged, and the complete new index is kept as
      <indices>.ds1part (the error says so); there is no rollback. */
   if (!map_sw_full_bounds(ds1_idx, &minx, &miny, &maxx, &maxy))
      return wpreview_sw_fail("the map has no drawable bounds (empty map?)");
   w64 = (int64_t) maxx - (int64_t) minx;
   h64 = (int64_t) maxy - (int64_t) miny;
   if ((w64 <= 0) || (h64 <= 0))
      return wpreview_sw_fail("the map is empty (%lld x %lld pixels)", (long long) w64,
                              (long long) h64);
   if ((problem = bmp_stream_size_problem(w64, h64)) != NULL)
      return wpreview_sw_fail("%lld x %lld pixels: %s", (long long) w64, (long long) h64, problem);
   w = (int32_t) w64;
   h = (int32_t) h64;
   /* image pixel (0, 0) is this map pixel (tile (0, 0)'s anchor is (0, 0));
      the parity gate maps game coordinates into the picture with it */
   printf("headless mode : software map origin %ld %ld, %d x %d\n",
          (long) minx, (long) miny, w, h);

   planes = (out_indices != NULL) ? map_sw_dump_planes(CANVAS_PLANE_TAGS) : 0;
   banded = map_sw_plan_bands(w, h, map_sw_band_margin(ds1_idx), planes, &band_h);
   if (banded < 0)
      return wpreview_sw_fail("%d x %d pixels: even one %d-row band (the largest sprite's reach "
                              "above and below it) needs more than the band budget of %lld "
                              "pixel-planes at this width",
                              w, h, (int) (2 * map_sw_band_margin(ds1_idx) + 1),
                              (long long) map_sw_band_budget_for(w, h, map_sw_band_margin(ds1_idx),
                                                                 planes));
   if (banded && !wpreview_sw_has_bmp_extension(out_image))
      return wpreview_sw_fail("%d x %d pixels is over the single-image budget (%lld pixels) and "
                              "is written in bands, which needs a .bmp output name",
                              w, h, (long long) map_sw_single_pass_budget());

   pal = (glb_ds1edit.cmd_line.force_pal_num == -1)
            ? palette_resolve_index(glb_ds1[ds1_idx].txt_act, glb_ds1[ds1_idx].act)
            : glb_ds1edit.cmd_line.force_pal_num - 1;
   a5_current_palette = &glb_ds1edit.vga_pal[pal];

   if (!map_sw_prepare_context(&ctx, pal, 0, 0))
      return wpreview_sw_fail("the colour tables for palette %d are unavailable", pal + 1);

   if (banded)
   {
      SW_SHOT_BANDS sb;

      memset(&sb, 0, sizeof(sb));
      sb.pal = a5_current_palette;
      sb.want_idx = (out_indices != NULL);
      al_set_new_bitmap_flags(ALLEGRO_MEMORY_BITMAP);
      al_set_new_bitmap_format(ALLEGRO_PIXEL_FORMAT_ABGR_8888_LE);
      sb.bmp = al_create_bitmap(w, band_h);
      al_set_new_bitmap_flags(prev_flags);
      al_set_new_bitmap_format(prev_format);
      if (sb.bmp == NULL)
         return wpreview_sw_fail("could not allocate a %d x %d band bitmap", w, band_h);
      if (!bmp_stream_begin(&sb.bmpw, out_image, w, h))
         wpreview_sw_fail("could not open %s for writing", out_image);
      else if (sb.want_idx && !canvas_dump_begin(&sb.idx, out_indices, w, h, planes))
      {
         bmp_stream_abort(&sb.bmpw);              /* drop the image part; nothing published */
         wpreview_sw_fail("could not open %s for writing", out_indices);
      }
      else
      {
         int ok = map_sw_render_banded(ds1_idx, &ctx, minx, miny, w, h, band_h,
                                       planes, wpreview_sw_band_out, &sb);
         int ok_bmp = bmp_stream_finish(&sb.bmpw);
         int ok_idx = !sb.want_idx || canvas_dump_finish(&sb.idx);

         if (ok && ok_bmp && ok_idx)
         {
            const char *parts[2], *dests[2];
            char msg[sizeof(wpreview_sw_error)];

            parts[0] = sb.bmpw.part;
            dests[0] = out_image;
            parts[1] = sb.idx.part;
            dests[1] = out_indices;
            if (file_replace_all(parts, dests, sb.want_idx ? 2 : 1, msg, sizeof(msg)) == 0)
               rc = 0;
            else
               wpreview_sw_fail("%s", msg);
         }
         else
         {
            /* incomplete: drop the parts (a finished one too); neither
               destination was touched */
            bmp_stream_abort(&sb.bmpw);
            canvas_dump_abort(&sb.idx);
            wpreview_sw_fail("writing the %d x %d render in %d-row bands failed (%d of %d rows "
                             "done; disk full or an allocation failed?)",
                             w, h, band_h, sb.rows_written, h);
         }
      }
      al_destroy_bitmap(sb.bmp);
      return rc;
   }

   /* one pass */
   {
      DS1_CANVAS cv;
      ALLEGRO_BITMAP *bmp = NULL;
      WIN_PREVIEW_S saved_view = glb_ds1edit.win_preview;
      int saved_w = glb_config.screen.width, saved_h = glb_config.screen.height;
      int i;

      if (!canvas_create(&cv, w, h, planes ? planes : CANVAS_PLANE_TAGS))
         return wpreview_sw_fail("could not allocate the %d x %d canvas", w, h);

      glb_ds1edit.win_preview.x0 = minx;
      glb_ds1edit.win_preview.y0 = miny;
      glb_ds1edit.win_preview.w = w;
      glb_ds1edit.win_preview.h = h;
      glb_config.screen.width = w;
      glb_config.screen.height = h;

      map_sw_draw_view(&cv, ds1_idx, &ctx, -1, -1);

      al_set_new_bitmap_flags(ALLEGRO_MEMORY_BITMAP);
      al_set_new_bitmap_format(ALLEGRO_PIXEL_FORMAT_ABGR_8888_LE);
      bmp = al_create_bitmap(w, h);
      al_set_new_bitmap_flags(prev_flags);
      al_set_new_bitmap_format(prev_format);

      if (bmp == NULL)
         wpreview_sw_fail("could not allocate the %d x %d image", w, h);
      else if (present_canvas_to_bitmap(bmp, &cv, a5_current_palette) <= 0)
         wpreview_sw_fail("could not expand the canvas into the image");
      else
      {
         al_set_target_bitmap(bmp);
         for (i = 0; i < map_sw_text_count(); i++)
         {
            const MAP_SW_TEXT *t = map_sw_text_at(i);
            wpreview_textprintf(t->x, t->y, t->color, "%s", t->text);
         }
         {
            SW_IMAGE_OUT img;
            const char *dests[2];
            FILE_PART_WRITER writers[2];
            void *users[2];
            char msg[sizeof(wpreview_sw_error)];

            img.bmp = bmp;
            img.dest = out_image;
            dests[0] = out_image;
            writers[0] = wpreview_sw_write_image;
            users[0] = &img;
            dests[1] = out_indices;
            writers[1] = wpreview_sw_write_indices;
            users[1] = &cv;
            msg[0] = 0;
            if (file_write_replace_all(dests, writers, users, (out_indices != NULL) ? 2 : 1,
                                       msg, sizeof(msg)) == 0)
               rc = 0;
            else
               wpreview_sw_fail("%s", msg);
         }
         al_set_target_bitmap(NULL);
      }

      if (bmp != NULL)
         al_destroy_bitmap(bmp);
      canvas_destroy(&cv);
      glb_ds1edit.win_preview = saved_view;
      glb_config.screen.width = saved_w;
      glb_config.screen.height = saved_h;
   }
   return rc;
}

#ifdef WIN32
#pragma warning(pop)
#endif
