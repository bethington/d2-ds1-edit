/*
 * ai/export.c -- Export DS1 floor grids and DT1 tile catalogs for AI training.
 *
 * Grid export:   lightweight binary parser (no editor state, no DT1, no display).
 * Tile catalog:  needs Allegro image addon for al_save_bitmap().
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <allegro5/allegro.h>
#include <allegro5/allegro_image.h>
#include "types.h"
#include "ai/export.h"

#ifdef WIN32
#include <windows.h>
#include <direct.h>
#define MKDIR(p) _mkdir(p)
#else
#include <sys/stat.h>
#include <dirent.h>
#define MKDIR(p) mkdir(p, 0755)
#endif


/* ------------------------------------------------------------------ */
/*  Helpers                                                            */
/* ------------------------------------------------------------------ */

/* Create a directory and all parent directories (like mkdir -p). */
static void mkdirs(const char *path)
{
   char tmp[1024];
   char *p;

   strncpy(tmp, path, sizeof(tmp) - 1);
   tmp[sizeof(tmp) - 1] = '\0';

   /* normalise separators */
   for (p = tmp; *p; p++)
      if (*p == '/')
         *p = '\\';

   for (p = tmp + 1; *p; p++)
   {
      if (*p == '\\')
      {
         *p = '\0';
         MKDIR(tmp);
         *p = '\\';
      }
   }
   MKDIR(tmp);
}

/* Build the output JSON path from a DS1 path relative to the scan root.
 * e.g.  ds1_dir="assets/tiles", ds1="assets/tiles/ACT1/BARRACKS/barE.ds1"
 *       output_dir="export"
 *       => "export/grids/ACT1/BARRACKS/barE.json"                          */
static void make_grid_output_path(char *out, int out_size,
                                  const char *output_dir,
                                  const char *ds1_dir,
                                  const char *ds1_full_path)
{
   const char *rel;
   char       *dot;

   /* skip past ds1_dir prefix */
   rel = ds1_full_path + strlen(ds1_dir);
   while (*rel == '\\' || *rel == '/')
      rel++;

   snprintf(out, out_size, "%s\\grids\\%s", output_dir, rel);

   /* change .ds1 extension to .json */
   dot = strrchr(out, '.');
   if (dot)
      strcpy(dot, ".json");
   else
      strcat(out, ".json");
}

/* Ensure the parent directory of `filepath` exists. */
static void ensure_parent_dir(const char *filepath)
{
   char dir[1024];
   char *last_sep;

   strncpy(dir, filepath, sizeof(dir) - 1);
   dir[sizeof(dir) - 1] = '\0';

   last_sep = strrchr(dir, '\\');
   if (!last_sep)
      last_sep = strrchr(dir, '/');
   if (last_sep)
   {
      *last_sep = '\0';
      mkdirs(dir);
   }
}

/* Case-insensitive extension check */
static int has_extension(const char *filename, const char *ext)
{
   const char *dot = strrchr(filename, '.');
   if (!dot) return 0;
   return (stricmp(dot + 1, ext) == 0);
}

/* ------------------------------------------------------------------ */
/*  DS1 minimal binary parser (grid export only)                       */
/* ------------------------------------------------------------------ */

/* Lightweight DS1 parse result -- only what we need for floor grids. */
typedef struct
{
   long  version;
   long  width, height;
   long  act;
   long  wall_num, floor_num;
   /* Embedded DT1 filenames (for metadata) */
   char  dt1_names[33][256];
   int   dt1_count;
   /* Parsed floor tile identities: row-major, [layer][y][x] */
   int  *floor_main; /* [floor_num * height * width] */
   int  *floor_sub;  /* [floor_num * height * width] */
} DS1_GRID_DATA;

/* Free dynamic members of a DS1_GRID_DATA */
static void grid_data_free(DS1_GRID_DATA *g)
{
   free(g->floor_main);
   free(g->floor_sub);
   g->floor_main = NULL;
   g->floor_sub  = NULL;
}

/* Parse a DS1 binary file into a DS1_GRID_DATA.
 * Returns 0 on success, -1 on error (file too small, bad data, etc.). */
