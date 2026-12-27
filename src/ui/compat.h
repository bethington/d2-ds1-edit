/*
 * Allegro 5 Drawing Helpers and Input Compatibility
 *
 * Provides convenience wrappers around Allegro 5's target-bitmap model,
 * palette-indexed color conversion, D2 blend modes, and keyboard/mouse
 * state macros. Also defines short KEY_* aliases for the subset of
 * Allegro 5 key constants used by the editor.
 */
#ifndef _A5_COMPAT_H_
#define _A5_COMPAT_H_

#include <allegro5/allegro.h>
#include <allegro5/allegro_image.h>
#include <allegro5/allegro_font.h>
#include <allegro5/allegro_primitives.h>

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* ---- Boolean constants ---- */
/* Allegro 5 does not define TRUE/FALSE */
#ifndef TRUE
#define TRUE 1
#endif
#ifndef FALSE
#define FALSE 0
#endif

/* ---- Global display state ---- */
/* Allegro 5 has no global screen/font/color_map; we maintain our own */
extern ALLEGRO_DISPLAY     *a5_display;
extern ALLEGRO_FONT        *a5_font;
extern ALLEGRO_EVENT_QUEUE *a5_event_queue;
extern ALLEGRO_TIMER       *a5_tick_timer;
extern ALLEGRO_TIMER       *a5_fps_timer;

/* ---- Palette index to color conversion ---- */
/* Current active palette for pal_color() lookups */
#include "core/palette.h"
extern RGBA_PALETTE *a5_current_palette;

static inline ALLEGRO_COLOR pal_color(int index)
{
    if (a5_current_palette == NULL)
        return al_map_rgb(index, index, index);
    return al_map_rgba(
        a5_current_palette->colors[index & 0xFF].r,
        a5_current_palette->colors[index & 0xFF].g,
        a5_current_palette->colors[index & 0xFF].b,
        a5_current_palette->colors[index & 0xFF].a
    );
}

/* ---- GPU draw guard ---- */
/* Drawing a MEMORY bitmap onto a VIDEO target makes Allegro lock the whole
 * target per draw -- a correct picture at a fraction of a frame per second.
 * That has shipped three times, so every bitmap draw in the editor goes
 * through a flag test (the macros below shadow the Allegro calls) and the
 * first offender is named on stderr. a5_gpu_guard_hits is read by --selftest,
 * which fails if it is nonzero. Cost: two flag reads per draw. */
extern unsigned a5_gpu_guard_hits;
void a5_gpu_guard_report(const char *what, const char *file, int line,
                         const ALLEGRO_BITMAP *bmp);
/* Check a font's glyph page once (after creation / after a display-found
 * conversion) instead of per glyph. Returns nonzero if it is a MEMORY bitmap
 * that a video target would have to lock for. */
int a5_gpu_guard_font(const ALLEGRO_FONT *font, const char *name);

static inline ALLEGRO_BITMAP *a5_gpu_guard(ALLEGRO_BITMAP *src, const char *what,
                                           const char *file, int line)
{
    if (src != NULL && (al_get_bitmap_flags(src) & ALLEGRO_MEMORY_BITMAP))
    {
        ALLEGRO_BITMAP *dst = al_get_target_bitmap();
        if (dst != NULL && !(al_get_bitmap_flags(dst) & ALLEGRO_MEMORY_BITMAP))
            a5_gpu_guard_report(what, file, line, src);
    }
    return src;
}

#define al_draw_bitmap(b, x, y, f)     al_draw_bitmap(a5_gpu_guard((b), "al_draw_bitmap", __FILE__, __LINE__), (x), (y), (f))
#define al_draw_tinted_bitmap(b, t, x, y, f)     al_draw_tinted_bitmap(a5_gpu_guard((b), "al_draw_tinted_bitmap", __FILE__, __LINE__), (t), (x), (y), (f))
#define al_draw_bitmap_region(b, sx, sy, sw, sh, dx, dy, f)     al_draw_bitmap_region(a5_gpu_guard((b), "al_draw_bitmap_region", __FILE__, __LINE__), (sx), (sy), (sw), (sh), (dx), (dy), (f))
#define al_draw_scaled_bitmap(b, sx, sy, sw, sh, dx, dy, dw, dh, f)     al_draw_scaled_bitmap(a5_gpu_guard((b), "al_draw_scaled_bitmap", __FILE__, __LINE__), (sx), (sy), (sw), (sh), (dx), (dy), (dw), (dh), (f))
#define al_draw_tinted_scaled_bitmap(b, t, sx, sy, sw, sh, dx, dy, dw, dh, f)     al_draw_tinted_scaled_bitmap(a5_gpu_guard((b), "al_draw_tinted_scaled_bitmap", __FILE__, __LINE__), (t), (sx), (sy), (sw), (sh), (dx), (dy), (dw), (dh), (f))

