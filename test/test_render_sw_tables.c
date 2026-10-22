/* D2CMP colour tables (sw_tables.c).
 *
 * Orientation under test: the game reads T[256*dst + src], so the arrays are
 * [dst][src] and the PL2 byte for (dst, src) is at offset + 256*dst + src.
 * All synthetic data here is asymmetric so a transposition fails.
 *
 * Formula checks use an independent nearest-colour search written here (all
 * 256 entries, index 0 included, first minimum wins: D2CMP 0x6fe19d30), not
 * palette_find_closest. The game-data check (vanilla 1.13c Pal.PL2 bytes vs
 * the generator, exact) runs only when DS1EDIT_TEST_PL2_DIR names a directory
 * holding pal0.bin .. pal4.bin written by the editor from the vanilla install;
 * otherwise it is reported IGNORED, never passed. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "unity/unity.h"
#include "core/palette.h"
#include "render/sw_tables.h"

static SW_TABLES s_t;
static uint8_t   s_pl2_small[1024];
static RGBA_PALETTE s_raw;

static void build_palette_bytes(uint8_t *pl2)
{
   int i;
   for (i = 0; i < 256; i++)
   {
      pl2[4 * i + 0] = (uint8_t) i;
      pl2[4 * i + 1] = (uint8_t) ((i * 73) & 0xFF);
      pl2[4 * i + 2] = (uint8_t) ((i * 151) & 0xFF);
      pl2[4 * i + 3] = 0;
   }
   pl2[0] = pl2[1] = pl2[2] = 0;
}

void setUp(void)
{
   build_palette_bytes(s_pl2_small);
   palette_d2_to_rgba(s_pl2_small, sizeof(s_pl2_small), NULL, &s_raw);
}

void tearDown(void) {}

static int clamp255(int v) { return v < 0 ? 0 : (v > 255 ? 255 : v); }

static uint8_t ref_nearest(int r, int g, int b)
{
   int i, best = 0;
   long best_d = -1;
   r = clamp255(r); g = clamp255(g); b = clamp255(b);
   for (i = 0; i < 256; i++)
   {
      long dr = s_raw.colors[i].r - r, dg = s_raw.colors[i].g - g, db = s_raw.colors[i].b - b;
      long d = dr * dr + dg * dg + db * db;
      if ((best_d < 0) || (d < best_d))
      {
         best_d = d;
         best = i;
      }
   }
   return (uint8_t) best;
}

static const int k_probe[7] = { 0, 1, 2, 17, 100, 200, 255 };
#define NPROBE 7

static uint8_t ref_alpha(int a, int s, int d)
{
   return ref_nearest((s_raw.colors[d].r * (255 - a) + s_raw.colors[s].r * a) / 255,
                      (s_raw.colors[d].g * (255 - a) + s_raw.colors[s].g * a) / 255,
                      (s_raw.colors[d].b * (255 - a) + s_raw.colors[s].b * a) / 255);
}

void test_generated_alpha_tables_follow_the_d2cmp_formula(void)
{
   int i, j;
   sw_tables_generate(&s_t, &s_raw);
   TEST_ASSERT_EQUAL_INT(0, s_t.from_pl2);
   for (i = 0; i < NPROBE; i++)
      for (j = 0; j < NPROBE; j++)
      {
         int s = k_probe[i], d = k_probe[j];
         TEST_ASSERT_EQUAL_HEX8(ref_alpha(63, s, d), s_t.alpha25[d][s]);
         TEST_ASSERT_EQUAL_HEX8(ref_alpha(127, s, d), s_t.alpha50[d][s]);
         TEST_ASSERT_EQUAL_HEX8(ref_alpha(191, s, d), s_t.alpha75[d][s]);
      }
}

void test_generated_tables_are_not_symmetric(void)
{
   int s, d, diff = 0;
   sw_tables_generate(&s_t, &s_raw);
   for (d = 0; d < 256; d++)
      for (s = 0; s < 256; s++)
         if (s_t.alpha25[d][s] != s_t.alpha25[s][d])
            diff++;
   TEST_ASSERT_GREATER_THAN_INT(1000, diff);
}

void test_generated_add_multiply_lum_alpha_follow_the_formulas(void)
{
   int i, j;
   sw_tables_generate(&s_t, &s_raw);
   for (i = 0; i < NPROBE; i++)
      for (j = 0; j < NPROBE; j++)
      {
         int s = k_probe[i], d = k_probe[j];
         const RGBA_COLOR *cs = &s_raw.colors[s], *cd = &s_raw.colors[d];
         int m = cs->r > cs->g ? cs->r : cs->g;
         if (cs->b > m)
            m = cs->b;
         TEST_ASSERT_EQUAL_HEX8(ref_nearest(cs->r + cd->r, cs->g + cd->g, cs->b + cd->b),
                                s_t.add[d][s]);
         TEST_ASSERT_EQUAL_HEX8(ref_nearest(cs->r * cd->r / 255, cs->g * cd->g / 255,
                                            cs->b * cd->b / 255), s_t.mul[d][s]);
         TEST_ASSERT_EQUAL_HEX8(ref_nearest((cd->r * (255 - m) + cs->r * m) / 255,
                                            (cd->g * (255 - m) + cs->g * m) / 255,
                                            (cd->b * (255 - m) + cs->b * m) / 255),
                                s_t.lum_alpha[d][s]);
      }
}

void test_generated_darkness_follows_the_formula_for_all_32_rows(void)
{
   int L, i;
   sw_tables_generate(&s_t, &s_raw);
   for (L = 1; L <= 32; L++)
      for (i = 0; i < 256; i++)
         TEST_ASSERT_EQUAL_HEX8(ref_nearest((s_raw.colors[i].r * L) >> 5,
                                            (s_raw.colors[i].g * L) >> 5,
                                            (s_raw.colors[i].b * L) >> 5),
                                s_t.dark[L][i]);
   /* dark[0] is the editor-only black row. */
   for (i = 0; i < 256; i++)
      TEST_ASSERT_EQUAL_HEX8(ref_nearest(0, 0, 0), s_t.dark[0][i]);
}

