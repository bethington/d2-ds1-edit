/* See present.h. */

#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include <allegro5/allegro.h>

#include "render/present.h"

static uint32_t        s_table[256];
static int             s_table_layout = -1;
static uint32_t        s_table_sum;
static const RGBA_PALETTE *s_table_pal;
static int             s_force_fallback;
static int             s_warned;
static char            s_warning[200];
static const char     *s_last_path = "none";
static ALLEGRO_BITMAP *s_fallback_bmp;

uint32_t present_pack_rgb(PRESENT_LAYOUT layout, uint8_t r, uint8_t g, uint8_t b)
{
   switch (layout)
   {
   case PRESENT_ARGB:
      return 0xFF000000u | ((uint32_t) r << 16) | ((uint32_t) g << 8) | b;
   case PRESENT_RGBA:
      return ((uint32_t) r << 24) | ((uint32_t) g << 16) | ((uint32_t) b << 8) | 0xFFu;
   case PRESENT_ABGR:
   default:
      return 0xFF000000u | ((uint32_t) b << 16) | ((uint32_t) g << 8) | r;
   }
}

void present_build_table(uint32_t table[256], const RGBA_PALETTE *pal, PRESENT_LAYOUT layout)
{
   int i;
   for (i = 0; i < 256; i++)
   {
      if (pal != NULL)
         table[i] = present_pack_rgb(layout, pal->colors[i].r, pal->colors[i].g,
                                     pal->colors[i].b);
      else
         table[i] = present_pack_rgb(layout, (uint8_t) i, (uint8_t) i, (uint8_t) i);
   }
   /* Index 0 is the transparency key; the GPU path clears to black and copies
      screen_buff with blending off, so an empty pixel is opaque black there. */
   table[0] = present_pack_rgb(layout, 0, 0, 0);
}

void present_expand(const DS1_CANVAS *cv, const uint32_t table[256],
                    uint8_t *dst, int32_t dst_pitch, int32_t w, int32_t h)
{
   int32_t x, y;

   if ((cv == NULL) || (cv->pixels == NULL) || (table == NULL) || (dst == NULL))
      return;
   if (w > cv->w)
      w = cv->w;
   if (h > cv->h)
      h = cv->h;
   for (y = 0; y < h; y++)
   {
      const uint8_t *s = cv->pixels + (size_t) y * cv->stride;
      uint32_t *restrict d = (uint32_t *) (dst + (ptrdiff_t) y * dst_pitch);
      for (x = 0; x < w; x++)
         d[x] = table[s[x]];
   }
}

double present_pace_delay(double now_s, double *next_s, double period_s)
{
   double delay;

   if (next_s == NULL)
      return 0.0;
   if ((*next_s <= 0.0) || (now_s - *next_s > period_s))
   {
      *next_s = now_s + period_s;
      return 0.0;
   }
   delay = *next_s - now_s;
   *next_s += period_s;
   return (delay > 0.0) ? delay : 0.0;
}

static uint32_t palette_sum(const RGBA_PALETTE *pal)
{
   const uint8_t *p = (const uint8_t *) pal;
   uint32_t h = 2166136261u;
   size_t i;

   for (i = 0; i < sizeof(*pal); i++)
      h = (h ^ p[i]) * 16777619u;
   return h;
}

static const uint32_t *table_for(const RGBA_PALETTE *pal, PRESENT_LAYOUT layout)
{
   uint32_t sum = (pal != NULL) ? palette_sum(pal) : 0u;

   if ((s_table_layout != (int) layout) || (s_table_pal != pal) || (s_table_sum != sum))
   {
      present_build_table(s_table, pal, layout);
      s_table_layout = (int) layout;
      s_table_pal    = pal;
      s_table_sum    = sum;
   }
   return s_table;
}

static int layout_for_format(int format, PRESENT_LAYOUT *out)
{
   switch (format)
   {
   case ALLEGRO_PIXEL_FORMAT_ARGB_8888:
   case ALLEGRO_PIXEL_FORMAT_XRGB_8888:
      *out = PRESENT_ARGB;
      return 1;
   case ALLEGRO_PIXEL_FORMAT_ABGR_8888:
   case ALLEGRO_PIXEL_FORMAT_XBGR_8888:
   case ALLEGRO_PIXEL_FORMAT_ABGR_8888_LE:
      *out = PRESENT_ABGR;
      return 1;
   case ALLEGRO_PIXEL_FORMAT_RGBA_8888:
      *out = PRESENT_RGBA;
      return 1;
   default:
      return 0;
   }
}

static void warn_once(const char *msg)
{
   if (s_warned)
      return;
   s_warned = 1;
   snprintf(s_warning, sizeof(s_warning), "%s", msg);
   fprintf(stderr, "%s\n", msg);
   fflush(stderr);
}