/* ---- Drawing helpers ---- */
/* These wrap Allegro 5's target-bitmap model with a convenient
 * pass-dst-bitmap calling convention */

static inline ALLEGRO_BITMAP * a5_begin_target_bitmap(ALLEGRO_BITMAP * dst)
{
    ALLEGRO_BITMAP * current = al_get_target_bitmap();
    if (current != dst)
        al_set_target_bitmap(dst);
    return current;
}

static inline void a5_end_target_bitmap(ALLEGRO_BITMAP * previous, ALLEGRO_BITMAP * dst)
{
    if (previous != dst)
        al_set_target_bitmap(previous);
}

static inline void a5_draw_sprite(ALLEGRO_BITMAP *dst, ALLEGRO_BITMAP *src, int x, int y)
{
    ALLEGRO_BITMAP *old_target = a5_begin_target_bitmap(dst);
    al_draw_bitmap(src, (float)x, (float)y, 0);
    a5_end_target_bitmap(old_target, dst);
}

/* ---- Blend convention (read before touching any translucent draw) ----
 * Every editor target runs under ALPHA / INVERSE_ALPHA (a5_clear and
 * misc_draw_screen set it), i.e. result = src.rgb*src.a + dst.rgb*(1-src.a)
 * with NON-premultiplied sources. So every translucent tint must be a
 * non-premultiplied colour: rgb untouched, only alpha carrying the fade.
 * Use a5_alpha_tint(a) for a fade. Never build the tint as
 * al_map_rgba_f(a,a,a,a): that is a premultiplied colour and under this
 * blender weights the source by a*a, so a "50 %" tint drew 0.25*src+0.5*dst.
 * (A black tint, al_map_rgba_f(0,0,0,a), is identical in both conventions
 * and is what the shadow helpers use.) Special COF modes (additive, multiply,
 * screen) switch the blender for one draw and put ALPHA/INVERSE_ALPHA back;
 * never wrap them in al_hold_bitmap_drawing. test_blend_convention locks it. */
static inline ALLEGRO_COLOR a5_alpha_tint(float a)
{
    return al_map_rgba_f(1.0f, 1.0f, 1.0f, a);
}

/* Global: set before calling a5_draw_trans_sprite to control blend level.
 * D2 uses trans_b: 0=75% transparent, 1=50%, 2=25%, 3+=screen/luminance */
extern float a5_trans_alpha;

static inline void a5_draw_trans_sprite(ALLEGRO_BITMAP *dst, ALLEGRO_BITMAP *src, int x, int y)
{
    float alpha = a5_trans_alpha;
    ALLEGRO_BITMAP *old_target = a5_begin_target_bitmap(dst);
    al_draw_tinted_bitmap(src, a5_alpha_tint(alpha),
                          (float)x, (float)y, 0);
    a5_end_target_bitmap(old_target, dst);
}

/* Scaled blended sprite for zoomed-out rendering with D2 COF blend modes.
 * div is the scale divisor (1 = normal, 2 = half size, etc.).
 * trans_b selects the D2 blend mode; pass -1 for normal (opaque) drawing. */
