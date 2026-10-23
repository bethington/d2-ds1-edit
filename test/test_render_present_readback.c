/* Present readback (windowed display): authors a canvas with a distinct index
 * per pixel, presents it into a video bitmap, draws that to the backbuffer and
 * compares every pixel read back from BOTH against palette[index] (index 0 =
 * black). Runs under D3D or OpenGL (argv[1] = d | g). Odd widths and widths
 * not divisible by 4 are covered. IGNORED when no display can be created.
 * On a mismatch it saves expected/actual PNGs to tmp/present-debug/. */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#endif
#include <allegro5/allegro.h>
#include <allegro5/allegro_image.h>

#include "unity/unity.h"
#include "structs.h"
#include "render/canvas.h"
#include "render/present.h"

static int s_flags;
static const char *s_name;
static ALLEGRO_DISPLAY *s_disp;
static RGBA_PALETTE s_pal;

void setUp(void) { present_reset(); }
void tearDown(void) { present_reset(); }

static void expect_rgb(int i, uint8_t *r, uint8_t *g, uint8_t *b)
{
   *r = i ? s_pal.colors[i].r : 0;
   *g = i ? s_pal.colors[i].g : 0;
   *b = i ? s_pal.colors[i].b : 0;
}

/* 1 if every pixel of `bmp` matches; else report the first difference. */
static int compare_locked(ALLEGRO_BITMAP *bmp, const DS1_CANVAS *cv, const char *what, int w, int h);

/* al_get_pixel on an unlocked video bitmap or backbuffer does a GPU readback
   per call (OpenGL: a locked-region round trip per pixel), which made the
   803x100 case take 15-30 s and look like a hang. Lock once, read from memory. */
static int compare(ALLEGRO_BITMAP *bmp, const DS1_CANVAS *cv, const char *what, int w, int h)
{
   int ok;
   if (al_lock_bitmap_region(bmp, 0, 0, w, h, ALLEGRO_PIXEL_FORMAT_ANY, ALLEGRO_LOCK_READONLY) == NULL)
   {
      fprintf(stderr, "%s %s: al_lock_bitmap_region failed%c", s_name, what, 10);
      return 0;
   }
   ok = compare_locked(bmp, cv, what, w, h);
   al_unlock_bitmap(bmp);
   return ok;
}

static int compare_locked(ALLEGRO_BITMAP *bmp, const DS1_CANVAS *cv, const char *what, int w, int h)
{
   int x, y;
   for (y = 0; y < h; y++)
      for (x = 0; x < w; x++)
      {
         uint8_t r, g, b, er, eg, eb;
         al_unmap_rgb(al_get_pixel(bmp, x, y), &r, &g, &b);
         expect_rgb(cv->pixels[y * cv->stride + x], &er, &eg, &eb);
         if (r != er || g != eg || b != eb)
         {
            fprintf(stderr, "%s %s: first diff at (%d,%d) idx %d: got %02x%02x%02x want %02x%02x%02x\n",
                    s_name, what, x, y, cv->pixels[y * cv->stride + x], r, g, b, er, eg, eb);
            return 0;
         }
      }
   return 1;
}

static void save_debug(ALLEGRO_BITMAP *actual, const DS1_CANVAS *cv, int w, int h)
{
   char path[260];
   ALLEGRO_BITMAP *exp, *prev = al_get_target_bitmap();
   int x, y;
   int fl = al_get_new_bitmap_flags();
   al_set_new_bitmap_flags(ALLEGRO_MEMORY_BITMAP);
   exp = al_create_bitmap(w, h);
   al_set_new_bitmap_flags(fl);
   al_set_target_bitmap(exp);
   for (y = 0; y < h; y++)
      for (x = 0; x < w; x++)
      {
         uint8_t r, g, b;
         expect_rgb(cv->pixels[y * cv->stride + x], &r, &g, &b);
         al_put_pixel(x, y, al_map_rgb(r, g, b));
      }
   al_set_target_bitmap(prev);
   snprintf(path, sizeof path, "tmp/present-debug/expected-%s.png", s_name);
   al_save_bitmap(path, exp);
   snprintf(path, sizeof path, "tmp/present-debug/actual-%s.png", s_name);
   al_save_bitmap(path, actual);
   al_destroy_bitmap(exp);
}

static void run_size(int w, int h)
{
   DS1_CANVAS cv;
   ALLEGRO_BITMAP *vid, *bb;
   int x, y, ok1, ok2;

   al_set_new_bitmap_flags(ALLEGRO_VIDEO_BITMAP);
   vid = al_create_bitmap(w, h);
   TEST_ASSERT_NOT_NULL(vid);
   TEST_ASSERT_EQUAL_INT(1, canvas_create(&cv, w, h, 0));
   for (y = 0; y < h; y++)
      for (x = 0; x < w; x++)
         cv.pixels[y * cv.stride + x] = (uint8_t) ((x * 3 + y * 5 + (x ^ y)) % 256);

   al_set_target_backbuffer(s_disp);
   al_clear_to_color(al_map_rgb(255, 0, 255));
   TEST_ASSERT_EQUAL_INT(PRESENT_LOCKED, present_canvas_to_bitmap(vid, &cv, &s_pal));
   al_set_target_backbuffer(s_disp);
   al_set_blender(ALLEGRO_ADD, ALLEGRO_ONE, ALLEGRO_ZERO);
   al_draw_bitmap(vid, 0, 0, 0);
   bb = al_get_backbuffer(s_disp);
   ok1 = compare(vid, &cv, "video-bitmap", w, h);
   ok2 = compare(bb, &cv, "backbuffer", w, h);
   if (!ok1 || !ok2)
      save_debug(ok1 ? bb : vid, &cv, w, h);
   TEST_ASSERT_TRUE_MESSAGE(ok1, "video bitmap readback differs from palette[index]");
   TEST_ASSERT_TRUE_MESSAGE(ok2, "backbuffer readback differs from palette[index]");
   canvas_destroy(&cv);
   al_destroy_bitmap(vid);
}

