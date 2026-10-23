/* Derived from win_ds1edit by Paul Siramy.
 * See NOTICE at the repository root for attribution and license status. */

#include <string.h>
#include <math.h>
#include "structs.h"
#include "ui/ui_assets.h"
#include "error.h"
#include "core/ds1.h"
#include "core/txtread.h"
#include "core/dt1.h"
#include "core/palette.h"
#include "core/mpq_index.h"
#include "mpq/MpqView.h"
#include "core/area_browser.h"
#include "config.h"
#include "ui/props_panel.h"
#include "misc.h"
#include "render/present.h"
#include "render/render_select.h"

// ==========================================================================
// make a palette from the original one, with the current gamma correction
void misc_pal_d2_2_vga(int pal_idx)
{
   palette_d2_to_rgba(
       glb_ds1edit.d2_pal[pal_idx],
       glb_ds1edit.pal_size[pal_idx],
       glb_ds1edit.gamma_table[glb_ds1edit.cur_gamma],
       &glb_ds1edit.vga_pal[pal_idx]);
}

// ==========================================================================
// helper of the qsort function, same order as in the game
int misc_qsort_helper_block_table_1(const void *e1, const void *e2)
{
   BLOCK_TABLE_S *bt1, *bt2;
   long n1 = 0, n2 = 0;

   bt1 = (BLOCK_TABLE_S *)e1;
   bt2 = (BLOCK_TABLE_S *)e2;
   if (bt1->orientation != bt2->orientation)
   {
      n1 = bt1->orientation;
      n2 = bt2->orientation;
   }
   else if (bt1->main_index != bt2->main_index)
   {
      n1 = bt1->main_index;
      n2 = bt2->main_index;
   }
   else if (bt1->sub_index != bt2->sub_index)
   {
      n1 = bt1->sub_index;
      n2 = bt2->sub_index;
   }
   else if (bt1->dt1_idx != bt2->dt1_idx)
   {
      n1 = bt1->dt1_idx_for_ds1;
      n2 = bt2->dt1_idx_for_ds1;

      if (n1 == 0)
         n1 = DT1_MAX;
      if (n2 == 0)
         n2 = DT1_MAX;
   }
   else if (bt1->rarity != bt2->rarity)
   {
      n1 = bt1->rarity;
      n2 = bt2->rarity;
   }
   else if (bt1->block_idx != bt2->block_idx)
   {
      n1 = bt1->block_idx;
      n2 = bt2->block_idx;
   }
   return n1 - n2;
}

// ==========================================================================
// helper of the qsort function, order for the end-user
int misc_qsort_helper_block_table_2(const void *e1, const void *e2)
{
   BLOCK_TABLE_S *bt1, *bt2;
   long n1 = 0, n2 = 0;

   bt1 = (BLOCK_TABLE_S *)e1;
   bt2 = (BLOCK_TABLE_S *)e2;

   /*
      if (bt1->dt1_idx != bt2->dt1_idx)
      {
         n1 = bt1->dt1_idx;
         n2 = bt2->dt1_idx;
      }
      else
   */
   if (bt1->main_index != bt2->main_index)
   {
      n1 = bt1->main_index;
      n2 = bt2->main_index;
   }
   else if (bt1->orientation != bt2->orientation)
   {
      n1 = bt1->orientation;
      n2 = bt2->orientation;
   }
   else if (bt1->sub_index != bt2->sub_index)
   {
      n1 = bt1->sub_index;
      n2 = bt2->sub_index;
   }

   // ----------------
   else if (bt1->dt1_idx != bt2->dt1_idx)
   {
      n1 = bt1->dt1_idx;
      n2 = bt2->dt1_idx;
   }
   // ----------------

   else if (bt1->rarity != bt2->rarity)
   {
      n1 = bt1->rarity;
      n2 = bt2->rarity;
   }
   else if (bt1->block_idx != bt2->block_idx)
   {
      n1 = bt1->block_idx;
      n2 = bt2->block_idx;
   }
   return n1 - n2;
}

// ==========================================================================
// after the 1st qsort, find the tiles the game will use
// it handles conflicts, and rarity of the tiles
void misc_check_tiles_conflicts(int ds1_idx)
{
   BLOCK_TABLE_S *bt = glb_ds1[ds1_idx].block_table;
   long old_o, old_m, old_s, o, m, s;
   int old_d, d, done = FALSE, done2, start_i = 0, i, end_i, r;
   int last_block, first_block;
   int bt_max = glb_ds1[ds1_idx].bt_num, b;
   long sum_rarity, max_rarity;

   /* Entry 0 is the synthetic "no tile" block. It has rarity -1 and is
    * never a candidate for a DS1 cell. */
   if (bt_max <= 1)
      return;
   start_i = 1;

   while (!done)
   {
      old_o = bt[start_i].orientation;
      old_m = bt[start_i].main_index;
      old_s = bt[start_i].sub_index;
      old_d = bt[start_i].dt1_idx;

      bt[start_i].used_by_game = bt[start_i].used_by_editor = FALSE;

      // how many tiles have the same Orientation / Main index / Sub index ?
      done2 = FALSE;
      sum_rarity = bt[start_i].rarity;
      last_block = start_i;
      i = start_i + 1;
      max_rarity = bt[start_i].rarity > 0 ? bt[start_i].rarity : -1;
      if (bt[start_i].rarity)
         first_block = start_i;
      else
         first_block = -1;
      while (!done2)
      {
         if (i >= bt_max)
         {
            done2 = TRUE;
            break;
         }
         o = bt[i].orientation;
         m = bt[i].main_index;
         s = bt[i].sub_index;
         d = bt[i].dt1_idx;
         r = bt[i].rarity;
         if ((old_o != o) || (old_m != m) || (old_s != s))
            done2 = TRUE;
         else
         {
            bt[i].used_by_game = bt[i].used_by_editor = FALSE;
            if (d == old_d)
               last_block = i; // last block of the first dt1
            if (r)
            {
               if (first_block == -1)
                  first_block = i; // first block having a rarity
                                   //    (whichever the dt1 is is)
               if (r > max_rarity)
               {
                  first_block = i;
                  max_rarity = r;
               }
            }
            sum_rarity += r;
            i++;
         }
      }
      end_i = i - 1;

      // which one of these tiles will use the game & the editor ?
      if (sum_rarity == 0)
      {
         // only last block of the first dt1
         bt[last_block].used_by_game = bt[last_block].used_by_editor = TRUE;
      }
      else
      {
         // editor : only first block having the highest rarity
         bt[first_block].used_by_editor = TRUE;

         // game   : same, but also others which have a non-zero rarity
         for (b = start_i; b <= end_i; b++)
         {
            if (bt[b].rarity)
               bt[b].used_by_game = TRUE;
         }
      }

      // next
      if (i >= bt_max)
         done = TRUE;
      else
         start_i = i;
   }
}