static inline void a5_draw_scaled_blended_sprite(ALLEGRO_BITMAP *dst, ALLEGRO_BITMAP *src,
                                                  int x, int y, int div, int trans_b)
{
    ALLEGRO_BITMAP *old_target = a5_begin_target_bitmap(dst);
    float sw = (float)al_get_bitmap_width(src);
    float sh = (float)al_get_bitmap_height(src);
    float dw = sw / (float)div;
    float dh = sh / (float)div;

    if (trans_b < 0) {
        /* Normal opaque drawing */
        al_draw_scaled_bitmap(src, 0, 0, sw, sh, (float)x, (float)y, dw, dh, 0);
    } else {
        switch (trans_b)
        {
            case 0:
                al_draw_tinted_scaled_bitmap(src, a5_alpha_tint(0.25f),
                                              0, 0, sw, sh, (float)x, (float)y, dw, dh, 0);
                break;
            case 1:
                al_draw_tinted_scaled_bitmap(src, a5_alpha_tint(0.50f),
                                              0, 0, sw, sh, (float)x, (float)y, dw, dh, 0);
                break;
            case 2:
                al_draw_tinted_scaled_bitmap(src, a5_alpha_tint(0.75f),
                                              0, 0, sw, sh, (float)x, (float)y, dw, dh, 0);
                break;
            case 3: /* Additive */
                al_set_blender(ALLEGRO_ADD, ALLEGRO_ONE, ALLEGRO_ONE);
                al_draw_scaled_bitmap(src, 0, 0, sw, sh, (float)x, (float)y, dw, dh, 0);
                al_set_blender(ALLEGRO_ADD, ALLEGRO_ALPHA, ALLEGRO_INVERSE_ALPHA);
                break;
            case 4: /* Multiply */
                al_set_blender(ALLEGRO_ADD, ALLEGRO_DEST_COLOR, ALLEGRO_ZERO);
                al_draw_scaled_bitmap(src, 0, 0, sw, sh, (float)x, (float)y, dw, dh, 0);
                al_set_blender(ALLEGRO_ADD, ALLEGRO_ALPHA, ALLEGRO_INVERSE_ALPHA);
                break;
            case 6: /* Screen */
                al_set_blender(ALLEGRO_ADD, ALLEGRO_ONE, ALLEGRO_INVERSE_SRC_COLOR);
                al_draw_scaled_bitmap(src, 0, 0, sw, sh, (float)x, (float)y, dw, dh, 0);
                al_set_blender(ALLEGRO_ADD, ALLEGRO_ALPHA, ALLEGRO_INVERSE_ALPHA);
                break;
            default:
                al_draw_tinted_scaled_bitmap(src, a5_alpha_tint(0.50f),
                                              0, 0, sw, sh, (float)x, (float)y, dw, dh, 0);
                break;
        }
    }

    a5_end_target_bitmap(old_target, dst);
}

/* D2 shadow rendering: draws sprite as a black silhouette that darkens the
 * destination. darkness_level is 0..32 from D2CMP's darkness palette table,
 * where 0 = fully black and 32 = no darkening.
 * Formula: result = dst * (level/32), achieved via black tint with alpha. */
static inline void a5_draw_shadow_sprite(ALLEGRO_BITMAP *dst, ALLEGRO_BITMAP *src,
                                          int x, int y, int darkness_level)
{
    float alpha = 1.0f - (float)darkness_level / 32.0f;
    ALLEGRO_BITMAP *old_target = a5_begin_target_bitmap(dst);
    al_draw_tinted_bitmap(src, al_map_rgba_f(0, 0, 0, alpha),
                          (float)x, (float)y, 0);
    a5_end_target_bitmap(old_target, dst);
}

/* Scaled version for zoomed-out shadow rendering. */
static inline void a5_draw_scaled_shadow_sprite(ALLEGRO_BITMAP *dst, ALLEGRO_BITMAP *src,
                                                 int x, int y, int div, int darkness_level)
{
    float alpha = 1.0f - (float)darkness_level / 32.0f;
    float sw = (float)al_get_bitmap_width(src);
    float sh = (float)al_get_bitmap_height(src);
    float dw = sw / (float)div;
    float dh = sh / (float)div;
    ALLEGRO_BITMAP *old_target = a5_begin_target_bitmap(dst);
    al_draw_tinted_scaled_bitmap(src, al_map_rgba_f(0, 0, 0, alpha),
                                  0, 0, sw, sh, (float)x, (float)y, dw, dh, 0);
    a5_end_target_bitmap(old_target, dst);
}