static int parse_ds1_for_grids(const char *path, DS1_GRID_DATA *out)
{
   FILE  *fp;
   long   file_len;
   UBYTE *buf, *bptr;
   long  *lptr;
   long   version, width, height, act, tag_type;
   long   w_num, f_num, s_num, t_num;
   int    lay_stream[14];
   int    nb_layer, n, x, y, p;
   int    tiles_total;
   int    dir_lookup[25] = {
      0x00, 0x01, 0x02, 0x01, 0x02, 0x03, 0x03, 0x05, 0x05, 0x06,
      0x06, 0x07, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E,
      0x0F, 0x10, 0x11, 0x12, 0x14
   };

   (void)dir_lookup; /* used only for orientation, which we skip */

   memset(out, 0, sizeof(*out));

   fp = fopen(path, "rb");
   if (!fp) return -1;

   fseek(fp, 0, SEEK_END);
   file_len = ftell(fp);
   fseek(fp, 0, SEEK_SET);

   if (file_len < 12) { fclose(fp); return -1; } /* too small for header */

   buf = (UBYTE *)malloc(file_len);
   if (!buf) { fclose(fp); return -1; }
   fread(buf, file_len, 1, fp);
   fclose(fp);

   lptr = (long *)buf;

   /* -- header -- */
   version = *lptr++;
   width   = (*lptr++) + 1;
   height  = (*lptr++) + 1;

   act = 1;
   if (version >= 8)
   {
      act = (*lptr++) + 1;
      if (act > 5) act = 5;
   }

   tag_type = 0;
   if (version >= 10)
      tag_type = *lptr++;

   /* -- embedded filenames -- */
   out->dt1_count = 0;
   if (version >= 3)
   {
      long file_num = *lptr++;
      char *cptr = (char *)lptr;
      int  offset = 0;
      int  i;

      for (i = 0; i < file_num && i < 33; i++)
      {
         strncpy(out->dt1_names[i], cptr + offset, 255);
         out->dt1_names[i][255] = '\0';
         offset += (int)strlen(cptr + offset) + 1;
         out->dt1_count++;
      }
      lptr = (long *)(cptr + offset);
   }

   /* skip 2 dwords for v9-v13 */
   if (version >= 9 && version <= 13)
      lptr += 2;

   /* -- layer counts -- */
   w_num = 1; f_num = 1; s_num = 1; t_num = 0;

   if ((tag_type == 1) || (tag_type == 2))
      t_num = 1;

   if (version >= 4)
   {
      w_num = *lptr++;
      if (version >= 16)
         f_num = *lptr++;
      else
         f_num = 1;
   }
   else
   {
      w_num = 1; f_num = 1; t_num = 1;
   }

   /* -- layer stream order -- */
   if (version < 4)
   {
      lay_stream[0] =  1; /* wall 1     */
      lay_stream[1] =  9; /* floor 1    */
      lay_stream[2] =  5; /* orient 1   */
      lay_stream[3] = 12; /* tag        */
      lay_stream[4] = 11; /* shadow     */
      nb_layer = 5;
   }
   else
   {
      nb_layer = 0;
      for (x = 0; x < w_num; x++)
      {
         lay_stream[nb_layer++] = 1 + x; /* wall x   */
         lay_stream[nb_layer++] = 5 + x; /* orient x */
      }
      for (x = 0; x < f_num; x++)
         lay_stream[nb_layer++] = 9 + x; /* floor x  */
      if (s_num)
         lay_stream[nb_layer++] = 11;     /* shadow   */
      if (t_num)
         lay_stream[nb_layer++] = 12;     /* tag      */
   }

   /* -- allocate floor arrays -- */
   tiles_total = (int)(f_num * height * width);
   out->floor_main = (int *)calloc(tiles_total, sizeof(int));
   out->floor_sub  = (int *)calloc(tiles_total, sizeof(int));
   if (!out->floor_main || !out->floor_sub)
   {
      free(buf);
      grid_data_free(out);
      return -1;
   }

   out->version   = version;
   out->width     = width;
   out->height    = height;
   out->act       = act;
   out->wall_num  = w_num;
   out->floor_num = f_num;

   /* -- walk through layers, only record floor data -- */
   bptr = (UBYTE *)lptr;

   /* Track floor write positions per layer */
   int *floor_pos = (int *)calloc(f_num, sizeof(int)); /* current write index */

   for (n = 0; n < nb_layer; n++)
   {
      for (y = 0; y < height; y++)
      {
         for (x = 0; x < width; x++)
         {
            int stream = lay_stream[n];

            /* Bounds check: make sure we don't read past the buffer */
            if (bptr + 4 > buf + file_len)
               goto done_parsing;

            if (stream >= 9 && stream <= 10)
            {
               /* Floor layer */
               p = stream - 9;
               UBYTE prop1 = bptr[0];
               UBYTE prop2 = bptr[1];
               UBYTE prop3 = bptr[2];
               UBYTE prop4 = bptr[3];

               int main_index = (prop3 >> 4) | ((prop4 & 0x03) << 4);
               int sub_index  = prop2;

               (void)prop1; /* prop1 is unused for tile identity */

               int idx = p * (int)(width * height) + y * (int)width + x;
               out->floor_main[idx] = main_index;
               out->floor_sub[idx]  = sub_index;

               bptr += 4;
            }
            else if (stream >= 1 && stream <= 4)
            {
               /* Wall layer -- skip 4 bytes */
               bptr += 4;
            }
            else if (stream >= 5 && stream <= 8)
            {
               /* Orientation layer -- skip 4 bytes (1 byte orient + 3 padding) */
               bptr += 4;
            }
            else if (stream == 11)
            {
               /* Shadow -- skip 4 bytes */
               bptr += 4;
            }
            else if (stream == 12)
            {
               /* Tag -- skip 4 bytes */
               bptr += 4;
            }
         }
      }
   }

done_parsing:
   free(floor_pos);
   free(buf);
   return 0;
}

