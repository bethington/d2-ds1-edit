/* D2CMP colour tables for the software renderer: the COF blend modes
 * (trans_b 0-6), the 32 darkness rows and the hovered-unit brighten table, as
 * 8-bit index lookups. Behaviour recovered from D2CMP/D2Win 1.13c and verified
 * byte for byte against all five act Pal.PL2 files
 * (docs/reference/d2-software-renderer.md, test/equivalence/contracts/renderer-113c.json).
 *
 * Orientation: the game reads a blend table as T[256*dst + src] (D2CMP
 * 0x6fe20270), so every blend array here is [dst][src], sw_tables_blend()
 * returns a flat table indexed [dst*256 + src], and the PL2 byte for (dst, src)
 * sits at offset + 256*dst + src. A plain memcpy from the PL2 is therefore
 * correct.
 *
 * With a full-length Pal.PL2 (0x6C327 bytes) the tables are copied from the
 * file, as the game loads them (D2Win 0x6f8eef20). A shorter palette falls back
 * to the generator, which reproduces every act's file with 0 differences. All
 * generated tables snap to the nearest colour with the game's search: all 256
 * entries, index 0 included, first minimum wins (D2CMP 0x6fe19d30). That is
 * not palette_find_closest, which skips index 0.
 *
 * trans_b -> table: 0 = 0x23500 (source 63/255, "25%"), 1 = 0x13500 (127/255),
 * 2 = 0x3500 (191/255), 3 = additive, 4 = multiply, 5 = opaque (no table),
 * 6 = 0x5B500 luminance alpha (not a screen blend), 7 = hovered unit: no blend
 * table, the *source* is remapped through `bright` (sw_tables_bright()).
 * No Allegro. */

#ifndef DS1EDIT_RENDER_SW_TABLES_H
#define DS1EDIT_RENDER_SW_TABLES_H

#include <stdint.h>

#include "core/palette.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SW_PL2_FULL_SIZE   0x6C327L
#define SW_PL2_OFF_DARK    0x00400L   /* 32 rows x 256, row r at 0x400 + r*256 */
#define SW_PL2_OFF_ALPHA75 0x03500L   /* source 191/255; COF_25TRANS * 256     */
#define SW_PL2_OFF_ALPHA50 0x13500L   /* source 127/255; COF_50TRANS * 256     */
#define SW_PL2_OFF_ALPHA25 0x23500L   /* source  63/255; COF_75TRANS * 256     */
#define SW_PL2_OFF_ADD     0x33500L   /* COF_ALPHA * 256                       */
#define SW_PL2_OFF_MUL     0x43500L   /* COF_LUMINANCE * 256                   */
#define SW_PL2_OFF_LUMA    0x5B500L   /* COF_ALPHABRIGHT * 256                 */

typedef struct SW_TABLES
{
   uint8_t alpha25[256][256];   /* trans_b 0: [dst][src] */
   uint8_t alpha50[256][256];   /* trans_b 1 */
   uint8_t alpha75[256][256];   /* trans_b 2 */
   uint8_t add[256][256];       /* trans_b 3 */
   uint8_t mul[256][256];       /* trans_b 4 */
   uint8_t lum_alpha[256][256]; /* trans_b 6: m = max(S.r,S.g,S.b); (D*(255-m) + S*m)/255 */
   /* dark[L] for L = 1..32 is the game's darkness row (file offset
      0x400 + (L-1)*256, (C*L)>>5). Row selection from a light byte is
      L = (light >> 3) + 1; light 255 means no table. dark[0] (all black) does
      not exist in the game: it is an editor convenience, never read from or
      written to the PL2. */
   uint8_t dark[33][256];
   uint8_t bright[256];         /* trans_b 7 source table: nearest(min(C*170/100,255)); computed, never in the PL2 */
   int     from_pl2;            /* 1 when the blend/dark tables were copied from the file */
} SW_TABLES;

/* Copy from a full PL2, else generate from its first 1024 bytes (or a grey
   ramp when pl2 is NULL). 1 on success. */
int  sw_tables_build(SW_TABLES *t, const uint8_t *pl2, long pl2_size);

/* The formulas only, from an un-gamma'd palette: t[d][s] = f(S=s, D=d). */
void sw_tables_generate(SW_TABLES *t, const RGBA_PALETTE *raw);

/* The flat [dst * 256 + src] table for a COF layer's trans_b; NULL for 5
   (opaque), 7 (source remap, see sw_tables_bright), out-of-range values, or
   t == NULL. */
const uint8_t *sw_tables_blend(const SW_TABLES *t, int trans_b);

/* The darkness row for a 0..255 light byte: dark[(light >> 3) + 1]; NULL for
   255 (no darkness), out-of-range values or t == NULL. */
const uint8_t *sw_tables_dark(const SW_TABLES *t, int light);

/* The trans_b 7 (hovered unit) source remap; NULL when t == NULL. */
const uint8_t *sw_tables_bright(const SW_TABLES *t);

#ifdef __cplusplus
}
#endif

#endif