static inline void a5_blit(ALLEGRO_BITMAP *src, ALLEGRO_BITMAP *dst,
                           int sx, int sy, int dx, int dy, int w, int h)
{
    ALLEGRO_BITMAP *old_target;

    /* Allegro 5 refuses to draw a bitmap onto itself: _bitmap_drawer
       asserts bitmap != dest. The DCC decoder does exactly that when it
       moves a frame cell from its old position to its new one inside a
       direction bitmap, so route an overlapping self-copy through a
       scratch bitmap. ONE/ZERO replaces the destination pixels instead of
       alpha-blending onto them, which is what Allegro 4's blit() -- the
       call this wrapper stands in for -- used to do. */
    if (src == dst)
    {
        ALLEGRO_BITMAP *scratch = al_create_bitmap(w, h);
        if (scratch == NULL)
            return;

        al_set_blender(ALLEGRO_ADD, ALLEGRO_ONE, ALLEGRO_ZERO);

        old_target = a5_begin_target_bitmap(scratch);
        al_draw_bitmap_region(src, (float)sx, (float)sy, (float)w, (float)h,
                              0, 0, 0);
        a5_end_target_bitmap(old_target, scratch);

        old_target = a5_begin_target_bitmap(dst);
        al_draw_bitmap_region(scratch, 0, 0, (float)w, (float)h,
                              (float)dx, (float)dy, 0);
        a5_end_target_bitmap(old_target, dst);

        al_set_blender(ALLEGRO_ADD, ALLEGRO_ALPHA, ALLEGRO_INVERSE_ALPHA);
        al_destroy_bitmap(scratch);
        return;
    }

    old_target = a5_begin_target_bitmap(dst);
    al_draw_bitmap_region(src, (float)sx, (float)sy, (float)w, (float)h,
                          (float)dx, (float)dy, 0);
    a5_end_target_bitmap(old_target, dst);
}

static inline void a5_stretch_blit(ALLEGRO_BITMAP *src, ALLEGRO_BITMAP *dst,
                                   int sx, int sy, int sw, int sh,
                                   int dx, int dy, int dw, int dh)
{
    ALLEGRO_BITMAP *old_target = a5_begin_target_bitmap(dst);
    al_draw_scaled_bitmap(src, (float)sx, (float)sy, (float)sw, (float)sh,
                          (float)dx, (float)dy, (float)dw, (float)dh, 0);
    a5_end_target_bitmap(old_target, dst);
}

static inline void a5_clear(ALLEGRO_BITMAP *bmp)
{
    ALLEGRO_BITMAP *old_target;
    if (bmp == NULL || al_get_bitmap_width(bmp) == 0 || al_get_bitmap_height(bmp) == 0)
        return;
    old_target = a5_begin_target_bitmap(bmp);
    al_set_blender(ALLEGRO_ADD, ALLEGRO_ONE, ALLEGRO_ZERO);
    al_clear_to_color(al_map_rgba(0, 0, 0, 0));
    al_set_blender(ALLEGRO_ADD, ALLEGRO_ALPHA, ALLEGRO_INVERSE_ALPHA);
    a5_end_target_bitmap(old_target, bmp);
}

static inline void a5_clear_to_color(ALLEGRO_BITMAP *bmp, int color)
{
    ALLEGRO_BITMAP *old_target = a5_begin_target_bitmap(bmp);
    al_clear_to_color(pal_color(color));
    a5_end_target_bitmap(old_target, bmp);
}

static inline void a5_putpixel(ALLEGRO_BITMAP *bmp, int x, int y, int color)
{
    ALLEGRO_BITMAP *old_target;
    if (bmp == NULL || al_get_bitmap_width(bmp) == 0 || al_get_bitmap_height(bmp) == 0)
        return;
    old_target = a5_begin_target_bitmap(bmp);
    al_put_pixel(x, y, pal_color(color));
    a5_end_target_bitmap(old_target, bmp);
}

/* ---- Drawing primitives ---- */
static inline void a5_line(ALLEGRO_BITMAP *bmp, int x1, int y1, int x2, int y2, int color)
{
    ALLEGRO_BITMAP *old_target = a5_begin_target_bitmap(bmp);
    al_draw_line((float)x1 + 0.5f, (float)y1 + 0.5f,
                 (float)x2 + 0.5f, (float)y2 + 0.5f, pal_color(color), 1.0f);
    a5_end_target_bitmap(old_target, bmp);
}