// ==========================================================================
// make the block table of 1 ds1
void misc_make_block_table(int ds1_idx)
{
   BLOCK_TABLE_S *bt_ptr;
   BLOCK_S *b_ptr;
   char tmp_str[80];
   int i, d, b, size, n = 0;

   for (i = 0; i < DT1_IN_DS1_MAX; i++)
   {
      d = glb_ds1[ds1_idx].dt1_idx[i];
      if (d != -1)
         n += glb_dt1[d].block_num;
   }
   n++;
   size = sizeof(BLOCK_TABLE_S) * n;
   glb_ds1[ds1_idx].block_table = (BLOCK_TABLE_S *)malloc(size);
   if (glb_ds1[ds1_idx].block_table == NULL)
   {
      sprintf(tmp_str, "make_block_table(%i), not enough mem for %i bytes\n",
              ds1_idx, size);
      ds1edit_error(tmp_str);
   }
   memset(glb_ds1[ds1_idx].block_table, 0, size);
   glb_ds1[ds1_idx].bt_num = n;

   // fill it
   bt_ptr = glb_ds1[ds1_idx].block_table;

   bt_ptr->orientation = -1;
   bt_ptr->main_index = -1;
   bt_ptr->sub_index = -1;
   bt_ptr->rarity = -1;
   bt_ptr->dt1_idx_for_ds1 = -1;
   bt_ptr->dt1_idx = -1;
   bt_ptr->block_idx = -1;
   bt_ptr->roof_y = -1;
   bt_ptr->type = -1;
   bt_ptr->zero_line = -1;
   bt_ptr->corner_pair_idx = -1;
   bt_ptr++;

   for (i = 0; i < DT1_IN_DS1_MAX; i++)
   {
      d = glb_ds1[ds1_idx].dt1_idx[i];
      if (d != -1)
      {
         b_ptr = glb_dt1[d].bh_buffer;
         for (b = 0; b < glb_dt1[d].block_num; b++)
         {
            // sort-key
            bt_ptr->orientation = b_ptr->orientation;
            bt_ptr->main_index = b_ptr->main_index;
            bt_ptr->sub_index = b_ptr->sub_index;
            bt_ptr->rarity = b_ptr->rarity;

            // datas
            bt_ptr->dt1_idx_for_ds1 = i;
            bt_ptr->dt1_idx = d;
            bt_ptr->block_idx = b;
            bt_ptr->roof_y = 0;
            bt_ptr->zero_line = 0;
            bt_ptr->corner_pair_idx = -1;

            // type
            if (bt_ptr->orientation == 0)
            {
               // floor
               bt_ptr->zero_line = 0;
               if (b_ptr->animated == 0x01)
               {
                  // animated
                  bt_ptr->type = BT_ANIMATED;
               }
               else
               {
                  // static
                  bt_ptr->type = BT_STATIC;
               }
            }
            else if (bt_ptr->orientation == 13)
            {
               // shadow
               bt_ptr->type = BT_SHADOW;
               bt_ptr->zero_line = -b_ptr->size_y;
            }
            else
            {
               // walls
               if ((bt_ptr->orientation == 10) || (bt_ptr->orientation == 11))
               {
                  // special
                  bt_ptr->type = BT_SPECIAL;
                  bt_ptr->zero_line = -b_ptr->size_y;
               }
               else if (bt_ptr->orientation == 15)
               {
                  // roof
                  bt_ptr->type = BT_ROOF;
                  bt_ptr->roof_y = b_ptr->roof_y;
                  bt_ptr->zero_line = 0;
               }
               else if (bt_ptr->orientation < 15)
               {
                  // wall up
                  bt_ptr->type = BT_WALL_UP;
                  bt_ptr->zero_line = -b_ptr->size_y;
               }
               else if (bt_ptr->orientation > 15)
               {
                  // wall down
                  bt_ptr->type = BT_WALL_DOWN;
                  bt_ptr->zero_line = 96;
               }
            }

            // next elements
            bt_ptr++;
            b_ptr++;
         }
      }
   }

   // display dt1 idx & file, to help user
   printf("\ndt1_idx file\n"
          "------- ---------------------------------------------------------------------\n");
   for (d = 0; d < DT1_IN_DS1_MAX; d++)
   {
      if (glb_ds1[ds1_idx].dt1_idx[d] != -1)
      {
         for (i = 0; i < DT1_MAX; i++)
         {
            if (i == glb_ds1[ds1_idx].dt1_idx[d])
            {
               if (glb_dt1[i].ds1_usage > 0)
                  printf("%7i %s\n", i, glb_dt1[i].name);
            }
         }
      }
   }

   // sort it for conflict
   qsort(glb_ds1[ds1_idx].block_table, n, sizeof(BLOCK_TABLE_S),
         misc_qsort_helper_block_table_1);

   // conflicts managment
   misc_check_tiles_conflicts(ds1_idx);

   // sort it for useability
   qsort(glb_ds1[ds1_idx].block_table, n, sizeof(BLOCK_TABLE_S),
         misc_qsort_helper_block_table_2);

   // display it
   printf("\nsorted block_table of glb_ds1[%i] (%i blocks) :\n", ds1_idx, n);
   printf("block orientation main_idx sub_idx frame dt1_idx blk_idx roof_y type line0\n");
   printf("----- ----------- -------- ------- ----- ------- ------- ------ ---- -----\n");
   for (b = 0; b < glb_ds1[ds1_idx].bt_num; b++)
   {
      if (glb_ds1[ds1_idx].block_table[b].orientation == 3)
      {
         glb_ds1[ds1_idx].block_table[b].corner_pair_idx =
             misc_seach_block_or4(
                 ds1_idx,
                 glb_ds1[ds1_idx].block_table,
                 b + 1,
                 glb_ds1[ds1_idx].block_table[b].main_index,
                 glb_ds1[ds1_idx].block_table[b].sub_index);
      }

      printf("%5i %11li %8li %7li %5li %7li %7li %6i %4i %5i",
             b,
             glb_ds1[ds1_idx].block_table[b].orientation,
             glb_ds1[ds1_idx].block_table[b].main_index,
             glb_ds1[ds1_idx].block_table[b].sub_index,
             glb_ds1[ds1_idx].block_table[b].rarity,
             (long)glb_ds1[ds1_idx].block_table[b].dt1_idx,
             (long)glb_ds1[ds1_idx].block_table[b].block_idx,
             glb_ds1[ds1_idx].block_table[b].roof_y,
             glb_ds1[ds1_idx].block_table[b].type,
             glb_ds1[ds1_idx].block_table[b].zero_line);
      glb_ds1[ds1_idx].block_table[b].conflict = FALSE;
      if (glb_ds1[ds1_idx].block_table[b].rarity == 0)
      {
         if (b > 1)
         {
            if ((glb_ds1[ds1_idx].block_table[b].orientation == glb_ds1[ds1_idx].block_table[b - 1].orientation) &&
                (glb_ds1[ds1_idx].block_table[b].main_index == glb_ds1[ds1_idx].block_table[b - 1].main_index) &&
                (glb_ds1[ds1_idx].block_table[b].sub_index == glb_ds1[ds1_idx].block_table[b - 1].sub_index))
               glb_ds1[ds1_idx].block_table[b].conflict = TRUE;
         }
         if (b < (glb_ds1[ds1_idx].bt_num - 1))
         {
            if ((glb_ds1[ds1_idx].block_table[b].orientation == glb_ds1[ds1_idx].block_table[b + 1].orientation) &&
                (glb_ds1[ds1_idx].block_table[b].main_index == glb_ds1[ds1_idx].block_table[b + 1].main_index) &&
                (glb_ds1[ds1_idx].block_table[b].sub_index == glb_ds1[ds1_idx].block_table[b + 1].sub_index))
               glb_ds1[ds1_idx].block_table[b].conflict = TRUE;
         }
      }
      if (glb_ds1[ds1_idx].block_table[b].conflict)
         printf(" *");
      printf("\n");
   }
}

// ==========================================================================
// The gamma value behind each GC_* enumerator: 0.60 .. 1.00 in 0.02 steps,
// then 1.10 .. 3.00 in 0.10 steps. 41 curves, matching GC_MAX.
double misc_gamma_value(int gt)
{
   if (gt < 0)   gt = 0;
   if (gt >= GC_MAX) gt = GC_MAX - 1;

   if (gt <= 20)                       // GC_060 .. GC_100
      return 0.60 + (0.02 * (double) gt);
   return 1.10 + (0.10 * (double) (gt - 21));   // GC_110 .. GC_300
}

// ==========================================================================
// Build the gamma correction tables.
//
// This used to read data/gamma.dat and fatal-exit if it was missing. That
// file is 41 x 256 bytes of round(255 * (i/255)^(1/g)) and nothing else --
// verified byte-identical against the generated values for all 41 curves --
// so computing it removes a required data file rather than reproducing one.
void misc_read_gamma(void)
{
   int gt, i;

   fprintf(stderr, "building gamma correction tables\n");

   for (gt = GC_060; gt < GC_MAX; gt++)
   {
      double inv = 1.0 / misc_gamma_value(gt);

      glb_ds1edit.gamma_table[gt][0] = 0;
      for (i = 1; i < 256; i++)
      {
         double v = 255.0 * pow((double) i / 255.0, inv);
         int    n = (int) (v + 0.5);
         if (n < 0)   n = 0;
         if (n > 255) n = 255;
         glb_ds1edit.gamma_table[gt][i] = (UBYTE) n;
      }
   }
}

// ==========================================================================
// update all the palettes with the current gamma correction
void misc_update_pal_with_gamma(void)
{
   int i;

   for (i = 0; i < ACT_MAX; i++)
      misc_pal_d2_2_vga(i);
   misc_make_cmaps();
}

// ==========================================================================
// color map helper (no longer called directly; kept for reference)
// The logic has been moved into palette_build_select_colormap() in palette.c.