/* One write-only lock of the w x h region, expanded straight into it. */
static int upload_locked(ALLEGRO_BITMAP *bmp, const DS1_CANVAS *cv, const RGBA_PALETTE *pal)
{
   ALLEGRO_LOCKED_REGION *lr;
   PRESENT_LAYOUT layout;
   int32_t bw = al_get_bitmap_width(bmp), bh = al_get_bitmap_height(bmp);
   int32_t w = (bw < cv->w) ? bw : cv->w, h = (bh < cv->h) ? bh : cv->h;
   const uint32_t *table;
   int32_t x, y;

   if ((w <= 0) || (h <= 0))
      return 0;
   /* Lock the WHOLE bitmap so the area the canvas does not cover is written
      too: a fresh video bitmap's contents are undefined. */
   lr = al_lock_bitmap_region(bmp, 0, 0, bw, bh, ALLEGRO_PIXEL_FORMAT_ANY,
                              ALLEGRO_LOCK_WRITEONLY);
   if (lr == NULL)
      return 0;
   if (!layout_for_format(lr->format, &layout))
   {
      /* An unusual native format: let Allegro convert once on unlock. */
      al_unlock_bitmap(bmp);
      lr = al_lock_bitmap_region(bmp, 0, 0, bw, bh, ALLEGRO_PIXEL_FORMAT_ABGR_8888_LE,
                                 ALLEGRO_LOCK_WRITEONLY);
      if (lr == NULL)
         return 0;
      layout = PRESENT_ABGR;
   }
   table = table_for(pal, layout);
   present_expand(cv, table, (uint8_t *) lr->data, lr->pitch, w, h);
   for (y = 0; y < bh; y++)
   {
      uint32_t *d = (uint32_t *) ((uint8_t *) lr->data + (ptrdiff_t) y * lr->pitch);
      for (x = (y < h) ? w : 0; x < bw; x++)
         d[x] = table[0];
   }
   al_unlock_bitmap(bmp);
   return 1;
}

static int upload_fallback(ALLEGRO_BITMAP *dst, const DS1_CANVAS *cv, const RGBA_PALETTE *pal)
{
   ALLEGRO_BITMAP *prev_target = al_get_target_bitmap();
   int prev_flags = al_get_new_bitmap_flags();
   int prev_format = al_get_new_bitmap_format();
   int op, src, dstb;

   if ((s_fallback_bmp != NULL) &&
       ((al_get_bitmap_width(s_fallback_bmp) != al_get_bitmap_width(dst)) ||
        (al_get_bitmap_height(s_fallback_bmp) != al_get_bitmap_height(dst))))
   {
      al_destroy_bitmap(s_fallback_bmp);
      s_fallback_bmp = NULL;
   }
   if (s_fallback_bmp == NULL)
   {
      al_set_new_bitmap_flags(ALLEGRO_MEMORY_BITMAP);
      al_set_new_bitmap_format(ALLEGRO_PIXEL_FORMAT_ABGR_8888_LE);
      s_fallback_bmp = al_create_bitmap(al_get_bitmap_width(dst), al_get_bitmap_height(dst));
      al_set_new_bitmap_flags(prev_flags);
      al_set_new_bitmap_format(prev_format);
      if (s_fallback_bmp == NULL)
         return -1;
   }
   if (!upload_locked(s_fallback_bmp, cv, pal))
      return -1;

   al_set_target_bitmap(dst);
   al_get_blender(&op, &src, &dstb);
   al_set_blender(ALLEGRO_ADD, ALLEGRO_ONE, ALLEGRO_ZERO);
   al_draw_bitmap(s_fallback_bmp, 0, 0, 0);
   al_set_blender(op, src, dstb);
   if (prev_target != NULL)
      al_set_target_bitmap(prev_target);
   return PRESENT_FALLBACK;
}

int present_canvas_to_bitmap(ALLEGRO_BITMAP *dst, const DS1_CANVAS *cv, const RGBA_PALETTE *pal)
{
   int memory_target, rc;

   if ((dst == NULL) || (cv == NULL) || (cv->pixels == NULL))
      return -1;
   memory_target = (al_get_bitmap_flags(dst) & ALLEGRO_MEMORY_BITMAP) != 0;

   if (!s_force_fallback && upload_locked(dst, cv, pal))
   {
      if (memory_target)
      {
         /* Headless renders target memory on purpose; with a display it means
            screen_buff never became a video bitmap. */
         if (al_get_current_display() != NULL)
            warn_once("present: the frame buffer is a MEMORY bitmap, so every frame "
                      "is one software upload to the display (slow path)");
         s_last_path = "memory-target";
         return PRESENT_MEMORY_TARGET;
      }
      s_last_path = "locked";
      return PRESENT_LOCKED;
   }

   rc = upload_fallback(dst, cv, pal);
   if (rc == PRESENT_FALLBACK)
   {
      warn_once(s_force_fallback
                ? "present: fallback forced; presenting through one memory-bitmap "
                  "upload per frame"
                : "present: could not lock the video frame buffer; presenting "
                  "through one memory-bitmap upload per frame (fallback)");
      s_last_path = "fallback";
   }
   return rc;
}

const char *present_warning(void)
{
   return s_warned ? s_warning : NULL;
}

const char *present_last_path(void)
{
   return s_last_path;
}

void present_force_fallback(int on)
{
   s_force_fallback = on ? 1 : 0;
}

void present_reset(void)
{
   if (s_fallback_bmp != NULL)
      al_destroy_bitmap(s_fallback_bmp);
   s_fallback_bmp   = NULL;
   s_table_layout   = -1;
   s_table_pal      = NULL;
   s_table_sum      = 0;
   s_force_fallback = 0;
   s_warned         = 0;
   s_warning[0]     = 0;
   s_last_path      = "none";
}