static inline void a5_rect(ALLEGRO_BITMAP *bmp, int x1, int y1, int x2, int y2, int color)
{
    ALLEGRO_BITMAP *old_target = a5_begin_target_bitmap(bmp);
    al_draw_rectangle((float)x1 + 0.5f, (float)y1 + 0.5f,
                      (float)x2 + 0.5f, (float)y2 + 0.5f, pal_color(color), 1.0f);
    a5_end_target_bitmap(old_target, bmp);
}

static inline void a5_rectfill(ALLEGRO_BITMAP *bmp, int x1, int y1, int x2, int y2, int color)
{
    ALLEGRO_BITMAP *old_target = a5_begin_target_bitmap(bmp);
    al_draw_filled_rectangle((float)x1, (float)y1, (float)x2 + 1.0f, (float)y2 + 1.0f,
                             pal_color(color));
    a5_end_target_bitmap(old_target, bmp);
}

static inline void a5_hline(ALLEGRO_BITMAP *bmp, int x1, int y, int x2, int color)
{
    a5_line(bmp, x1, y, x2, y, color);
}

static inline void a5_vline(ALLEGRO_BITMAP *bmp, int x, int y1, int y2, int color)
{
    a5_line(bmp, x, y1, x, y2, color);
}

/* ---- Text rendering ---- */
/* Wraps al_draw_textf with target-bitmap save/restore */
#define a5_textprintf(bmp, fnt, x, y, color, ...) \
    do { \
        ALLEGRO_BITMAP *_old = a5_begin_target_bitmap(bmp); \
        al_draw_textf(a5_font, pal_color(color), (float)(x), (float)(y), 0, __VA_ARGS__); \
        a5_end_target_bitmap(_old, bmp); \
    } while(0)


/* ---- UI scale: see ui/ui_scale.h ---- */
extern float a5_ui_scale;
extern ALLEGRO_FONT *a5_ui_font;

#define UI_BAR_H      14 /* logical height of one bar row, line included */
#define UI_BAR_TEXT_Y 3  /* where an 8-pixel text cell sits in that row */
#define UI_TOP_BAR_H  (glb_ds1edit.show_2nd_row ? 2 * UI_BAR_H : UI_BAR_H)

static inline int ui_w(void)
{
   return (int)((float)al_get_display_width(a5_display) / a5_ui_scale);
}
static inline int ui_h(void)
{
   return (int)((float)al_get_display_height(a5_display) / a5_ui_scale);
}

static inline void ui_begin(ALLEGRO_TRANSFORM *saved)
{
   ALLEGRO_TRANSFORM t;

   al_copy_transform(saved, al_get_current_transform());
   al_identity_transform(&t);
   al_scale_transform(&t, a5_ui_scale, a5_ui_scale);
   al_use_transform(&t);
}

/* The same, with the origin at a physical point: for text that belongs to a
   place on the map but reads at the UI scale. */
static inline void ui_begin_at(ALLEGRO_TRANSFORM *saved, int x, int y)
{
   ALLEGRO_TRANSFORM t;

   al_copy_transform(saved, al_get_current_transform());
   al_identity_transform(&t);
   al_scale_transform(&t, a5_ui_scale, a5_ui_scale);
   al_translate_transform(&t, (float)x, (float)y);
   al_use_transform(&t);
}

static inline void ui_end(const ALLEGRO_TRANSFORM *saved)
{
   al_use_transform(saved);
}

/* Draw text at a logical position, centred on the 8-pixel cell callers still
   lay out for. The glyphs are already at physical size, so the transform comes
   off for them, and they carry premultiplied alpha whatever blender is set. */
static inline void ui_text(ALLEGRO_COLOR color, float x, float y, int flags, const char *str)
{
   ALLEGRO_TRANSFORM saved, identity;
   int op, src, dst;

   if (a5_ui_font == NULL)
   {
      al_draw_text(a5_font, color, x, y, flags, str);
      return;
   }

   al_copy_transform(&saved, al_get_current_transform());
   al_transform_coordinates(&saved, &x, &y);
   y += (8.0f * a5_ui_scale - (float)al_get_font_line_height(a5_ui_font)) / 2.0f;
   al_identity_transform(&identity);
   al_use_transform(&identity);
   al_get_blender(&op, &src, &dst);
   al_set_blender(ALLEGRO_ADD, ALLEGRO_ONE, ALLEGRO_INVERSE_ALPHA);
   al_draw_text(a5_ui_font, color, (float)(int)x, (float)(int)y, flags, str);
   al_set_blender(op, src, dst);
   al_use_transform(&saved);
}