// ==========================================================================
// make (or read) all colormaps for all palettes
void misc_make_cmaps(void)
{
   CMAP_E cm;
   int a, cmap_ok;
   uint64_t pal_hash[ACT_MAX];
   char tmp[512];
   FILE *out, *in;

   for (a = 0; a < ACT_MAX; a++)
   {
      long b;
      pal_hash[a] = UINT64_C(14695981039346656037);
      for (b = 0; glb_ds1edit.d2_pal[a] != NULL &&
                  b < glb_ds1edit.pal_size[a]; b++)
         pal_hash[a] = (pal_hash[a] ^ glb_ds1edit.d2_pal[a][b])
                     * UINT64_C(1099511628211);
   }
   printf("\n");
   for (cm = 0; cm < CM_MAX; cm++)
   {
      for (a = 0; a < ACT_MAX; a++)
      {
         fprintf(stderr, ".");
         /* Include the PL2 content and gamma in the cache key. A different
          * mod or palette curve must never reuse an old color lookup table. */
         snprintf(tmp, sizeof(tmp), "%scmap2_%i_%i_%016llx_g%i.bin",
                  glb_ds1edit_data_dir, a, cm,
                  (unsigned long long)pal_hash[a], glb_ds1edit.cur_gamma);
         cmap_ok = FALSE;
         if (a5_file_exists(tmp))
         {
            // load the colormap from disk, instead of making it
            in = fopen(tmp, "rb");
            if (in == NULL)
               printf("can't read %s\n", tmp);
            else
            {
               printf("loading %s\n", tmp);
               cmap_ok = fread(&glb_ds1edit.cmap[cm][a],
                               sizeof(INDEX_COLORMAP), 1, in) == 1;
               fclose(in);
            }
         }

         if (cmap_ok == FALSE)
         {
            // not found or can't be open, so create it

            if (cm == CM_SELECT)
            {
               palette_build_select_colormap(
                   &glb_ds1edit.vga_pal[a],
                   &glb_ds1edit.cmap[cm][a]);
            }
            else if (cm == CM_TRANS)
            {
               palette_build_trans_colormap(
                   &glb_ds1edit.vga_pal[a],
                   &glb_ds1edit.cmap[cm][a]);
            }
            else if (cm == CM_SHADOW)
            {
               palette_build_shadow_colormap(
                   glb_ds1edit.d2_pal[a],
                   glb_ds1edit.pal_size[a],
                   &glb_ds1edit.cmap[cm][a]);
            }

            out = fopen(tmp, "wb");
            if (out == NULL)
               printf("can't write %s\n", tmp);
            else
            {
               printf("saving %s\n", tmp);
               fwrite(&glb_ds1edit.cmap[cm][a], sizeof(INDEX_COLORMAP), 1, out);
               fclose(out);
            }
         }
      }
   }
}

// ==========================================================================
// try to load 1 palette from the data\ directory
int misc_load_pal_from_disk(int pal_idx)
{
   char tmp[100];
   FILE *in;
   long size;

   sprintf(tmp, "%spal%i.bin", glb_ds1edit_data_dir, pal_idx);
   if (a5_file_exists(tmp))
   {
      // load the palette from disk, instead of mpq
      in = fopen(tmp, "rb");
      if (in == NULL)
         printf("can't read %s\n", tmp);
      else
      {
         // size
         fseek(in, 0, SEEK_END);
         size = ftell(in);
         fseek(in, 0, SEEK_SET);

         // malloc
         glb_ds1edit.d2_pal[pal_idx] = (UBYTE *)malloc(size);
         if (glb_ds1edit.d2_pal[pal_idx] == NULL)
         {
            sprintf(tmp, "misc_load_pal_from_disk() : "
                         "not enough mem (%li bytes) for palette %i",
                    size, pal_idx);
            ds1edit_error(tmp);
         }

         // filling it
         printf("loading %s\n", tmp);
         fread(glb_ds1edit.d2_pal[pal_idx], size, 1, in);
         fclose(in);
         glb_ds1edit.pal_size[pal_idx] = size;
         return TRUE;
      }
   }
   return FALSE;
}

// ==========================================================================
// save the palette in the data\ directory (for quicker access next time)
void misc_save_pal_on_disk(int pal_idx, UBYTE *d2_pal_ptr)
{
   char tmp[100];
   FILE *out;

   sprintf(tmp, "%spal%i.bin", glb_ds1edit_data_dir, pal_idx);
   out = fopen(tmp, "wb");
   if (out == NULL)
      printf("can't write %s\n", tmp);
   else
   {
      printf("saving %s\n", tmp);
      fwrite(d2_pal_ptr, glb_ds1edit.pal_size[pal_idx], 1, out);
      fclose(out);
   }
}

// ==========================================================================
// own version of fgets()
// any special char means End Of String now, but NOT spaces !
int misc_my_fgets(char *dst, int max, FILE *in)
{
   int i = 0, c;

   if (max <= 0)
      return 0;

   for (;;)
   {
      c = fgetc(in);
      if (c == EOF)
      {
         dst[i] = 0;
         if (i)
            return 1;
         else
            return 0;
      }
      if ((i >= (max - 1)) || (c < 32))
      {
         dst[i] = 0;
         while ((c < 32) && (c != EOF))
            c = fgetc(in);
         if (c != EOF)
            ungetc(c, in);
         return 1;
      }
      dst[i] = c;
      i++;
   }
}

// ==========================================================================
// return start of ds1 file to open (multiple ds1 to open mode)
char *misc_search_name(char *tmp)
{
   int max, i = 0;

   max = strlen(tmp);
   if (max < 1)
      return NULL;

   // skip spaces
   while ((i < max) && (tmp[i] <= 32))
      i++;
   if (i >= max)
      return NULL;

   // skip 1st number
   while ((i < max) && (tmp[i] > 32))
      i++;
   if (i >= max)
      return NULL;

   // skip spaces
   while ((i < max) && (tmp[i] <= 32))
      i++;
   if (i >= max)
      return NULL;

   // skip 2nd number
   while ((i < max) && (tmp[i] > 32))
      i++;
   if (i >= max)
      return NULL;

   // skip spaces
   while ((i < max) && (tmp[i] <= 32))
      i++;
   if (i >= max)
      return NULL;

   // found name
   return &tmp[i];
}

// ==========================================================================
// open 1 ds1, & all the dt1 it needs
//
// `type` and `def` may be -1 when the caller doesn't know them (CLI without
// -t/-d, INI row missing the params, etc.). In that case we consult the
// preset index for the DS1's basename and fill in whatever's missing. This
// is the "no more DrTester hunting" path: running `ds1edit foo.ds1` with no
// other args now resolves to the correct tileset + palette automatically,
// provided foo.ds1 is referenced by LvlPrest.txt.
/* Where time goes while opening maps. Reset by the caller, reported after a
   group finishes; see area_browser_open_group. */
DS1_OPEN_PROFILE_S glb_open_profile;

static double open_now_ms(void)
{
   return al_get_time() * 1000.0;
}

/* Old DS1s carry .tg1 tile names. The game archives store the corresponding
 * .dt1 files. Only consult this list when the TXT chain has no usable type. */
static void misc_load_ds1_tile_fallback(int ds1_idx)
{
   DS1_S *ds1 = &glb_ds1[ds1_idx];
   const char *p = (const char *)ds1->file_buff;
   const char *end = p != NULL ? p + ds1->file_len : NULL;
   int slot = 1, loaded = 0, i;
   char editor_path[256];

   for (i = 0; i < DT1_IN_DS1_MAX; i++) ds1->dt1_idx[i] = -1;
   snprintf(editor_path, sizeof(editor_path), "%sds1edit.dt1", glb_ds1edit_data_dir);
   ds1->dt1_idx[0] = dt1_add_special(editor_path);

   while (p != NULL && p < end && slot < DT1_IN_DS1_MAX)
   {
      const char *term = (const char *)memchr(p, 0, (size_t)(end - p));
      const char *rel;
      char path[512], *probe = NULL;
      long probe_len = 0;
      size_t len;
      if (term == NULL) break;
      rel = p;
      while (*rel == '/' || *rel == '\\') rel++;
      if (strnicmp(rel, "d2\\", 3) == 0 || strnicmp(rel, "d2/", 3) == 0)
         rel += 3;
      if (strnicmp(rel, "DS1EDIT_", 8) == 0) { p = term + 1; continue; }
      if (strnicmp(rel, "data\\global\\tiles\\", 18) == 0 ||
          strnicmp(rel, "data/global/tiles/", 18) == 0)
         snprintf(path, sizeof(path), "%s", rel);
      else
         snprintf(path, sizeof(path), "%s%s", glb_tiles_path, rel);
      len = strlen(path);
      if (len >= 4 && stricmp(path + len - 4, ".tg1") == 0)
         memcpy(path + len - 4, ".dt1", 5);
      else if (len < 4 || stricmp(path + len - 4, ".dt1") != 0)
      {
         p = term + 1;
         continue;
      }
      if (misc_load_mpq_file(path, &probe, &probe_len, FALSE) != -1)
      {
         free(probe);
         ds1->dt1_idx[slot] = dt1_add(path);
         if (ds1->dt1_idx[slot] >= 0) { loaded++; slot++; }
      }
      else
         fprintf(stderr, "DS1 fallback tile not found: %s\n", path);
      p = term + 1;
   }
   printf("DS1 tile fallback: loaded %d DT1 file(s)\n", loaded);
}