/* Write a DS1_GRID_DATA as JSON. */
static int write_grid_json(const char *json_path, const char *rel_source,
                           const DS1_GRID_DATA *g)
{
   FILE *fp;
   int   layer, x, y, idx;

   ensure_parent_dir(json_path);

   fp = fopen(json_path, "wt");
   if (!fp) return -1;

   fprintf(fp, "{\n");
   /* Write source with backslashes converted to forward slashes for valid JSON */
   fprintf(fp, "  \"source\": \"");
   for (const char *c = rel_source; *c; c++)
      fputc(*c == '\\' ? '/' : *c, fp);
   fprintf(fp, "\",\n");
   fprintf(fp, "  \"version\": %ld,\n", g->version);
   fprintf(fp, "  \"width\": %ld,\n", g->width);
   fprintf(fp, "  \"height\": %ld,\n", g->height);
   fprintf(fp, "  \"act\": %ld,\n", g->act);
   fprintf(fp, "  \"floor_layers\": %ld,\n", g->floor_num);

   /* tilesets array */
   fprintf(fp, "  \"tilesets\": [");
   for (x = 0; x < g->dt1_count; x++)
   {
      /* Escape backslashes for JSON */
      fprintf(fp, "%s\"", x > 0 ? ", " : "");
      for (const char *c = g->dt1_names[x]; *c; c++)
      {
         if (*c == '\\')
            fprintf(fp, "/");
         else
            fputc(*c, fp);
      }
      fprintf(fp, "\"");
   }
   fprintf(fp, "],\n");

   /* grids */
   fprintf(fp, "  \"grids\": [\n");
   for (layer = 0; layer < g->floor_num; layer++)
   {
      fprintf(fp, "    {\n");
      fprintf(fp, "      \"layer\": %d,\n", layer);
      fprintf(fp, "      \"data\": [\n");
      for (y = 0; y < g->height; y++)
      {
         fprintf(fp, "        [");
         for (x = 0; x < g->width; x++)
         {
            idx = layer * (int)(g->width * g->height) + y * (int)g->width + x;
            fprintf(fp, "[%d,%d]", g->floor_main[idx], g->floor_sub[idx]);
            if (x < g->width - 1)
               fprintf(fp, ",");
         }
         fprintf(fp, "]%s\n", (y < g->height - 1) ? "," : "");
      }
      fprintf(fp, "      ]\n");
      fprintf(fp, "    }%s\n", (layer < g->floor_num - 1) ? "," : "");
   }
   fprintf(fp, "  ]\n");
   fprintf(fp, "}\n");

   fclose(fp);
   return 0;
}