static inline void ui_textf(ALLEGRO_COLOR color, float x, float y, int flags, const char *fmt, ...)
{
   char buf[1024];
   va_list ap;

   va_start(ap, fmt);
   vsnprintf(buf, sizeof(buf), fmt, ap);
   va_end(ap);
   ui_text(color, x, y, flags, buf);
}

/* Logical width of a string. */
static inline int ui_text_width(const char *str)
{
   if (a5_ui_font == NULL)
      return al_get_text_width(a5_font, str);
   return (int)((float)al_get_text_width(a5_ui_font, str) / a5_ui_scale + 0.5f);
}

/* ---- Keyboard compat ---- */
/* Keyboard state: al_key_down(&state, ALLEGRO_KEY_X) */
extern ALLEGRO_KEYBOARD_STATE a5_kb_state;

/* Short KEY_* aliases for Allegro 5 key constants used by the editor */
#define KEY_A         ALLEGRO_KEY_A
#define KEY_C         ALLEGRO_KEY_C
#define KEY_D         ALLEGRO_KEY_D
#define KEY_G         ALLEGRO_KEY_G
#define KEY_H         ALLEGRO_KEY_H
#define KEY_I         ALLEGRO_KEY_I
#define KEY_N         ALLEGRO_KEY_N
#define KEY_O         ALLEGRO_KEY_O
#define KEY_P         ALLEGRO_KEY_P
#define KEY_Q         ALLEGRO_KEY_Q
#define KEY_R         ALLEGRO_KEY_R
#define KEY_S         ALLEGRO_KEY_S
#define KEY_T         ALLEGRO_KEY_T
#define KEY_U         ALLEGRO_KEY_U
#define KEY_W         ALLEGRO_KEY_W
#define KEY_X         ALLEGRO_KEY_X
#define KEY_0         ALLEGRO_KEY_0
#define KEY_1         ALLEGRO_KEY_1
#define KEY_2         ALLEGRO_KEY_2
#define KEY_3         ALLEGRO_KEY_3
#define KEY_4         ALLEGRO_KEY_4
#define KEY_5         ALLEGRO_KEY_5
#define KEY_6         ALLEGRO_KEY_6
#define KEY_7         ALLEGRO_KEY_7
#define KEY_8         ALLEGRO_KEY_8
#define KEY_9         ALLEGRO_KEY_9
#define KEY_UP        ALLEGRO_KEY_UP
#define KEY_DOWN      ALLEGRO_KEY_DOWN
#define KEY_LEFT      ALLEGRO_KEY_LEFT
#define KEY_RIGHT     ALLEGRO_KEY_RIGHT
#define KEY_ESC       ALLEGRO_KEY_ESCAPE
#define KEY_SPACE     ALLEGRO_KEY_SPACE
#define KEY_TAB       ALLEGRO_KEY_TAB
#define KEY_ENTER     ALLEGRO_KEY_ENTER
#define KEY_F1        ALLEGRO_KEY_F1
#define KEY_F2        ALLEGRO_KEY_F2
#define KEY_F3        ALLEGRO_KEY_F3
#define KEY_F4        ALLEGRO_KEY_F4
#define KEY_F5        ALLEGRO_KEY_F5
#define KEY_F6        ALLEGRO_KEY_F6
#define KEY_F7        ALLEGRO_KEY_F7
#define KEY_F8        ALLEGRO_KEY_F8
#define KEY_F9        ALLEGRO_KEY_F9
#define KEY_F10       ALLEGRO_KEY_F10
#define KEY_F11       ALLEGRO_KEY_F11
#define KEY_F12       ALLEGRO_KEY_F12
#define KEY_LSHIFT    ALLEGRO_KEY_LSHIFT
#define KEY_RSHIFT    ALLEGRO_KEY_RSHIFT
#define KEY_LCONTROL  ALLEGRO_KEY_LCTRL
#define KEY_RCONTROL  ALLEGRO_KEY_RCTRL
#define KEY_MINUS_PAD ALLEGRO_KEY_PAD_MINUS
#define KEY_PLUS_PAD  ALLEGRO_KEY_PAD_PLUS
#define KEY_EQUALS    ALLEGRO_KEY_EQUALS
#define KEY_DEL       ALLEGRO_KEY_DELETE
#define KEY_MINUS     ALLEGRO_KEY_MINUS
#define KEY_BACKSPACE ALLEGRO_KEY_BACKSPACE
#define KEY_HOME      ALLEGRO_KEY_HOME
#define KEY_END       ALLEGRO_KEY_END
#define KEY_TILDE     ALLEGRO_KEY_TILDE
#define KEY_DEL_PAD   ALLEGRO_KEY_PAD_DELETE
#define KEY_ENTER_PAD ALLEGRO_KEY_PAD_ENTER
#define KEY_ALT       ALLEGRO_KEY_ALT
#define KEY_ALTGR     ALLEGRO_KEY_ALTGR
#define KEY_INSERT    ALLEGRO_KEY_INSERT
#define KEY_0_PAD     ALLEGRO_KEY_PAD_0
#define KEY_1_PAD     ALLEGRO_KEY_PAD_1
#define KEY_2_PAD     ALLEGRO_KEY_PAD_2
#define KEY_3_PAD     ALLEGRO_KEY_PAD_3
#define KEY_4_PAD     ALLEGRO_KEY_PAD_4
#define KEY_5_PAD     ALLEGRO_KEY_PAD_5
#define KEY_6_PAD     ALLEGRO_KEY_PAD_6
#define KEY_7_PAD     ALLEGRO_KEY_PAD_7
#define KEY_8_PAD     ALLEGRO_KEY_PAD_8
#define KEY_9_PAD     ALLEGRO_KEY_PAD_9
#define KEY_PGUP      ALLEGRO_KEY_PGUP
#define KEY_PGDN      ALLEGRO_KEY_PGDN
#define KEY_LBRACKET  ALLEGRO_KEY_OPENBRACE
#define KEY_RBRACKET  ALLEGRO_KEY_CLOSEBRACE