void misc_open_1_ds1(int ds1_idx, char *name, int type, int def,
                     int new_width, int new_height)
{
   char error[768];

   if (misc_open_1_ds1_checked(ds1_idx, name, type, def, new_width, new_height,
                               error, sizeof(error)) != 0)
      ds1edit_error(error);
}

int misc_open_1_ds1_checked(int ds1_idx, char *name, int type, int def,
                            int new_width, int new_height,
                            char *error, size_t error_cap)
{
   double t0;
   const PRESET_ENTRY_S *preset;
   int rc;

   // ds1
   printf("\nreading ds1 : %s\n", name);
   fflush(stdout);
   fprintf(stderr, "reading %s...", name);
   t0 = open_now_ms();
   rc = ds1_read_checked(name, ds1_idx, new_width, new_height, error, error_cap);
   glb_open_profile.ds1_read_ms += open_now_ms() - t0;
   if (rc != 0)
   {
      /* the slot is empty again; nothing below may touch it */
      fprintf(stderr, "failed\n");
      return -1;
   }
   fprintf(stderr, "done\n");

   preset = mpq_index_find_by_ds1_path(name, NULL);
   if (preset == NULL && strchr(name, '/') == NULL && strchr(name, '\\') == NULL)
      preset = mpq_index_find_by_ds1_name(glb_ds1[ds1_idx].filename, NULL);

   // Auto-resolve missing LvlPrest.Def / LvlTypes.Id from the preset index.
   // Explicit values passed by the caller always win.
   if (type == -1 || def == -1)
   {
      const char *base = glb_ds1[ds1_idx].filename;
      const PRESET_ENTRY_S *hit = preset;
      if (hit != NULL)
      {
         if (def == -1)
            def = hit->def;
         if (type == -1 && hit->level_type > 0)
            type = hit->level_type;
         fprintf(stdout,
                 "auto-resolve: %s -> preset \"%s\" (type=%d def=%d act=%d)\n",
                 base, hit->name, hit->level_type, hit->def, hit->act);
         fprintf(stderr,
                 "auto-resolve: %s -> type=%d def=%d\n", base, type, def);
      }
      else
      {
         fprintf(stderr,
                 "auto-resolve: %s not in preset index, falling back\n",
                 base ? base : "(null)");
      }
   }

   // lvl*.txt (and loading dt1 from mpq)
   fprintf(stderr, "searching Dt1Mask...");
   t0 = open_now_ms();
   read_lvlprest_txt(ds1_idx, def);
   glb_open_profile.lvlprest_ms += open_now_ms() - t0;
   fprintf(stderr, "done\n");

   printf("\nloading dt1 from mpq...\n");
   t0 = open_now_ms();
   if (type > 0)
      glb_ds1[ds1_idx].txt_act = read_lvltypes_txt(ds1_idx, type);
   else
   {
      glb_ds1[ds1_idx].txt_act = 0;
      misc_load_ds1_tile_fallback(ds1_idx);
   }
   if (glb_ds1[ds1_idx].txt_act < 1 || glb_ds1[ds1_idx].txt_act > 5)
      if (preset != NULL && preset->act >= 1 && preset->act <= 5)
         glb_ds1[ds1_idx].txt_act = preset->act;
   glb_open_profile.lvltypes_dt1_ms += open_now_ms() - t0;
   printf("\ndone\n");
   printf("txt_act = %i\n", glb_ds1[ds1_idx].txt_act);
   if (glb_ds1edit.cmd_line.debug_mode == TRUE)
   {
      int resolved_act = palette_resolve_act(glb_ds1[ds1_idx].txt_act,
                                             glb_ds1[ds1_idx].act);

      printf("palette resolve: ds1=\"%s\" ds1_act=%ld txt_act=%d resolved_act=%d palette_idx=%d\n",
             glb_ds1[ds1_idx].filename,
             glb_ds1[ds1_idx].act,
             glb_ds1[ds1_idx].txt_act,
             resolved_act,
             resolved_act - 1);
   }

   // make the block_table of this ds1
   t0 = open_now_ms();
   misc_make_block_table(ds1_idx);

   // prop to index in block table
   ds1_make_prop_2_block(ds1_idx);
   glb_open_profile.block_table_ms += open_now_ms() - t0;

   glb_open_profile.maps++;
   return 0;
}

// ==========================================================================
// open 1 ds1, and all the the dt1 it'll use
void misc_open_1_ds1_force_dt1(int ds1_idx)
{
   int d;
   char *ds1_name = glb_ds1edit.cmd_line.ds1_filename;
   int new_width = glb_ds1edit.cmd_line.resize_width;
   int new_height = glb_ds1edit.cmd_line.resize_height;
   char ds1edt_file[] = "ds1edit.dt1";
   char tmp[150];

   // ds1
   printf("\nreading ds1 : %s\n", ds1_name);
   fflush(stdout);
   fprintf(stderr, "reading %s...", ds1_name);
   ds1_read(ds1_name, ds1_idx, new_width, new_height);
   fprintf(stderr, "done\n");

   // always open ds1edit.dt1
   sprintf(tmp, "%s%s", glb_ds1edit_data_dir, ds1edt_file);
   printf("\nwant to read a dt1 : %s\n", tmp);
   glb_ds1[ds1_idx].dt1_idx[0] = dt1_add_special(tmp);

   // opening other dt1
   for (d = 0; d < DT1_IN_DS1_MAX; d++)
      glb_ds1[ds1_idx].dt1_idx[d + 1] = -1;

   printf("\nloading dt1 from disk...\n");

   for (d = 0; d < glb_ds1edit.cmd_line.dt1_list_num; d++)
   {
      printf("\nwant to read a dt1 : %s\n", glb_ds1edit.cmd_line.dt1_list_filename[d]);
      glb_ds1[ds1_idx].dt1_idx[d + 1] = dt1_add_special(glb_ds1edit.cmd_line.dt1_list_filename[d]);
   }

   glb_ds1[ds1_idx].txt_act = glb_ds1[ds1_idx].act;
   printf("\ndone\n");

   // make the block_table of this ds1
   misc_make_block_table(ds1_idx);

   // prop to index in block table
   ds1_make_prop_2_block(ds1_idx);
}

// ==========================================================================
// loop for opening several ds1
void misc_open_several_ds1(char *filename)
{
   FILE *in;
   int type, def, ret, ds1_idx = 0;
   char tmp[1000], *name;

   in = fopen(filename, "rt");
   if (in == NULL)
   {
      sprintf(tmp, "misc_open_several_ds1(), can't open %s", filename);
      ds1edit_error(tmp);
   }

   ret = misc_my_fgets(tmp, sizeof(tmp), in);
   while (ret != 0)
   {
      sscanf(tmp, "%i %i", &type, &def);
      name = misc_search_name(tmp);

      // read the ds1
      if (glb_ds1edit.cmd_line.dt1_list_num != -1)
      {
         // force dt1
         misc_open_1_ds1_force_dt1(ds1_idx);
      }
      else
      {
         // find dt1 list from .txt
         misc_open_1_ds1(
             ds1_idx,
             name,
             type,
             def,
             glb_ds1edit.cmd_line.resize_width,
             glb_ds1edit.cmd_line.resize_height);
      }

      ds1_idx++;
      ret = misc_my_fgets(tmp, sizeof(tmp), in);
   }

   fclose(in);
}

