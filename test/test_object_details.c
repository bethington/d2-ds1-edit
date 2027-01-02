/* The details F4 shows for each object (type and id, speed, name) have to be
 * drawn by wpreview_draw_objects, which runs after every tile and sprite. What
 * is drawn with the sprite gets covered by the walls, roofs and objects that
 * come after it (issue 66). */

#include <string.h>

#include "unity/unity.h"

#include "structs.h"
#include "core/dt1.h"
#include "core/project.h"
#include "editor/objects.h"
#include "editor/paths.h"
#include "misc.h"
#include "render/preview.h"
#include "ui/compat.h"
#include "visual_test_support.h"

enum
{
   SIDE = 200
};

static DS1_S s_map;
static OBJ_S s_obj;
static OBJ_DESC_S s_desc;
static char s_name[] = "Chest";
static COF_S s_cof;
static ALLEGRO_BITMAP *s_screen;

DS1_S *glb_ds1 = &s_map;
GAMMA_S glb_gamma_str[GC_MAX];
PROJECT_S glb_project;

/* ---- what preview.c needs for the parts not tested here ---- */

int editobj_is_out_of_bounds(int ds1_idx, int obj_idx)
{
   (void)ds1_idx;
   (void)obj_idx;
   return FALSE;
}

void editobj_draw_edit_obj(int ds1_idx)
{
   (void)ds1_idx;
}

void editobj_draw_obj_lab(int ds1_idx, int is_shadow)
{
   (void)ds1_idx;
   (void)is_shadow;
}

void editpath_draw(int ds1_idx, int mx, int my, int mb, long tx, long ty)
{
   (void)ds1_idx;
   (void)mx;
   (void)my;
   (void)mb;
   (void)tx;
   (void)ty;
}

void dt1_rebuild_bitmaps_from_cache(const RGBA_PALETTE *pal)
{
   (void)pal;
}

int palette_resolve_index(int lvltypes_act, int ds1_act)
{
   (void)lvltypes_act;
   (void)ds1_act;
   return 0;
}

void misc_search_walk_infos(int ds1_idx, int x, int y, UBYTE *dsttable)
{
   (void)ds1_idx;
   (void)x;
   (void)y;
   (void)dsttable;
}

ALLEGRO_BITMAP *misc_walkable_combination(int mask, int z, int i)
{
   (void)mask;
   (void)z;
   (void)i;
   return NULL;
}

/* ---- tests ---- */

void setUp(void)
{
   memset(&s_map, 0, sizeof(s_map));
   memset(&s_obj, 0, sizeof(s_obj));
   memset(&s_desc, 0, sizeof(s_desc));
   memset(&s_cof, 0, sizeof(s_cof));
   s_cof.fpd = 1;
   s_cof.spd_mul = 128;
   s_desc.cof = &s_cof;
   s_desc.usage_count = 1;
   s_desc.desc = s_name;
   s_map.obj = &s_obj;
   s_map.obj_num = 1;
   s_map.tile_w = 160;
   s_map.tile_h = 80;
   s_map.animations_layer_mask = 1;
   glb_ds1edit.obj_desc = &s_desc;
   glb_ds1edit.mode = MOD_T;
   glb_ds1edit.screen_buff = s_screen;
   glb_ds1edit.win_preview.x0 = -SIDE / 2;
   glb_ds1edit.win_preview.y0 = -SIDE / 2;
   glb_ds1edit.win_preview.w = SIDE;
   glb_ds1edit.win_preview.h = SIDE;
}

void tearDown(void)
{
}

/* Pixels *draw* changes on a cleared screen. */
static int drawn(void (*draw)(void))
{
   const ALLEGRO_COLOR back = al_map_rgb(200, 0, 200);
   int x, y, n = 0;

   al_set_target_bitmap(s_screen);
   al_clear_to_color(back);
   draw();
   for (y = 0; y < SIDE; y++)
   {
      for (x = 0; x < SIDE; x++)
      {
         unsigned char r, g, b;

         al_unmap_rgb(al_get_pixel(s_screen, x, y), &r, &g, &b);
         n += (r != 200) || (g != 0) || (b != 200);
      }
   }
   return n;
}

static void sprite(void)
{
   wpreview_draw_an_object(0, 0);
}

static void details(void)
{
   wpreview_draw_objects(0);
}

static void test_every_detail_is_drawn_over_the_map_not_with_the_sprite(void)
{
   int mask;

   for (mask = OL_NONE + 1; mask < OL_MAX; mask++)
   {
      s_map.objects_layer_mask = (OL_ENUM)mask;
      TEST_ASSERT_EQUAL_INT_MESSAGE(0, drawn(sprite), "text drawn with the sprite");
      TEST_ASSERT_GREATER_THAN_INT_MESSAGE(0, drawn(details), "no text over the map");
   }
}

static void test_the_speed_is_shown_only_for_an_animation_on_the_map(void)
{
   s_map.objects_layer_mask = OL_SPEED;
   s_map.animations_layer_mask = 0;
   TEST_ASSERT_EQUAL_INT(0, drawn(details));
   s_map.animations_layer_mask = 1;
   s_desc.usage_count = 0;
   TEST_ASSERT_EQUAL_INT(0, drawn(details));
   s_desc.usage_count = 1;
   s_cof.fpd = 0;
   TEST_ASSERT_EQUAL_INT(0, drawn(details));
   s_desc.cof = NULL;
   TEST_ASSERT_EQUAL_INT(0, drawn(details));
}

int main(void)
{
   if (!visual_allegro_init() || !al_init_font_addon() || !al_init_primitives_addon())
      return 1;
   a5_font = al_create_builtin_font();
   s_screen = al_create_bitmap(SIDE, SIDE);
   if (a5_font == NULL || s_screen == NULL)
      return 1;

   UNITY_BEGIN();
   RUN_TEST(test_every_detail_is_drawn_over_the_map_not_with_the_sprite);
   RUN_TEST(test_the_speed_is_shown_only_for_an_animation_on_the_map);
   return UNITY_END();
}