/* ------------------------------------------------------------------ */
/*  Recursive directory scanner                                        */
/* ------------------------------------------------------------------ */

typedef void (*scan_callback)(const char *full_path, const char *root_dir,
                              const char *ext, void *ctx);

#ifdef WIN32
static void scan_directory_recursive(const char *dir, const char *root_dir,
                                     const char *ext, scan_callback cb,
                                     void *ctx)
{
   WIN32_FIND_DATAA fd;
   HANDLE           hFind;
   char             search[1024], child[1024];

   snprintf(search, sizeof(search), "%s\\*", dir);
   hFind = FindFirstFileA(search, &fd);
   if (hFind == INVALID_HANDLE_VALUE)
      return;

   do
   {
      if (fd.cFileName[0] == '.')
         continue;

      snprintf(child, sizeof(child), "%s\\%s", dir, fd.cFileName);

      if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
      {
         scan_directory_recursive(child, root_dir, ext, cb, ctx);
      }
      else if (has_extension(fd.cFileName, ext))
      {
         cb(child, root_dir, ext, ctx);
      }
   } while (FindNextFileA(hFind, &fd));

   FindClose(hFind);
}
#else
static void scan_directory_recursive(const char *dir, const char *root_dir,
                                     const char *ext, scan_callback cb,
                                     void *ctx)
{
   DIR           *dp;
   struct dirent *entry;
   char           child[1024];

   dp = opendir(dir);
   if (!dp) return;

   while ((entry = readdir(dp)) != NULL)
   {
      if (entry->d_name[0] == '.')
         continue;

      snprintf(child, sizeof(child), "%s/%s", dir, entry->d_name);

      struct stat st;
      if (stat(child, &st) == 0 && S_ISDIR(st.st_mode))
         scan_directory_recursive(child, root_dir, ext, cb, ctx);
      else if (has_extension(entry->d_name, ext))
         cb(child, root_dir, ext, ctx);
   }
   closedir(dp);
}
#endif


/* ------------------------------------------------------------------ */
/*  ai_export_grids                                                    */
/* ------------------------------------------------------------------ */

typedef struct
{
   const char *output_dir;
   int         ok_count;
   int         err_count;
} GRID_EXPORT_CTX;

static void grid_export_callback(const char *full_path, const char *root_dir,
                                 const char *ext, void *ctx)
{
   GRID_EXPORT_CTX *ge = (GRID_EXPORT_CTX *)ctx;
   DS1_GRID_DATA    g;
   char             json_path[1024];
   const char      *rel;

   (void)ext;

   if (parse_ds1_for_grids(full_path, &g) != 0)
   {
      fprintf(stderr, "  SKIP (parse error): %s\n", full_path);
      ge->err_count++;
      return;
   }

   make_grid_output_path(json_path, sizeof(json_path),
                         ge->output_dir, root_dir, full_path);

   /* relative source path for JSON metadata */
   rel = full_path + strlen(root_dir);
   while (*rel == '\\' || *rel == '/')
      rel++;

   if (write_grid_json(json_path, rel, &g) != 0)
   {
      fprintf(stderr, "  SKIP (write error): %s\n", json_path);
      ge->err_count++;
   }
   else
   {
      ge->ok_count++;
   }

   grid_data_free(&g);
}

int ai_export_grids(const char *ds1_dir, const char *output_dir)
{
   GRID_EXPORT_CTX ctx;
   char grids_dir[1024];

   printf("AI Export: scanning '%s' for DS1 files...\n", ds1_dir);
   fflush(stdout);

   snprintf(grids_dir, sizeof(grids_dir), "%s\\grids", output_dir);
   mkdirs(grids_dir);

   ctx.output_dir = output_dir;
   ctx.ok_count   = 0;
   ctx.err_count  = 0;

   scan_directory_recursive(ds1_dir, ds1_dir, "ds1", grid_export_callback, &ctx);

   printf("AI Export: grid export complete.\n");
   printf("  OK: %d files,  errors: %d files\n", ctx.ok_count, ctx.err_count);
   fflush(stdout);

   return 0;
}


