/* Present: the only unit on the software path that touches Allegro.
 *
 * The canvas holds palette indices only. Each frame, present expands it
 * through a 256-entry index -> packed-RGB table (rebuilt only when the palette
 * bytes change: an act change or a gamma change) into ONE write-only lock of
 * the target bitmap. If the target cannot be locked it falls back to one
 * memory-bitmap draw -- a single software upload -- and says so once, on
 * stderr and through present_warning() for the status bar. It never draws
 * pixel by pixel. */

#ifndef DS1EDIT_RENDER_PRESENT_H
#define DS1EDIT_RENDER_PRESENT_H

#include <stdint.h>

#include "core/palette.h"
#include "render/canvas.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Layout of one 32-bit pixel *value* (little-endian hosts: every ship target). */
typedef enum PRESENT_LAYOUT
{
   PRESENT_ABGR = 0,    /* 0xAABBGGRR: Allegro ABGR_8888 / ABGR_8888_LE / XBGR_8888 */
   PRESENT_ARGB = 1,    /* 0xAARRGGBB: Allegro ARGB_8888 / XRGB_8888               */
   PRESENT_RGBA = 2     /* 0xRRGGBBAA: Allegro RGBA_8888                           */
} PRESENT_LAYOUT;

enum
{
   PRESENT_LOCKED        = 1,   /* video bitmap locked write-only and filled  */
   PRESENT_MEMORY_TARGET = 2,   /* the target is itself a memory bitmap       */
   PRESENT_FALLBACK      = 3    /* lock failed: one memory-bitmap draw        */
};

uint32_t present_pack_rgb(PRESENT_LAYOUT layout, uint8_t r, uint8_t g, uint8_t b);
void     present_build_table(uint32_t table[256], const RGBA_PALETTE *pal, PRESENT_LAYOUT layout);
void     present_expand(const DS1_CANVAS *cv, const uint32_t table[256],
                        uint8_t *dst, int32_t dst_pitch, int32_t w, int32_t h);

/* Seconds to wait before the next present so presents land every period_s.
   *next_s holds the schedule (start it at 0). When more than one period late
   it resynchronises instead of bursting. */
double   present_pace_delay(double now_s, double *next_s, double period_s);

struct ALLEGRO_BITMAP;
int      present_canvas_to_bitmap(struct ALLEGRO_BITMAP *dst, const DS1_CANVAS *cv,
                                  const RGBA_PALETTE *pal);
const char *present_warning(void);
const char *present_last_path(void);
void     present_force_fallback(int on);
void     present_reset(void);

#ifdef __cplusplus
}
#endif

#endif