/* Global 'font' alias for a5_font */
#define font a5_font

/* 'screen' is NOT #defined here because it is used as a struct member name
 * (glb_config.screen). Use al_get_backbuffer(a5_display) directly in the
 * few places that need the display backbuffer. */

/* Keys that were held when the window lost focus. The matching key-up is
   delivered to whoever took focus, never to us, so Allegro would go on
   reporting them held forever -- Alt-Tab with a key down and it latches. A key
   stays suppressed until we see it genuinely pressed again.

   al_clear_keyboard_state() would do this for us, but it sits behind
   ALLEGRO_UNSTABLE and is not dependable across the vcpkg, distro and
   Homebrew builds this project targets. Declared in ui/input.h. */
#include "ui/input.h"

/* The keymod that means "Ctrl" in a KEY_CHAR event. */
#ifdef __APPLE__
   #define DS1_KEYMOD_PRIMARY (ALLEGRO_KEYMOD_CTRL | ALLEGRO_KEYMOD_COMMAND)
#else
   #define DS1_KEYMOD_PRIMARY ALLEGRO_KEYMOD_CTRL
#endif

/* key_pressed(k): is key k held down right now? For one-shot commands use
   key_hit(k) from ui/input.h instead -- see the note there. */
static inline bool ds1_key_is_down(int k)
{
   if (k <= 0 || k >= ALLEGRO_KEY_MAX)
      return false;
#ifdef __APPLE__
   /* Cmd works wherever Ctrl does. */
   if ((k == ALLEGRO_KEY_LCTRL || k == ALLEGRO_KEY_RCTRL) &&
       al_key_down(&a5_kb_state, ALLEGRO_KEY_COMMAND) &&
       !a5_key_suppressed[ALLEGRO_KEY_COMMAND])
      return true;
#endif
   return al_key_down(&a5_kb_state, k) && !a5_key_suppressed[k];
}
#define key_pressed(k) ds1_key_is_down(k)

/* ---- Mouse compat ---- */
#ifdef __APPLE__
#include "mac_pointer.h"
#endif