void test_generated_bright_is_the_slot70_table(void)
{
   int i;
   sw_tables_generate(&s_t, &s_raw);
   for (i = 0; i < 256; i++)
      TEST_ASSERT_EQUAL_HEX8(ref_nearest(s_raw.colors[i].r * 170 / 100,
                                         s_raw.colors[i].g * 170 / 100,
                                         s_raw.colors[i].b * 170 / 100),
                             s_t.bright[i]);
   TEST_ASSERT_EQUAL_PTR(s_t.bright, sw_tables_bright(&s_t));
   TEST_ASSERT_NULL(sw_tables_bright(NULL));
}

void test_nearest_includes_index_zero(void)
{
   /* colour 0 is exact black in the synthetic palette: black must resolve to
      index 0, which a skip-0 search can never return. */
   sw_tables_generate(&s_t, &s_raw);
   TEST_ASSERT_EQUAL_HEX8(0, s_t.mul[0][0]);
   TEST_ASSERT_EQUAL_HEX8(0, s_t.dark[1][0]);
}

void test_full_pl2_tables_are_copied_byte_for_byte(void)
{
   uint8_t *pl2 = (uint8_t *) malloc(SW_PL2_FULL_SIZE);
   long off;
   int L, d, s;

   TEST_ASSERT_NOT_NULL(pl2);
   for (off = 0; off < SW_PL2_FULL_SIZE; off++)
      pl2[off] = (uint8_t) ((off * 7 + (off >> 8) * 13 + 3) & 0xFF);
   build_palette_bytes(pl2);

   TEST_ASSERT_EQUAL_INT(1, sw_tables_build(&s_t, pl2, SW_PL2_FULL_SIZE));
   TEST_ASSERT_EQUAL_INT(1, s_t.from_pl2);
   for (d = 0; d < 256; d++)
      for (s = 0; s < 256; s++)
      {
         long o = 256L * d + s;
         if (s_t.alpha25[d][s] != pl2[SW_PL2_OFF_ALPHA25 + o] ||
             s_t.alpha50[d][s] != pl2[SW_PL2_OFF_ALPHA50 + o] ||
             s_t.alpha75[d][s] != pl2[SW_PL2_OFF_ALPHA75 + o] ||
             s_t.add[d][s] != pl2[SW_PL2_OFF_ADD + o] ||
             s_t.mul[d][s] != pl2[SW_PL2_OFF_MUL + o] ||
             s_t.lum_alpha[d][s] != pl2[SW_PL2_OFF_LUMA + o])
            TEST_FAIL_MESSAGE("table[d][s] != pl2[OFF + 256*d + s]");
      }
   /* spot checks with d != s */
   TEST_ASSERT_EQUAL_HEX8(pl2[SW_PL2_OFF_ALPHA25 + 5 * 256 + 9], s_t.alpha25[5][9]);
   TEST_ASSERT_EQUAL_HEX8(pl2[SW_PL2_OFF_ALPHA50 + 200 * 256 + 1], s_t.alpha50[200][1]);
   TEST_ASSERT_EQUAL_HEX8(pl2[SW_PL2_OFF_MUL + 4 * 256 + 3], s_t.mul[4][3]);
   TEST_ASSERT_EQUAL_HEX8(pl2[SW_PL2_OFF_LUMA + 17 * 256 + 100], s_t.lum_alpha[17][100]);
   TEST_ASSERT_TRUE(pl2[SW_PL2_OFF_ALPHA25 + 5 * 256 + 9] != pl2[SW_PL2_OFF_ALPHA25 + 9 * 256 + 5]);
   for (L = 1; L <= 32; L++)
      TEST_ASSERT_EQUAL_HEX8_ARRAY(pl2 + SW_PL2_OFF_DARK + (L - 1) * 256, s_t.dark[L], 256);
   free(pl2);
}