void test_even_width(void)       { if (!s_disp) TEST_IGNORE_MESSAGE("no display"); run_size(64, 48); }
void test_odd_width(void)        { if (!s_disp) TEST_IGNORE_MESSAGE("no display"); run_size(101, 67); }
void test_width_not_mult4(void)  { if (!s_disp) TEST_IGNORE_MESSAGE("no display"); run_size(150, 33); }
void test_wide(void)             { if (!s_disp) TEST_IGNORE_MESSAGE("no display"); run_size(803, 100); }

/* A canvas smaller than the bitmap: the uncovered columns/rows must be black,
   not whatever the video bitmap held (magenta here; undefined when fresh). */
static void run_smaller(int cw, int ch, int bw, int bh, int stride)
{
   DS1_CANVAS cv;
   ALLEGRO_BITMAP *vid;
   uint8_t *buf;
   int x, y, bad = 0;

   al_set_new_bitmap_flags(ALLEGRO_VIDEO_BITMAP);
   vid = al_create_bitmap(bw, bh);
   TEST_ASSERT_NOT_NULL(vid);
   al_set_target_bitmap(vid);
   al_clear_to_color(al_map_rgb(255, 0, 255));
   buf = (uint8_t *) malloc((size_t) stride * ch);
   memset(buf, 0xEE, (size_t) stride * ch);
   canvas_init_view(&cv, buf, NULL, cw, ch, stride);
   for (y = 0; y < ch; y++)
      for (x = 0; x < cw; x++)
         buf[y * stride + x] = (uint8_t) (1 + (x * 3 + y * 5) % 255);
   TEST_ASSERT_EQUAL_INT(PRESENT_LOCKED, present_canvas_to_bitmap(vid, &cv, &s_pal));
   TEST_ASSERT_NOT_NULL(al_lock_bitmap(vid, ALLEGRO_PIXEL_FORMAT_ANY, ALLEGRO_LOCK_READONLY));
   for (y = 0; y < bh; y++)
      for (x = 0; x < bw; x++)
      {
         uint8_t r, g, b, er = 0, eg = 0, eb = 0;
         al_unmap_rgb(al_get_pixel(vid, x, y), &r, &g, &b);
         if (x < cw && y < ch)
            expect_rgb(buf[y * stride + x], &er, &eg, &eb);
         if ((r != er || g != eg || b != eb) && !bad++)
            fprintf(stderr, "%s smaller: first diff at (%d,%d): got %02x%02x%02x want %02x%02x%02x\n",
                    s_name, x, y, r, g, b, er, eg, eb);
      }
   al_unlock_bitmap(vid);
   free(buf);
   al_destroy_bitmap(vid);
   TEST_ASSERT_EQUAL_INT(0, bad);
}

void test_smaller_canvas_fills_the_rest(void)
{ if (!s_disp) TEST_IGNORE_MESSAGE("no display"); run_smaller(64, 48, 100, 70, 64); }
void test_smaller_canvas_with_stride(void)
{ if (!s_disp) TEST_IGNORE_MESSAGE("no display"); run_smaller(5, 3, 9, 7, 13); }

int main(int argc, char **argv)
{
   int i;
   s_flags = (argc > 1 && argv[1][0] == 'g') ? ALLEGRO_OPENGL : ALLEGRO_DIRECT3D_INTERNAL;
   s_name = (s_flags == ALLEGRO_OPENGL) ? "opengl" : "d3d";
#ifdef _WIN32
   SetErrorMode(0x8003);
#endif
   if (!al_init())
      return 2;
   al_init_image_addon();
   al_set_new_display_flags(s_flags | ALLEGRO_WINDOWED);
   s_disp = al_create_display(900, 200);
   for (i = 0; i < 256; i++)
   {
      s_pal.colors[i].r = (uint8_t) (i * 7 + 3);
      s_pal.colors[i].g = (uint8_t) (255 - i);
      s_pal.colors[i].b = (uint8_t) (i * 13 + 1);
      s_pal.colors[i].a = 255;
   }
   UNITY_BEGIN();
   RUN_TEST(test_even_width);
   RUN_TEST(test_odd_width);
   RUN_TEST(test_width_not_mult4);
   RUN_TEST(test_wide);
   RUN_TEST(test_smaller_canvas_fills_the_rest);
   RUN_TEST(test_smaller_canvas_with_stride);
   i = UNITY_END();
   if (s_disp)
      al_destroy_display(s_disp);
   return i;
}