extern ALLEGRO_MOUSE_STATE a5_ms_state;

#define a5_mouse_x (a5_ms_state.x)
#define a5_mouse_y (a5_ms_state.y)
#define a5_mouse_b (a5_ms_state.buttons)
#define a5_mouse_z (a5_ms_state.z)

/* The pointer in the logical pixels ui_begin() draws in. */
#define ui_mouse_x() ((int)((float)a5_mouse_x / a5_ui_scale))
#define ui_mouse_y() ((int)((float)a5_mouse_y / a5_ui_scale))

/* Everything goes through these rather than al_get_mouse_state() and friends.
   On macOS the pointer comes from Cocoa, not Allegro's driver (mac_pointer.m),
   and elsewhere al_install_mouse() can fail, leaving the editor keyboard-only.
   Allegro dereferences its driver in these calls without checking it. With no
   pointer the state reads as all zeroes: at the origin, no buttons down. */
static inline bool a5_mouse_available(void)
{
#ifdef __APPLE__
   if (ds1_mac_pointer_active())
      return true;
#endif
   return al_is_mouse_installed();
}

static inline void a5_get_mouse_state(ALLEGRO_MOUSE_STATE *state)
{
#ifdef __APPLE__
   if (ds1_mac_pointer_active())
   {
      ds1_mac_pointer_get_state(state);
      return;
   }
#endif
   if (al_is_mouse_installed())
      al_get_mouse_state(state);
   else
      memset(state, 0, sizeof(*state));
}

static inline bool a5_set_mouse_xy(ALLEGRO_DISPLAY *display, int x, int y)
{
#ifdef __APPLE__
   if (ds1_mac_pointer_active())
      return ds1_mac_pointer_warp(x, y);
#endif
   return al_is_mouse_installed() && al_set_mouse_xy(display, x, y);
}

static inline void a5_register_mouse_events(ALLEGRO_EVENT_QUEUE *queue)
{
#ifdef __APPLE__
   if (ds1_mac_pointer_active())
   {
      al_register_event_source(queue, ds1_mac_pointer_event_source());
      return;
   }
#endif
   if (al_is_mouse_installed())
      al_register_event_source(queue, al_get_mouse_event_source());
}

/* ---- Misc compat ---- */
#define rest(ms) al_rest((double)(ms) / 1000.0)

/* makecol - color from RGB. Returns closest palette index. */
static inline int a5_makecol(int r, int g, int b)
{
    if (a5_current_palette != NULL)
        return palette_find_closest(a5_current_palette, (uint8_t)r, (uint8_t)g, (uint8_t)b);
    /* Fallback: encode as a raw index (won't look right but won't crash) */
    return (r > 128) ? 255 : 0;
}
#define makecol(r,g,b) a5_makecol(r,g,b)

/* Allegro 5 config handle — loaded in config.c */
extern ALLEGRO_CONFIG *a5_config;

/* textout - fixed text rendering (no format string) */
#define a5_textout(bmp, fnt, text, x, y, color) a5_textprintf(bmp, fnt, x, y, color, "%s", text)



/* Case-insensitive compare: MSVC spells it _stricmp, POSIX strcasecmp.
   Map whichever names the code uses onto the one the platform provides. */
#ifdef WIN32
   #ifndef stricmp
   #define stricmp  _stricmp
   #endif
   #ifndef strcasecmp
   #define strcasecmp  _stricmp
   #endif
   #ifndef strncasecmp
   #define strncasecmp _strnicmp
   #endif
   #ifndef strnicmp
   #define strnicmp    _strnicmp
   #endif
#else
   #include <strings.h>
   #ifndef stricmp
   #define stricmp   strcasecmp
   #endif
   #ifndef strnicmp
   #define strnicmp  strncasecmp
   #endif
   #define _stricmp  strcasecmp
   #define _strnicmp strncasecmp
#endif

/* file_exists - wraps al_filename_exists */
static inline int a5_file_exists(const char *path)
{
    return al_filename_exists(path);
}

/* get_extension - returns pointer to extension after the dot */
static inline const char *a5_get_extension(const char *path)
{
    const char *dot = strrchr(path, '.');
    return dot ? dot + 1 : "";
}

#endif /* _A5_COMPAT_H_ */