// ==========================================================================
// load the sub-tile images and build the walkable-info overlays
void misc_walkable_tile_info(void)
{
   static char imgname[11][30] = {
       {UI_DIR "bit0.png"},
       {UI_DIR "bit1.png"},
       {UI_DIR "bit2.png"},
       {UI_DIR "bit3.png"},
       {UI_DIR "bit4.png"},
       {UI_DIR "bit5.png"},
       {UI_DIR "bit6.png"},
       {UI_DIR "bit7.png"},
       {UI_DIR "bit8.png"},
       {UI_DIR "st_nowalk.png"},
       {UI_DIR "st_nojump.png"}};
   int loop, i, x0, y0, z, w = 0, h = 0;
   ALLEGRO_BITMAP *tmpbmp, *subtile, *subtile2;
   char tmp[150];
   int b = 0;

   fprintf(stderr, "walkable tile infos");
   fflush(stderr);
   glb_ds1edit.subtile_help = al_load_bitmap(UI_DIR "st_help.png");
   if (glb_ds1edit.subtile_help == NULL)
   {
      sprintf(tmp, "misc_walkable_tile_info(), can't open %s",
              UI_DIR "st_help.png");
      ds1edit_error(tmp);
   }

   for (loop = 0; loop < 11; loop++)
   {
      fprintf(stderr, ".");
      fflush(stderr);
      tmpbmp = al_load_bitmap(imgname[loop]);
      if (tmpbmp == NULL)
      {
         sprintf(tmp, "misc_walkable_tile_info(), can't open %s",
                 imgname[loop]);
         ds1edit_error(tmp);
      }
      for (i = 0; i < 25; i++)
      {
         subtile = al_create_bitmap(160, 80);
         if (subtile == NULL)
         {
            sprintf(tmp, "misc_walkable_tile_info(), can't create "
                         "the (%i - %i) bitmap ",
                    loop, i);
            ds1edit_error(tmp);
         }
         a5_clear(subtile);
         x0 = 64 - ((i / 5) * 16) + ((i % 5) * 16);
         y0 = ((i / 5) * 8) + ((i % 5) * 8);
         a5_draw_sprite(subtile, tmpbmp, x0, y0);

         if (loop < 9)
            glb_ds1edit.subtile_flag[loop][ZM_11][i] = subtile;
         else if (loop == 9)
            glb_ds1edit.subtile_nowalk[ZM_11][i] = subtile;
         else
            glb_ds1edit.subtile_nojump[ZM_11][i] = subtile;

         for (z = 0; z < ZM_MAX; z++)
         {
            if (z == ZM_11)
               continue;
            switch (z)
            {
            case ZM_12:
               w = 160 / 2;
               h = 80 / 2;
               break;
            case ZM_14:
               w = 160 / 4;
               h = 80 / 4;
               break;
            case ZM_18:
               w = 160 / 8;
               h = 80 / 8;
               break;
            case ZM_116:
               w = 160 / 16;
               h = 80 / 16;
               break;
            }
            subtile2 = al_create_bitmap(w, h);
            if (subtile2 == NULL)
            {
               sprintf(tmp, "misc_walkable_tile_info(), can't create "
                            "the (%i - %i) bitmap at zoom %i",
                       loop, i, z);
               ds1edit_error(tmp);
            }
            a5_clear(subtile2);
            a5_stretch_blit(subtile, subtile2, 0, 0, 160, 80, 0, 0, w, h);

            if (loop < 9)
               glb_ds1edit.subtile_flag[loop][z][i] = subtile2;
            else if (loop == 9)
               glb_ds1edit.subtile_nowalk[z][i] = subtile2;
            else
               glb_ds1edit.subtile_nojump[z][i] = subtile2;
         }
         /* subtile is now stored directly as subtile_flag/nowalk/nojump[ZM_11],
            so do NOT destroy it here */
      }
      al_destroy_bitmap(tmpbmp);
   }

   /* The per-combination bitmaps (256 masks x ZM_MAX zooms x 25 subtiles =
    * 38,400) used to be built here and were disabled because that was far too
    * slow. They are now built on first use by misc_walkable_combination(),
    * so subtile_flag[] stays alive as the source and nothing is destroyed
    * here -- the old teardown ran even with the build disabled, which is what
    * left the overlay dereferencing NULL. */
   fprintf(stderr, "\nwalkable tile infos ready (combinations built on demand)");
   fflush(stderr);

   fprintf(stderr, "\n");
   fflush(stderr);
}

// ==========================================================================
// One walkable-info overlay bitmap: the base subtile plus whichever of the
// eight flag layers `mask` selects.
//
// Built on first request and cached. Building all 38,400 upfront cost more
// than it saved -- a session touches a few dozen distinct (mask, zoom,
// subtile) triples. Returns NULL if the sources are missing, which the caller
// must tolerate.
ALLEGRO_BITMAP *misc_walkable_combination(int mask, int z, int i)
{
   ALLEGRO_BITMAP *base, *out;
   int b, w, h;

   if (mask < 0 || mask > 255) return NULL;
   if (z < 0 || z >= ZM_MAX)   return NULL;
   if (i < 0 || i >= 25)       return NULL;

   out = glb_ds1edit.subtile_flag_combination[mask][z][i];
   if (out != NULL)
      return out;

   base = glb_ds1edit.subtile_flag[0][z][i];
   if (base == NULL)
      return NULL;

   w = al_get_bitmap_width(base);
   h = al_get_bitmap_height(base);
   out = al_create_bitmap(w, h);
   if (out == NULL)
      return NULL;

   a5_clear(out);
   a5_draw_sprite(out, base, 0, 0);

   for (b = 0; b < 8; b++)
   {
      if (mask & (1 << b))
      {
         ALLEGRO_BITMAP *layer = glb_ds1edit.subtile_flag[b + 1][z][i];
         if (layer != NULL)
            a5_draw_sprite(out, layer, 0, 0);
      }
   }

   glb_ds1edit.subtile_flag_combination[mask][z][i] = out;
   return out;
}

// ==========================================================================
// search the 2nd block table index of a upper / left corner tile
// (2nd corner tile = orientation 4)
int misc_seach_block_or4(int ds1_idx, BLOCK_TABLE_S *bt_ptr, int b,
                         int m, int s)
{
   for (;;)
   {
      if (b >= glb_ds1[ds1_idx].bt_num)
         return -1;
      else
      {
         if ((bt_ptr[b].orientation == 4) &&
             (bt_ptr[b].main_index == m) &&
             (bt_ptr[b].sub_index == s))
         {
            return b;
         }
      }
      b++;
   }
}