void test_short_pl2_falls_back_to_the_formulas(void)
{
   TEST_ASSERT_EQUAL_INT(1, sw_tables_build(&s_t, s_pl2_small, sizeof(s_pl2_small)));
   TEST_ASSERT_EQUAL_INT(0, s_t.from_pl2);
   TEST_ASSERT_EQUAL_HEX8(ref_alpha(127, 17, 200), s_t.alpha50[200][17]);
}

void test_blend_selector_maps_every_trans_b(void)
{
   TEST_ASSERT_EQUAL_PTR(&s_t.alpha25[0][0], sw_tables_blend(&s_t, 0));
   TEST_ASSERT_EQUAL_PTR(&s_t.alpha50[0][0], sw_tables_blend(&s_t, 1));
   TEST_ASSERT_EQUAL_PTR(&s_t.alpha75[0][0], sw_tables_blend(&s_t, 2));
   TEST_ASSERT_EQUAL_PTR(&s_t.add[0][0], sw_tables_blend(&s_t, 3));
   TEST_ASSERT_EQUAL_PTR(&s_t.mul[0][0], sw_tables_blend(&s_t, 4));
   TEST_ASSERT_NULL(sw_tables_blend(&s_t, 5));
   TEST_ASSERT_EQUAL_PTR(&s_t.lum_alpha[0][0], sw_tables_blend(&s_t, 6));
   TEST_ASSERT_NULL(sw_tables_blend(&s_t, 7));
   TEST_ASSERT_NULL(sw_tables_blend(&s_t, -1));
   TEST_ASSERT_NULL(sw_tables_blend(NULL, 0));
}

void test_dark_row_is_selected_by_light_shift_3(void)
{
   TEST_ASSERT_EQUAL_PTR(s_t.dark[1], sw_tables_dark(&s_t, 0));
   TEST_ASSERT_EQUAL_PTR(s_t.dark[1], sw_tables_dark(&s_t, 7));
   TEST_ASSERT_EQUAL_PTR(s_t.dark[2], sw_tables_dark(&s_t, 8));
   TEST_ASSERT_EQUAL_PTR(s_t.dark[17], sw_tables_dark(&s_t, 128));
   TEST_ASSERT_EQUAL_PTR(s_t.dark[32], sw_tables_dark(&s_t, 254));
   TEST_ASSERT_NULL(sw_tables_dark(&s_t, 255));
   TEST_ASSERT_NULL(sw_tables_dark(&s_t, -1));
   TEST_ASSERT_NULL(sw_tables_dark(&s_t, 256));
   TEST_ASSERT_NULL(sw_tables_dark(NULL, 10));
}