/* ------------------------------------------------------------------ */
/*  DT1 tile catalog export                                            */
/* ------------------------------------------------------------------ */

/*
 * Minimal DT1 parser -- extracts block headers so we can decode and
 * save floor tiles as PNGs.  We reuse types.h UBYTE/UWORD/UDWORD.
 */

/* DT1 block header (96 bytes in file) */
typedef struct
{
   long  direction;
   short roof_y;
   UBYTE sound;
   UBYTE animated;
   long  size_y;
   long  size_x;
   long  zeros1;
   long  orientation;
   long  main_index;
   long  sub_index;
   long  rarity;
   long  zeros2;
   UBYTE sub_tiles_flags[25];
   UBYTE pad[7];
   long  tiles_ptr;
   long  tiles_length;
   long  tiles_number;
} DT1_BH;

/* Subtile header (20 bytes in file) */
typedef struct
{
   short x_pos;
   short y_pos;
   short zeros;
   short grid_x;      /* not used */
   short grid_y;      /* not used */
   short format;
   long  length;
   short zeros2;
   long  data_offset;
} DT1_SUB;

/* Decode a single isometric floor subtile (format 1) into an RGBA buffer.
 * Isometric subtiles are 32 pixels wide, diamond-shaped.
 * Lines alternate: 2, 6, 10, 14, ..., 30, 32, 32, 30, ..., 14, 10, 6, 2 px.
 * Each pixel is a palette index byte. */
static void decode_iso_subtile(const UBYTE *src, int src_len,
                               UBYTE *dst_rgba, int dst_stride,
                               int dst_x, int dst_y, int dst_w, int dst_h,
                               const UBYTE *palette)
{
   /* Isometric row widths (half-diamond) */
   static const int iso_w[] = {
       2,  6, 10, 14, 18, 22, 26, 30,
      32, 32, 30, 26, 22, 18, 14, 10,  6,  2
   };
   /* There are special cases, but this works for most floor tiles */
   /* Not used in current implementation -- see RLE below */

   /* Floor tiles with format != 1 use RLE encoding.
    * For simplicity in this export we just decode raw format (format == 1). */
   int row, col;
   const UBYTE *p = src;

   /* 16 rows per subtile (isometric half-diamond) -- this is the simple
    * "3D isometric" format where each row is {xoff, width} pairs.
    * Actually the D2 format uses a simpler encoding:
    * The subtile data is just row-by-row pixel indices for a rectangular
    * region, or RLE-compressed.  For format==1 it's raw 32*height bytes. */

   (void)iso_w;

   if (src_len <= 0) return;

   /* Raw pixel data: fill a 32-pixel-wide strip */
   for (row = 0; row < src_len / 32 && (dst_y + row) < dst_h; row++)
   {
      for (col = 0; col < 32 && (dst_x + col) < dst_w; col++)
      {
         int px = dst_y + row;
         int py = dst_x + col;
         if (px >= 0 && py >= 0 && px < dst_h && py < dst_w)
         {
            UBYTE idx = p[row * 32 + col];
            int off = (px * dst_stride) + (py * 4);
            if (idx > 0 && palette)
            {
               dst_rgba[off + 0] = palette[idx * 3 + 2]; /* R (palettes are BGR) */
               dst_rgba[off + 1] = palette[idx * 3 + 1]; /* G */
               dst_rgba[off + 2] = palette[idx * 3 + 0]; /* B */
               dst_rgba[off + 3] = 255;                  /* A */
            }
            /* else: leave transparent (pre-zeroed) */
         }
      }
   }
}

typedef struct
{
   const char *output_dir;
   int         tile_id;
   int         ok_count;
   int         err_count;
   FILE       *index_fp;
   int         first_entry;
} TILE_CATALOG_CTX;

