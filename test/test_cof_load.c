/*
 * anim_load_cof() on authored COF bytes: damaged files are refused before any
 * of their counts or layer indexes is used, and a layer loaded twice gives back
 * its first frames. The tile cache below counts what is alive.
 */
#include <stdlib.h>
#include <string.h>

#include "unity/unity.h"
#include "structs.h"
#include "core/cof.h"
#include "core/animdata.h"
#include "core/rgba_cache.h"
#include "visual_test_support.h"

int anim_layer_from_index_frames(LAY_INF_S *lay, UBYTE *const *frames, int count, int w, int h,
                                 int off_x, int off_y, const UBYTE *palshift);

#define COF_NAME "base\\AA\\Cof\\AAXXHTH.cof"
#define COF_LEN  (28 + 9 + 1 + 1) /* header, one layer, one flag, one priority */

DS1_S *glb_ds1;
static int s_tiles_alive;

CACHED_TILE *cache_tile_create(int w, int h)
{
   CACHED_TILE *t = (CACHED_TILE *)calloc(1, sizeof(*t));

   TEST_ASSERT_NOT_NULL(t);
   t->indices = (UBYTE *)calloc((size_t)w, (size_t)h);
   TEST_ASSERT_NOT_NULL(t->indices);
   s_tiles_alive++;
   return t;
}

void cache_tile_destroy(CACHED_TILE *t)
{
   if (t == NULL)
      return;
   free(t->indices);
   free(t);
   s_tiles_alive--;
}

void cache_tile_rebuild(CACHED_TILE *t, const RGBA_PALETTE *pal)
{
   (void)t;
   (void)pal;
}

int animdata_get_cof_info(char *name, long *fpd, long *speed)
{
   (void)name;
   (void)fpd;
   (void)speed;
   return -1;
}

/* Columns 0 (empty) and 1 ("HD", an empty string) are all the loader reads. */
int misc_get_txt_column_num(RQ_ENUM txt_idx, char *col_name)
{
   (void)txt_idx;
   return strcmp(col_name, "HD") == 0 ? 1 : 0;
}

static char s_line[64];
static TXT_COL_S s_cols[1 + COMPOSIT_NB];
static TXT_S s_txt;

void setUp(void)
{
   TEST_ASSERT_TRUE(al_init());
   al_set_new_bitmap_flags(ALLEGRO_MEMORY_BITMAP);
   visual_fetch_reset();
   memset(s_line, 0, sizeof(s_line));
   memset(s_cols, 0, sizeof(s_cols));
   memset(&s_txt, 0, sizeof(s_txt));
   s_txt.data = s_line;
   s_txt.line_num = 1;
   s_txt.line_size = (int)sizeof(s_line);
   s_txt.col = s_cols;
   glb_ds1edit.obj_buff = &s_txt;
   glb_ds1edit.objects_buff = &s_txt;
   glb_ds1edit.col_obj_id = 0;
   s_tiles_alive = 0;
}

void tearDown(void)
{
   visual_fetch_reset();
}

static void valid_cof(unsigned char *b)
{
   memset(b, 0, COF_LEN);
   b[0] = 1;                     /* layers */
   b[1] = 1;                     /* frames per direction */
   b[2] = 1;                     /* directions */
   memcpy(b + 28 + 5, "HTH", 4); /* with its NUL: the field is 4 bytes */
}

static COF_S *load(const unsigned char *bytes, size_t len)
{
   char base[] = "base", tok[] = "AA", mod[] = "XX", clas[] = "HTH";

   visual_fetch_reset();
   TEST_ASSERT_TRUE(visual_fetch_add(COF_NAME, bytes, len));
   return anim_load_cof(base, tok, mod, clas, 0, 0, FALSE);
}

void test_a_valid_cof_loads(void)
{
   unsigned char b[COF_LEN];
   COF_S *cof;

   valid_cof(b);
   cof = load(b, sizeof(b));
   TEST_ASSERT_NOT_NULL(cof);
   TEST_ASSERT_EQUAL_INT(1, cof->lay);
   anim_destroy_cof(cof);
}

void test_every_truncation_is_refused(void)
{
   unsigned char b[COF_LEN];
   size_t len;

   valid_cof(b);
   for (len = 0; len < sizeof(b); len++)
      TEST_ASSERT_NULL(load(b, len));
}

void test_counts_and_indexes_out_of_range_are_refused(void)
{
   unsigned char b[COF_LEN];

   valid_cof(b);
   b[0] = 255; /* more layers than there are, or than the file holds */
   TEST_ASSERT_NULL(load(b, sizeof(b)));

   valid_cof(b);
   b[1] = 0; /* no frames: was a division by zero */
   TEST_ASSERT_NULL(load(b, sizeof(b)));

   valid_cof(b);
   b[28] = COMPOSIT_NB; /* first layer index past the table */
   TEST_ASSERT_NULL(load(b, sizeof(b)));
}

void test_a_layer_loaded_twice_frees_its_first_frames(void)
{
   UBYTE pixels[4] = {0, 1, 2, 3};
   UBYTE *three[3], *one[1];
   COF_S *cof = (COF_S *)calloc(1, sizeof(COF_S));

   TEST_ASSERT_NOT_NULL(cof);
   three[0] = three[1] = three[2] = one[0] = pixels;
   TEST_ASSERT_EQUAL_INT(
      0, anim_layer_from_index_frames(&cof->lay_inf[0], three, 3, 2, 2, 0, 0, NULL));
   TEST_ASSERT_EQUAL_INT(3, s_tiles_alive);
   TEST_ASSERT_EQUAL_INT(0,
                         anim_layer_from_index_frames(&cof->lay_inf[0], one, 1, 2, 2, 0, 0, NULL));
   TEST_ASSERT_EQUAL_INT(1, s_tiles_alive);
   TEST_ASSERT_EQUAL_INT(1, cof->lay_inf[0].bmp_num);
   anim_destroy_cof(cof);
   TEST_ASSERT_EQUAL_INT(0, s_tiles_alive);
}

int main(void)
{
   UNITY_BEGIN();
   RUN_TEST(test_a_valid_cof_loads);
   RUN_TEST(test_every_truncation_is_refused);
   RUN_TEST(test_counts_and_indexes_out_of_range_are_refused);
   RUN_TEST(test_a_layer_loaded_twice_frees_its_first_frames);
   return UNITY_END();
}