/* ---- game-data lane (local only) ----------------------------------------- */

static size_t count_diff(const uint8_t *a, const uint8_t *b, size_t n)
{
   size_t i, d = 0;
   for (i = 0; i < n; i++)
      if (a[i] != b[i])
         d++;
   return d;
}

void test_vanilla_pl2_tables_match_the_generator_exactly(void)
{
   const char *dir = getenv("DS1EDIT_TEST_PL2_DIR");
   int act;

   if ((dir == NULL) || (dir[0] == 0))
      TEST_IGNORE_MESSAGE("DS1EDIT_TEST_PL2_DIR not set: vanilla 1.13c Pal.PL2 check not run");

   for (act = 0; act < 5; act++)
   {
      char path[600], msg[300];
      FILE *f;
      uint8_t *pl2 = (uint8_t *) malloc(SW_PL2_FULL_SIZE + 1);
      size_t n, dk, a25, a50, a75, ad, mu, lu;
      RGBA_PALETTE raw;
      int L;

      snprintf(path, sizeof(path), "%s/pal%d.bin", dir, act);
      f = fopen(path, "rb");
      TEST_ASSERT_NOT_NULL_MESSAGE(f, path);
      n = fread(pl2, 1, SW_PL2_FULL_SIZE + 1, f);
      fclose(f);
      snprintf(msg, sizeof(msg), "%s is %u bytes, not a full Pal.PL2", path, (unsigned) n);
      TEST_ASSERT_EQUAL_size_t_MESSAGE((size_t) SW_PL2_FULL_SIZE, n, msg);

      palette_d2_to_rgba(pl2, (long) n, NULL, &raw);
      sw_tables_generate(&s_t, &raw);

      dk = 0;
      for (L = 1; L <= 32; L++)
         dk += count_diff(s_t.dark[L], pl2 + SW_PL2_OFF_DARK + (L - 1) * 256, 256);
      a25 = count_diff(&s_t.alpha25[0][0], pl2 + SW_PL2_OFF_ALPHA25, 65536);
      a50 = count_diff(&s_t.alpha50[0][0], pl2 + SW_PL2_OFF_ALPHA50, 65536);
      a75 = count_diff(&s_t.alpha75[0][0], pl2 + SW_PL2_OFF_ALPHA75, 65536);
      ad = count_diff(&s_t.add[0][0], pl2 + SW_PL2_OFF_ADD, 65536);
      mu = count_diff(&s_t.mul[0][0], pl2 + SW_PL2_OFF_MUL, 65536);
      lu = count_diff(&s_t.lum_alpha[0][0], pl2 + SW_PL2_OFF_LUMA, 65536);
      snprintf(msg, sizeof(msg),
               "act %d mismatches generator vs file: dark %u alpha25 %u alpha50 %u alpha75 %u add %u mul %u lum_alpha %u",
               act + 1, (unsigned) dk, (unsigned) a25, (unsigned) a50, (unsigned) a75,
               (unsigned) ad, (unsigned) mu, (unsigned) lu);
      TEST_MESSAGE(msg);
      TEST_ASSERT_EQUAL_size_t_MESSAGE(0, dk + a25 + a50 + a75 + ad + mu + lu, msg);
      free(pl2);
   }
}

int main(void)
{
   UNITY_BEGIN();
   RUN_TEST(test_generated_alpha_tables_follow_the_d2cmp_formula);
   RUN_TEST(test_generated_tables_are_not_symmetric);
   RUN_TEST(test_generated_add_multiply_lum_alpha_follow_the_formulas);
   RUN_TEST(test_generated_darkness_follows_the_formula_for_all_32_rows);
   RUN_TEST(test_generated_bright_is_the_slot70_table);
   RUN_TEST(test_nearest_includes_index_zero);
   RUN_TEST(test_full_pl2_tables_are_copied_byte_for_byte);
   RUN_TEST(test_short_pl2_falls_back_to_the_formulas);
   RUN_TEST(test_blend_selector_maps_every_trans_b);
   RUN_TEST(test_dark_row_is_selected_by_light_shift_3);
   RUN_TEST(test_vanilla_pl2_tables_match_the_generator_exactly);
   return UNITY_END();
}
