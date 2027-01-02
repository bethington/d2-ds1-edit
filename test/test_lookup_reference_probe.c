/* Reference probe: answer authored lookups with the editor's real code
 * (animdata_load, animdata_get_cof_info_quiet, fprop/sprop/wprop_2_block).
 *
 *   test_lookup_reference_probe animdata|tiles --table PATH --queries PATH
 *                                              --out PATH
 *
 * animdata: the table is an AnimData.d2 file and a query is a name of 16
 *           bytes, zero-padded; an answer is [found, frames, speed].
 * tiles:    the table is int32 triples (orientation, main, sub), one per tile,
 *           and a query is a cell's 4 bytes as in a DS1, its layer (0 floor,
 *           1 shadow, 2 wall), its orientation and 2 spare bytes; an answer is
 *           the tile's place in the table, or -1 for none.
 *
 * Writes {"answers": [...]}. Exit 0 on success, 1 on unusable input or output,
 * 2 on bad usage. scripts/equivalence/original_cases.py drives it. */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "structs.h"
#include "core/animdata.h"
#include "core/ds1.h"
#include "visual_test_support.h"

enum
{
   NAME_BYTES = 16,
   TILE_BYTES = 12,
   CELL_BYTES = 8
};

static DS1_S s_map;
DS1_S *glb_ds1 = &s_map;

static long read_i32(const unsigned char *p)
{
   return (long)(int32_t)((uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
                          ((uint32_t)p[3] << 24));
}

static int answer_animdata(const unsigned char *table, size_t table_len, const unsigned char *q,
                           size_t q_len, FILE *out)
{
   size_t at;

   if (q_len % NAME_BYTES != 0)
      return -1;
   visual_fetch_reset();
   if (!visual_fetch_add("Data\\Global\\AnimData.d2", table, table_len))
      return -1;
   animdata_load();
   for (at = 0; at < q_len; at += NAME_BYTES)
   {
      char name[NAME_BYTES + 1];
      long frames = 0, speed = 0;
      int found;

      memcpy(name, q + at, NAME_BYTES);
      name[NAME_BYTES] = 0;
      found = animdata_get_cof_info_quiet(name, &frames, &speed) == 0;
      fprintf(out, "%s[%d, %ld, %ld]", at ? ", " : "", found, frames, speed);
   }
   return 0;
}

static int find_tile(const unsigned char *q)
{
   int layer = q[4];

   if (layer == 0)
   {
      CELL_F_S c = {0};

      c.prop1 = q[0];
      c.prop2 = q[1];
      c.prop3 = q[2];
      c.prop4 = q[3];
      fprop_2_block(0, &c);
      return c.bt_idx;
   }
   if (layer == 1)
   {
      CELL_S_S c = {0};

      c.prop1 = q[0];
      c.prop2 = q[1];
      c.prop3 = q[2];
      c.prop4 = q[3];
      sprop_2_block(0, &c);
      return c.bt_idx;
   }
   else
   {
      CELL_W_S c = {0};

      c.prop1 = q[0];
      c.prop2 = q[1];
      c.prop3 = q[2];
      c.prop4 = q[3];
      c.orientation = q[5];
      wprop_2_block(0, &c);
      return c.bt_idx;
   }
}

static int answer_tiles(const unsigned char *table, size_t table_len, const unsigned char *q,
                        size_t q_len, FILE *out)
{
   size_t n = table_len / TILE_BYTES, at, i;
   BLOCK_TABLE_S *tiles;

   if (n == 0 || n > 1000000 || table_len % TILE_BYTES != 0 || q_len % CELL_BYTES != 0)
      return -1;
   tiles = (BLOCK_TABLE_S *)calloc(n, sizeof(*tiles));
   if (tiles == NULL)
      return -1;
   for (i = 0; i < n; i++)
   {
      tiles[i].orientation = read_i32(table + i * TILE_BYTES);
      tiles[i].main_index = read_i32(table + i * TILE_BYTES + 4);
      tiles[i].sub_index = read_i32(table + i * TILE_BYTES + 8);
      tiles[i].used_by_editor = 1;
   }
   memset(&s_map, 0, sizeof(s_map));
   s_map.block_table = tiles;
   s_map.bt_num = (int)n;
   for (at = 0; at < q_len; at += CELL_BYTES)
      fprintf(out, "%s%d", at ? ", " : "", find_tile(q + at));
   s_map.block_table = NULL;
   s_map.bt_num = 0;
   free(tiles);
   return 0;
}

static int usage(void)
{
   fprintf(stderr, "usage: test_lookup_reference_probe animdata|tiles --table PATH "
                   "--queries PATH --out PATH\n");
   return 2;
}

int main(int argc, char **argv)
{
   const char *table_path = NULL, *query_path = NULL, *out_path = NULL;
   unsigned char *table = NULL, *queries = NULL;
   size_t table_len = 0, query_len = 0;
   int i, rc = -1;
   FILE *out;

   if (argc != 8 || (strcmp(argv[1], "animdata") != 0 && strcmp(argv[1], "tiles") != 0))
      return usage();
   for (i = 2; i + 1 < argc; i += 2)
   {
      if (strcmp(argv[i], "--table") == 0)
         table_path = argv[i + 1];
      else if (strcmp(argv[i], "--queries") == 0)
         query_path = argv[i + 1];
      else if (strcmp(argv[i], "--out") == 0)
         out_path = argv[i + 1];
      else
         return usage();
   }
   if (table_path == NULL || query_path == NULL || out_path == NULL)
      return usage();

   table = visual_read_file(table_path, &table_len);
   queries = visual_read_file(query_path, &query_len);
   out = (table != NULL && queries != NULL) ? fopen(out_path, "wb") : NULL;
   if (out != NULL)
   {
      fputs("{\"answers\": [", out);
      if (strcmp(argv[1], "animdata") == 0)
         rc = answer_animdata(table, table_len, queries, query_len, out);
      else
         rc = answer_tiles(table, table_len, queries, query_len, out);
      fputs("]}\n", out);
      if (ferror(out))
         rc = -1;
      if (fclose(out) != 0)
         rc = -1;
   }
   free(table);
   free(queries);
   if (rc != 0)
   {
      fprintf(stderr, "probe: unusable input, or the output cannot be written\n");
      return 1;
   }
   return 0;
}