// ==========================================================================
// fill the table with the walkable infos of all layers for 1 cell
void misc_search_walk_infos(int ds1_idx, int x, int y, UBYTE *dsttable)
{
   BLOCK_TABLE_S *bt_ptr;
   CELL_F_S *f_ptr;
   CELL_W_S *w_ptr;
   int tf, tw, b, f, w, di, bi, i;
   BLOCK_S *bh_ptr;
   UBYTE *u_ptr, all_floor_props = 0;

   tf = (y * glb_ds1[ds1_idx].floor_line) + (x * glb_ds1[ds1_idx].floor_num);
   tw = (y * glb_ds1[ds1_idx].wall_line) + (x * glb_ds1[ds1_idx].wall_num);
   f_ptr = glb_ds1[ds1_idx].floor_buff + tf;
   w_ptr = glb_ds1[ds1_idx].wall_buff + tw;

   // init
   for (i = 0; i < 25; i++)
      dsttable[i] = 0; // no flags by default
   bt_ptr = glb_ds1[ds1_idx].block_table;

   // floors
   for (f = 0; f < glb_ds1[ds1_idx].floor_num; f++)
   {
      all_floor_props |= f_ptr[f].prop1 | f_ptr[f].prop2 |
                         f_ptr[f].prop3 | f_ptr[f].prop4;
      if (f_ptr[f].prop3 & 0x02)
      {
         // this is a global unwalkable info
         for (i = 0; i < 25; i++)
            dsttable[i] |= 1;
      }
      b = f_ptr[f].bt_idx;
      if (b > 0) // not -1 and not 0
      {
         di = bt_ptr[b].dt1_idx;
         bi = bt_ptr[b].block_idx;
         bh_ptr = glb_dt1[di].bh_buffer;
         u_ptr = bh_ptr[bi].sub_tiles_flags;

         // add the flags
         for (i = 0; i < 25; i++)
            dsttable[i] |= u_ptr[i];
      }
   }

   // if no floor at all (F1 & F2 layer) the tile is completly unwalkable
   if (glb_ds1[ds1_idx].floor_num == 1)
   {
      if (f_ptr[0].prop1 == 0)
      {
         for (i = 0; i < 25; i++)
            dsttable[i] |= 1;
      }
   }
   else if (glb_ds1[ds1_idx].floor_num == 2)
   {
      if ((f_ptr[0].prop1 == 0) && (f_ptr[1].prop1 == 0))
      {
         for (i = 0; i < 25; i++)
            dsttable[i] |= 1;
      }
   }

   // walls
   for (w = 0; w < glb_ds1[ds1_idx].wall_num; w++)
   {
      if (w_ptr[w].prop3 & 0x02)
      {
         // this is a global unwalkable info
         for (i = 0; i < 25; i++)
            dsttable[i] |= 1;
      }
      b = w_ptr[w].bt_idx;
      if (b > 0) // not -1 and not 0
      {
         di = bt_ptr[b].dt1_idx;
         bi = bt_ptr[b].block_idx;
         bh_ptr = glb_dt1[di].bh_buffer;
         u_ptr = bh_ptr[bi].sub_tiles_flags;

         // add the flags
         for (i = 0; i < 25; i++)
            dsttable[i] |= u_ptr[i];

         // upper / left tile corner 2nd tile
         if (w_ptr[w].orientation == 3)
         {
            i = misc_seach_block_or4(ds1_idx,
                                     bt_ptr,
                                     b,
                                     bt_ptr[b].main_index,
                                     bt_ptr[b].sub_index);
            if (i != -1)
            {
               b = i;
               di = bt_ptr[b].dt1_idx;
               bi = bt_ptr[b].block_idx;
               bh_ptr = glb_dt1[di].bh_buffer;
               u_ptr = bh_ptr[bi].sub_tiles_flags;

               // add the flags
               for (i = 0; i < 25; i++)
                  dsttable[i] |= u_ptr[i];
            }
         }
      }
   }
}

// ==========================================================================
// load a file from mpq
//    first try in the mod directory, if not found in the 1st mpq it can
int misc_load_mpq_file(char *filename, char **buffer, long *buf_len, int output)
{
   int i, entry, max;

   // convert slash ('/') to backslash ('\\')
   // seems the mpq library expect backslash and not slash as directory separator
   strcpy(glb_ds1edit.strtmp, filename);
   max = strlen(glb_ds1edit.strtmp);
   for (i = 0; i < max; i++)
   {
      if (glb_ds1edit.strtmp[i] == '/')
         glb_ds1edit.strtmp[i] = '\\';
   }

   // 1st try in mod directory
   for (i = 0; i < MAX_MOD_DIR; i++)
   {
      entry = mod_load_in_mem(
          glb_config.mod_dir[i],
          glb_ds1edit.strtmp,
          (void **)buffer,
          buf_len,
          output);
      if (entry != -1)
      {
         if (output)
            printf(", found in %s\n", glb_config.mod_dir[i]);
         return entry;
      }
   }

   // 2nd try, in a mpq
   for (i = 0; i < MAX_MPQ_FILE; i++)
   {
      if (glb_mpq_struct[i].is_open != FALSE)
      {
         glb_mpq = &glb_mpq_struct[i];
         entry = mpq_batch_load_in_mem(
             glb_ds1edit.strtmp,
             buffer,
             buf_len,
             output);
         if (entry != -1)
         {
            if (output)
               printf(", found in %s\n", glb_config.mpq_file[i]);
            return entry;
         }
      }
   }

   // not found
   return -1;
}

// ==========================================================================
// return the column number of a txt file, given its name
int misc_get_txt_column_num(RQ_ENUM txt_idx, char *col_name)
{
   int i = 0;
   char *desc, tmp_str[256],
       txt_list[RQ_MAX][80] = {
           {"Data\\Global\\Excel\\LvlTypes.txt"},
           {"Data\\Global\\Excel\\LvlPrest.txt"},
           {"data\\obj.txt"},
           {"Data\\Global\\Excel\\Objects.txt"},
           {"Data\\Global\\Excel\\Levels.txt"},
       };

   if (txt_idx >= RQ_MAX)
      return -1;
   for (;;)
   {
      desc = glb_txt_req_ptr[txt_idx][i];
      if (desc == NULL)
      {
         sprintf(tmp_str, "misc_get_txt_column_num() :\n"
                          "   can't find <%s> in txt file <%i> <%s>\n",
                 col_name, txt_idx, txt_list[txt_idx]);
         ds1edit_error(tmp_str);
      }
      else
      {
         if (stricmp(col_name, desc) == 0)
            return i;
         else
            i++;
      }
   }
}

// ==========================================================================
int misc_is_numerical(char *str)
{
   int i, max = strlen(str);

   for (i = 0; i < max; i++)
   {
      if ((str[i] == '-') ||
          (str[i] == '+') ||
          (str[i] == '.') ||
          ((str[i] >= '0') && (str[i] <= '9')))
      {
         // ok
      }
      else
         return FALSE;
   }
   return TRUE;
}

// ==========================================================================
// correct the pl2, for making draw_sprite work as expected
void misc_pl2_correct(int i)
{
   UBYTE *bptr;
   int c;
   INDEX_COLORMAP *cmap;

   bptr = glb_ds1edit.d2_pal[i];
   for (c = 0; c < 256; c++)
   {
      cmap = (INDEX_COLORMAP *)&bptr[COF_75TRANS * 256];
      cmap->data[0][c] = c;

      cmap = (INDEX_COLORMAP *)&bptr[COF_50TRANS * 256];
      cmap->data[0][c] = c;

      cmap = (INDEX_COLORMAP *)&bptr[COF_25TRANS * 256];
      cmap->data[0][c] = c;

      cmap = (INDEX_COLORMAP *)&bptr[COF_ALPHA * 256];
      cmap->data[0][c] = c;

      cmap = (INDEX_COLORMAP *)&bptr[COF_LUMINANCE * 256];
      cmap->data[0][c] = c;

      cmap = (INDEX_COLORMAP *)&bptr[COF_ALPHABRIGHT * 256];
      cmap->data[0][c] = c;
   }
}

