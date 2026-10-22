/* See sw_tables.h. */

#include <string.h>

#include "render/sw_tables.h"

/* D2CMP 0x6fe19d30: argmin over all 256 entries, index 0 included, strict <
   so the first minimum wins. */
static uint8_t nearest(const RGBA_PALETTE *pal, int r, int g, int b)
{
   int i, best = 0;
   long best_d = -1;

   if (r > 255) r = 255;
   if (g > 255) g = 255;
   if (b > 255) b = 255;
   if (r < 0) r = 0;
   if (g < 0) g = 0;
   if (b < 0) b = 0;
   for (i = 0; i < 256; i++)
   {
      long dr = pal->colors[i].r - r, dg = pal->colors[i].g - g, db = pal->colors[i].b - b;
      long d = dr * dr + dg * dg + db * db;
      if ((best_d < 0) || (d < best_d))
      {
         best_d = d;
         best = i;
      }
   }
   return (uint8_t) best;
}

/* The tables that are not copied from the PL2 (bright, dark[0]) and, for the
   generator, the darkness rows. */
static void gen_small(SW_TABLES *t, const RGBA_PALETTE *raw, int with_dark)
{
   int L, i;

   if (with_dark)
      for (L = 1; L <= 32; L++)
         for (i = 0; i < 256; i++)
            t->dark[L][i] = nearest(raw, (raw->colors[i].r * L) >> 5,
                                    (raw->colors[i].g * L) >> 5,
                                    (raw->colors[i].b * L) >> 5);
   memset(t->dark[0], nearest(raw, 0, 0, 0), 256);
   for (i = 0; i < 256; i++)
      t->bright[i] = nearest(raw, raw->colors[i].r * 170 / 100,
                             raw->colors[i].g * 170 / 100,
                             raw->colors[i].b * 170 / 100);
}

void sw_tables_generate(SW_TABLES *t, const RGBA_PALETTE *raw)
{
   static const int alpha[3] = { 63, 127, 191 };
   uint8_t (*dst[3])[256];
   int a, s, d;

   if ((t == NULL) || (raw == NULL))
      return;
   dst[0] = t->alpha25;
   dst[1] = t->alpha50;
   dst[2] = t->alpha75;

   for (d = 0; d < 256; d++)
   {
      const RGBA_COLOR *cd = &raw->colors[d];
      for (s = 0; s < 256; s++)
      {
         const RGBA_COLOR *cs = &raw->colors[s];
         int m = cs->r > cs->g ? cs->r : cs->g;
         if (cs->b > m)
            m = cs->b;
         for (a = 0; a < 3; a++)
            dst[a][d][s] = nearest(raw,
               (cd->r * (255 - alpha[a]) + cs->r * alpha[a]) / 255,
               (cd->g * (255 - alpha[a]) + cs->g * alpha[a]) / 255,
               (cd->b * (255 - alpha[a]) + cs->b * alpha[a]) / 255);
         t->add[d][s] = nearest(raw, cs->r + cd->r, cs->g + cd->g, cs->b + cd->b);
         t->mul[d][s] = nearest(raw, cs->r * cd->r / 255, cs->g * cd->g / 255,
                                cs->b * cd->b / 255);
         t->lum_alpha[d][s] = nearest(raw,
               (cd->r * (255 - m) + cs->r * m) / 255,
               (cd->g * (255 - m) + cs->g * m) / 255,
               (cd->b * (255 - m) + cs->b * m) / 255);
      }
   }
   gen_small(t, raw, 1);
   t->from_pl2 = 0;
}

int sw_tables_build(SW_TABLES *t, const uint8_t *pl2, long pl2_size)
{
   RGBA_PALETTE raw;
   int L;

   if (t == NULL)
      return 0;
   palette_d2_to_rgba(pl2, pl2_size, NULL, &raw);
   if ((pl2 != NULL) && (pl2_size >= SW_PL2_FULL_SIZE))
   {
      memcpy(t->alpha25, pl2 + SW_PL2_OFF_ALPHA25, sizeof(t->alpha25));
      memcpy(t->alpha50, pl2 + SW_PL2_OFF_ALPHA50, sizeof(t->alpha50));
      memcpy(t->alpha75, pl2 + SW_PL2_OFF_ALPHA75, sizeof(t->alpha75));
      memcpy(t->add, pl2 + SW_PL2_OFF_ADD, sizeof(t->add));
      memcpy(t->mul, pl2 + SW_PL2_OFF_MUL, sizeof(t->mul));
      memcpy(t->lum_alpha, pl2 + SW_PL2_OFF_LUMA, sizeof(t->lum_alpha));
      for (L = 1; L <= 32; L++)
         memcpy(t->dark[L], pl2 + SW_PL2_OFF_DARK + (long) (L - 1) * 256, 256);
      gen_small(t, &raw, 0);
      t->from_pl2 = 1;
      return 1;
   }
   sw_tables_generate(t, &raw);
   return 1;
}

const uint8_t *sw_tables_blend(const SW_TABLES *t, int trans_b)
{
   if (t == NULL)
      return NULL;
   switch (trans_b)
   {
   case 0: return &t->alpha25[0][0];
   case 1: return &t->alpha50[0][0];
   case 2: return &t->alpha75[0][0];
   case 3: return &t->add[0][0];
   case 4: return &t->mul[0][0];
   case 6: return &t->lum_alpha[0][0];
   default: return NULL;
   }
}

const uint8_t *sw_tables_dark(const SW_TABLES *t, int light)
{
   if ((t == NULL) || (light < 0) || (light >= 255))
      return NULL;
   return t->dark[(light >> 3) + 1];
}

const uint8_t *sw_tables_bright(const SW_TABLES *t)
{
   return (t == NULL) ? NULL : t->bright;
}