static void tile_catalog_callback(const char *full_path, const char *root_dir,
                                  const char *ext, void *ctx)
{
   TILE_CATALOG_CTX *tc = (TILE_CATALOG_CTX *)ctx;
   FILE             *fp;
   UBYTE            *buf;
   long              file_len;
   long              block_num, bh_start;
   int               i;
   const char       *rel;
   char              dt1_name[256];

   (void)ext;

   fp = fopen(full_path, "rb");
   if (!fp) { tc->err_count++; return; }

   fseek(fp, 0, SEEK_END);
   file_len = ftell(fp);
   fseek(fp, 0, SEEK_SET);

   if (file_len < 276) { fclose(fp); tc->err_count++; return; }

   buf = (UBYTE *)malloc(file_len);
   if (!buf) { fclose(fp); tc->err_count++; return; }
   fread(buf, file_len, 1, fp);
   fclose(fp);

   /* Verify DT1 signature */
   long x1 = *(long *)buf;
   long x2 = *(long *)(buf + 4);
   if (x1 != 7 || x2 != 6)
   {
      free(buf);
      tc->err_count++;
      return;
   }

   block_num = *(long *)(buf + 268);
   bh_start  = *(long *)(buf + 272);

   /* relative DT1 name for metadata */
   rel = full_path + strlen(root_dir);
   while (*rel == '\\' || *rel == '/') rel++;
   strncpy(dt1_name, rel, sizeof(dt1_name) - 1);
   dt1_name[sizeof(dt1_name) - 1] = '\0';
   /* normalise to forward slashes */
   for (char *c = dt1_name; *c; c++)
      if (*c == '\\') *c = '/';

   /* Iterate block headers (96 bytes each) */
   for (i = 0; i < block_num; i++)
   {
      long bh_offset = bh_start + i * 96;
      if (bh_offset + 96 > file_len)
         break;

      DT1_BH *bh = (DT1_BH *)(buf + bh_offset);

      /* Only export floor tiles (orientation 0) */
      if (bh->orientation != 0)
         continue;

      /* Write index entry */
      if (tc->index_fp)
      {
         if (!tc->first_entry)
            fprintf(tc->index_fp, ",\n");
         tc->first_entry = 0;

         /* Generate a filename-safe tile name */
         char tile_filename[256];
         snprintf(tile_filename, sizeof(tile_filename),
                  "%d_%ld_%ld.png", tc->tile_id, bh->main_index, bh->sub_index);

         fprintf(tc->index_fp,
            "    {\"id\": %d, \"main_index\": %ld, \"sub_index\": %ld, "
            "\"dt1\": \"%s\", \"image\": \"%s\"}",
            tc->tile_id, bh->main_index, bh->sub_index,
            dt1_name, tile_filename);

         /* We don't decode the tile bitmap here -- that requires the full
          * DT1 rendering pipeline with palette support.  Instead we just
          * build the index so the Python side knows what tiles exist.
          * A future step will render actual tile images using the editor's
          * existing DT1 rendering code. */
         tc->tile_id++;
         tc->ok_count++;
      }
   }

   free(buf);
}

int ai_export_tile_catalog(const char *dt1_dir, const char *output_dir)
{
   TILE_CATALOG_CTX ctx;
   char tiles_dir[1024], index_path[1024];

   printf("AI Export: scanning '%s' for DT1 files...\n", dt1_dir);
   fflush(stdout);

   snprintf(tiles_dir, sizeof(tiles_dir), "%s\\tiles", output_dir);
   mkdirs(tiles_dir);

   snprintf(index_path, sizeof(index_path), "%s\\tiles\\tile_index.json", output_dir);

   ctx.output_dir  = output_dir;
   ctx.tile_id     = 0;
   ctx.ok_count    = 0;
   ctx.err_count   = 0;
   ctx.first_entry = 1;

   ctx.index_fp = fopen(index_path, "wt");
   if (!ctx.index_fp)
   {
      fprintf(stderr, "AI Export: cannot create %s\n", index_path);
      return -1;
   }

   fprintf(ctx.index_fp, "{\n  \"tiles\": [\n");

   scan_directory_recursive(dt1_dir, dt1_dir, "dt1", tile_catalog_callback, &ctx);

   fprintf(ctx.index_fp, "\n  ]\n}\n");
   fclose(ctx.index_fp);

   printf("AI Export: tile catalog complete.\n");
   printf("  Tiles indexed: %d,  DT1 errors: %d\n", ctx.ok_count, ctx.err_count);
   printf("  Index written to: %s\n", index_path);
   fflush(stdout);

   return 0;
}