// ==========================================================================
// parse a command line
// return -1 if error, 0 otherwise
int misc_cmd_line_parse(int argc, char **argv)
{
   int i = 0;
   int force_dt1_present = FALSE;
   const char *ext = NULL;
   int n = 0;
   int lvltype_id_found = 0;
   int lvlprest_def_found = 0;

   // is -force_dt1 present ?
   for (i = 1; i < argc; i++)
   {
      if (stricmp(argv[i], "-force_dt1") == 0)
         force_dt1_present = TRUE; // no LvlType.txt ID and no LvlPrest.txt DEF expected in the arguments
   }

   // scan all parameters 1 by 1
   for (i = 1; i < argc; i++)
   {
      if (i == 1 && stricmp(argv[i], "--area") == 0)
      {
         // --area "Act X - Name" : load area by name from Excel data
         i++;
         if (i >= argc)
         {
            printf("misc_cmd_line_parse(), error : --area requires an area name\n");
            return -1;
         }
         glb_ds1edit.cmd_line.area_name = argv[i];
      }
      else if (i == 1 && stricmp(argv[i], "--list-areas") == 0)
      {
         glb_ds1edit.cmd_line.list_areas = TRUE;
      }
      else if (i == 1 && stricmp(argv[i], "--list-areas-ext") == 0)
      {
         glb_ds1edit.cmd_line.list_areas_ext = TRUE;
      }
      else if (i == 1 && stricmp(argv[i], "--list-files") == 0)
      {
         glb_ds1edit.cmd_line.list_files = TRUE;
         /* optional filter argument */
         if (i + 1 < argc && argv[i + 1][0] != '-')
         {
            i++;
            glb_ds1edit.cmd_line.list_files_filter = argv[i];
         }
      }
      else if (i == 1 && stricmp(argv[i], "--audit-lvltypes") == 0)
      {
         glb_ds1edit.cmd_line.audit_lvltypes = TRUE;
      }
      else if (i == 1 && stricmp(argv[i], "--file") == 0)
      {
         i++;
         if (i >= argc)
         {
            printf("misc_cmd_line_parse(), error : --file requires a DS1 file path\n");
            return -1;
         }
         glb_ds1edit.cmd_line.file_path = argv[i];
      }
      else if (i == 1 && stricmp(argv[i], "--export-asset") == 0)
      {
         i++;
         if ((i + 1) >= argc)
         {
            printf("misc_cmd_line_parse(), error : --export-asset requires an asset path and output directory\n");
            return -1;
         }
         glb_ds1edit.cmd_line.export_asset_path = argv[i];
         i++;
         glb_ds1edit.cmd_line.export_asset_output_dir = argv[i];
      }
      else if (i == 1 && stricmp(argv[i], "--export-area-assets") == 0)
      {
         i++;
         if ((i + 1) >= argc)
         {
            printf("misc_cmd_line_parse(), error : --export-area-assets requires an area name and output directory\n");
            return -1;
         }
         glb_ds1edit.cmd_line.export_area_name = argv[i];
         i++;
         glb_ds1edit.cmd_line.export_area_output_dir = argv[i];
      }
      else if (i == 1 && stricmp(argv[i], "--export-prefix-assets") == 0)
      {
         i++;
         if ((i + 2) >= argc)
         {
            printf("misc_cmd_line_parse(), error : --export-prefix-assets requires a prefix, type filter, and output directory\n");
            return -1;
         }
         glb_ds1edit.cmd_line.export_prefix = argv[i];
         i++;
         glb_ds1edit.cmd_line.export_prefix_type = argv[i];
         i++;
         glb_ds1edit.cmd_line.export_prefix_output_dir = argv[i];
      }
      else if (i == 1)
      {
         // .ini or .ds1 ?
         ext = a5_get_extension(argv[i]);
         if (stricmp(ext, "ini") == 0)
            glb_ds1edit.cmd_line.ini_filename = argv[i];
         else if (stricmp(ext, "ds1") == 0)
            glb_ds1edit.cmd_line.ds1_filename = argv[i];
         else
         {
            printf("misc_cmd_line_parse(), error : the first argument must be a .INI, .DS1, --area, --list-areas, --list-files, --audit-lvltypes, --export-asset, --export-area-assets, or --export-prefix-assets\n");
            return -1;
         }
      }
      else if (stricmp(argv[i], "-debug") == 0)
      {
         // -debug
         glb_ds1edit.cmd_line.debug_mode = TRUE;
      }
      else if (stricmp(argv[i], "-no_vis_debug") == 0)
      {
         // -no_vis_debug
         glb_ds1edit.cmd_line.no_vis_debug = TRUE;
      }
      else if (stricmp(argv[i], "-force_dt1") == 0)
      {
         // -force_dt1, folowed by 1 to 32 .dt1 files
         i++;
         for (n = 0; ((i + n) < argc) && (stricmp(a5_get_extension(argv[i + n]), "dt1") == 0); n++)
         {
         }
         if ((n < 1) || (n > DT1_IN_DS1_MAX))
         {
            printf("misc_cmd_line_parse(), error : there must be between 1 and %i .DT1 files folowing the -force_dt1 parameter\n", DT1_IN_DS1_MAX);
            return -1;
         }
         glb_ds1edit.cmd_line.dt1_list_num = n;
         for (n = 0; n < glb_ds1edit.cmd_line.dt1_list_num; n++)
            glb_ds1edit.cmd_line.dt1_list_filename[n] = argv[i + n];
         i += (n - 1);
      }
      else if (stricmp(argv[i], "-resize") == 0)
      {
         // -resize, folowed by width and height values
         i++;
         if (i >= argc)
         {
            printf("misc_cmd_line_parse(), error : the -resize parameter should be folowed by width and height values\n");
            return -1;
         }
         if (misc_is_numerical(argv[i]))
            glb_ds1edit.cmd_line.resize_width = atoi(argv[i]);
         else
         {
            printf("misc_cmd_line_parse(), error : the width value folowing the -resize parameter is not a numerical value\n");
            return -1;
         }
         // height
         i++;
         if (i >= argc)
         {
            printf("misc_cmd_line_parse(), error : the -resize parameter is folowed by just a width value, the height value is missing\n");
            return -1;
         }
         if (misc_is_numerical(argv[i]))
            glb_ds1edit.cmd_line.resize_height = atoi(argv[i]);
         else
         {
            printf("misc_cmd_line_parse(), error : the height value folowing the -resize parameter is not a numerical value\n");
            return -1;
         }
      }
      else if (stricmp(argv[i], "-force_pal") == 0)
      {
         // -force_pal, folowed by an act value
         i++;
         if (i >= argc)
         {
            printf("misc_cmd_line_parse(), error : the parameter -force_pal should be folowed by an act value\n");
            return -1;
         }
         if (misc_is_numerical(argv[i]))
         {
            n = atoi(argv[i]);
            if ((n < 1) || (n > 5))
            {
               printf("misc_cmd_line_parse(), error : the act value folowing the -force_pal parameter must be between 1 and 5\n");
               return -1;
            }
            glb_ds1edit.cmd_line.force_pal_num = n;
         }
         else
         {
            printf("misc_cmd_line_parse(), error : the act value folowing the -force_pal parameter is not a numerical value\n");
            return -1;
         }
      }
      else if ((strnicmp(argv[i], "--zoom=", 7) == 0)
               || (strnicmp(argv[i], "-zoom=", 6) == 0))
      {
         /* Overrides default_zoom from the ini, so a render can be pinned
            regardless of the config on the machine running it -- see the
            golden screenshot harness. */
         const char *eq = strchr(argv[i], '=');
         int z = config_zoom_from_string((eq != NULL) ? eq + 1 : NULL);

         if (z < 0)
         {
            printf("misc_cmd_line_parse(), error : --zoom wants one of "
                   "2:1, 1:1, 1:2, 1:4, 1:8, 1:16\n");
            return -1;
         }
         glb_config.default_zoom = z;
      }
      else if (strnicmp(argv[i], "--switchbench", 13) == 0
               || strnicmp(argv[i], "-switchbench", 12) == 0)
      {
         /* --switchbench=GROUP[:N] -- cycle the first N maps of GROUP and
            report what each switch cost. N defaults to 3. */
         const char *eq = strchr(argv[i], '=');
         int g = -1, n = 3;

         if (eq != NULL)
         {
            const char *colon = strchr(eq + 1, ':');
            g = atoi(eq + 1);
            if (colon != NULL)
               n = atoi(colon + 1);
         }
         glb_ds1edit.cmd_line.switchbench_group = g;
         glb_ds1edit.cmd_line.switchbench_count = (n > 1) ? n : 3;
      }
      else if (strnicmp(argv[i], "--selftest-report=", 18) == 0
               || strnicmp(argv[i], "-selftest-report=", 17) == 0)
      {
         const char *eq = strchr(argv[i], '=');
         glb_ds1edit.cmd_line.selftest_report =
             (eq != NULL && eq[1] != 0) ? (char *) (eq + 1) : NULL;
         if (glb_ds1edit.cmd_line.selftest_report == NULL)
         {
            printf("misc_cmd_line_parse(), error : --selftest-report needs a filename\n");
            return -1;
         }
         if (glb_ds1edit.cmd_line.selftest_frames <= 0)
            glb_ds1edit.cmd_line.selftest_frames = 30;
      }
      else if (strnicmp(argv[i], "--selftest-indices=", 19) == 0)
      {
         const char *eq = strchr(argv[i], '=');
         glb_ds1edit.cmd_line.selftest_indices = (eq[1] != 0) ? (char *) (eq + 1) : NULL;
         if (glb_ds1edit.cmd_line.selftest_indices == NULL)
         {
            printf("misc_cmd_line_parse(), error : --selftest-indices needs a filename\n");
            return -1;
         }
         if (glb_ds1edit.cmd_line.selftest_frames <= 0)
            glb_ds1edit.cmd_line.selftest_frames = 30;
      }
      else if (strnicmp(argv[i], "--headless-indices=", 19) == 0)
      {
         const char *eq = strchr(argv[i], '=');
         glb_ds1edit.cmd_line.headless_indices = (eq[1] != 0) ? (char *) (eq + 1) : NULL;
         if (glb_ds1edit.cmd_line.headless_indices == NULL)
         {
            printf("misc_cmd_line_parse(), error : --headless-indices needs a filename\n");
            return -1;
         }
      }
      else if (stricmp(argv[i], "--uncapped") == 0)
      {
         glb_ds1edit.cmd_line.uncapped = TRUE;
      }
      else if (stricmp(argv[i], "--deterministic") == 0)
      {
         glb_ds1edit.cmd_line.deterministic = TRUE;
      }
      else if (strnicmp(argv[i], "--selftest-shot=", 16) == 0
               || strnicmp(argv[i], "-selftest-shot=", 15) == 0)
      {
         /* Must be tested before the plain --selftest branch below, which
            matches on a 10-character prefix and would swallow this. */
         const char *eq = strchr(argv[i], '=');
         glb_ds1edit.cmd_line.selftest_shot =
             (eq != NULL && eq[1] != 0) ? (char *) (eq + 1) : NULL;
         if (glb_ds1edit.cmd_line.selftest_shot == NULL)
         {
            printf("misc_cmd_line_parse(), error : --selftest-shot needs a filename\n");
            return -1;
         }
         if (glb_ds1edit.cmd_line.selftest_frames <= 0)
            glb_ds1edit.cmd_line.selftest_frames = 30;
      }
      else if (strnicmp(argv[i], "--selftest", 10) == 0
               || strnicmp(argv[i], "-selftest", 9) == 0)
      {
         /* Render a few frames through the real GUI path, then exit.
            Optional "=N"; 30 is enough to prove the loop runs. */
         const char *eq = strchr(argv[i], '=');
         int n = (eq != NULL) ? atoi(eq + 1) : 0;
         glb_ds1edit.cmd_line.selftest_frames = (n > 0) ? n : 30;
      }
      else if (stricmp(argv[i], "--headless") == 0)
      {
         // --headless <output.png> : render one frame and save, then exit
         glb_ds1edit.cmd_line.headless_mode = TRUE;
         i++;
         if (i >= argc)
         {
            printf("misc_cmd_line_parse(), error : --headless requires an output filename\n");
            return -1;
         }
         glb_ds1edit.cmd_line.headless_output = argv[i];
      }
      else if (stricmp(argv[i], "-no_check_act") == 0)
      {
         // -no_check_act is a flag
         glb_ds1edit.cmd_line.no_check_act = TRUE;
      }
      else if ((force_dt1_present == FALSE) && (glb_ds1edit.cmd_line.ds1_filename != NULL))
      {
         if (!lvltype_id_found)
         {
            // LvlType.txt ID
            lvltype_id_found = 1;
            if (misc_is_numerical(argv[i]))
               glb_ds1edit.cmd_line.lvltype_id = atoi(argv[i]);
            else
            {
               printf("misc_cmd_line_parse(), error : the LvlType.txt ID value is not a numerical value\n");
               return -1;
            }
         }
         else if (!lvlprest_def_found)
         {
            // LvlPrest.txt DEF
            lvlprest_def_found = 1;
            if (misc_is_numerical(argv[i]))
               glb_ds1edit.cmd_line.lvlprest_def = atoi(argv[i]);
            else
            {
               printf("misc_cmd_line_parse(), error : the LvlPrest.txt DEF value is not a numerical value\n");
               return -1;
            }
         }
         else
         {
            printf("misc_cmd_line_parse(), error : unexpected \"%s\" parameter\n", argv[i]);
            return -1;
         }
      }
   }

   return 0;
}

// ==========================================================================
double glb_present_ms = 0.0;
double glb_pace_ms = 0.0;

void misc_draw_screen(int mx, int my)
{
   ALLEGRO_BITMAP *mouse_sprite = glb_ds1edit.mouse_cursor[glb_ds1edit.mode];
   int disp_h = al_get_display_height(a5_display);
   double start_ms = al_get_time() * 1000.0;
   double pace_ms = 0.0;

   al_set_target_backbuffer(a5_display);
   al_clear_to_color(al_map_rgb(0, 0, 0));

   /* Draw screen_buff with blending off — copies all pixels including
    * transparent ones as opaque black (prevents frame bleed-through) */
   al_set_blender(ALLEGRO_ADD, ALLEGRO_ONE, ALLEGRO_ZERO);
   al_draw_bitmap(glb_ds1edit.screen_buff, 0, 0, 0);
   al_set_blender(ALLEGRO_ADD, ALLEGRO_ALPHA, ALLEGRO_INVERSE_ALPHA);

   /* Draw sidebar overlay or collapsed tab on top of the map */
   if (glb_ds1edit.sidebar_visible)
      area_browser_draw_sidebar(glb_ds1edit.sidebar_width, disp_h);
   else
      area_browser_draw_sidebar_tab(disp_h);

   /* Draw properties panel or collapsed tab on right side */
   if (glb_ds1edit.props_panel_visible)
      props_panel_draw(glb_ds1edit.props_panel_width, disp_h);
   else
      props_panel_draw_tab(disp_h);

   /* Hand the pointer to the compositor when we can: an OS cursor tracks the
      real device instead of lagging our frame rate. Only draw it ourselves if
      that cursor could not be created. */
   if (glb_ds1edit.hw_cursor[glb_ds1edit.mode] != NULL)
   {
      static int last_cursor_mode = -1;
      if (last_cursor_mode != glb_ds1edit.mode)
      {
         al_set_mouse_cursor(a5_display,
                             glb_ds1edit.hw_cursor[glb_ds1edit.mode]);
         last_cursor_mode = glb_ds1edit.mode;
      }
   }
   else if (mouse_sprite != NULL)
   {
      al_draw_bitmap(mouse_sprite, (float)mx, (float)my, 0);
   }
   /* Software path: presents are capped at 60 Hz whatever the vsync state,
      with a real sleep (never a spin). --uncapped turns the cap off. */
   if ((render_select_active() == DS1EDIT_RENDERER_SOFTWARE) &&
       !glb_ds1edit.cmd_line.uncapped)
   {
      static double next_present_s = 0.0;
      double wait_s = present_pace_delay(al_get_time(), &next_present_s, 1.0 / 60.0);
      if (wait_s > 0.0)
      {
         double rest_start_ms = al_get_time() * 1000.0;

         al_rest(wait_s);
         pace_ms = al_get_time() * 1000.0 - rest_start_ms;
      }
   }
   al_flip_display();

   /* The intentional sleep is reported on its own (glb_pace_ms): present time
      is what drawing and flipping cost. */
   glb_pace_ms = pace_ms;
   glb_present_ms = al_get_time() * 1000.0 - start_ms - pace_ms;
}

// ==================================================================================
// for a given ds1, increase its objects structures by (at least) nb_objects elements
// return 0 if ok, -1 if error
int misc_increase_ds1_objects_max(int ds1_idx, long nb_objects)
{
   long old_max;
   long new_max;
   void *new_buffer;
   long old_size;
   long new_size;
   long nb_gran;

   if (nb_objects < 0)
      return 0;

   nb_gran = 1 + (nb_objects / OBJ_MAX_GRANULARITY);
   old_max = glb_ds1[ds1_idx].current_obj_max;
   new_max = old_max + (nb_gran * OBJ_MAX_GRANULARITY);

   // drawing_order
   old_size = old_max * sizeof(int);
   new_size = new_max * sizeof(int);
   new_buffer = (int *)malloc(new_size);
   if (new_buffer == NULL)
      return -1;
   memset(new_buffer, 0x00, new_size);
   memcpy(new_buffer, glb_ds1[ds1_idx].drawing_order, old_size);
   free(glb_ds1[ds1_idx].drawing_order);
   glb_ds1[ds1_idx].drawing_order = (int *)new_buffer;

   // obj
   old_size = old_max * sizeof(OBJ_S);
   new_size = new_max * sizeof(OBJ_S);
   new_buffer = (OBJ_S *)malloc(new_size);
   if (new_buffer == NULL)
      return -1;

   memset(new_buffer, 0x00, new_size);
   memcpy(new_buffer, glb_ds1[ds1_idx].obj, old_size);
   free(glb_ds1[ds1_idx].obj);
   glb_ds1[ds1_idx].obj = (OBJ_S *)new_buffer;

   // obj_undo
   old_size = old_max * sizeof(OBJ_S);
   new_size = new_max * sizeof(OBJ_S);
   new_buffer = (OBJ_S *)malloc(new_size);
   if (new_buffer == NULL)
      return -1;
   memset(new_buffer, 0x00, new_size);
   memcpy(new_buffer, glb_ds1[ds1_idx].obj_undo, old_size);
   free(glb_ds1[ds1_idx].obj_undo);
   glb_ds1[ds1_idx].obj_undo = (OBJ_S *)new_buffer;

   glb_ds1[ds1_idx].current_obj_max = new_max;
   return 0;
}
