/* The device a display actually bound: GL_RENDERER on OpenGL, the Direct3D 9
 * adapter description on Windows Direct3D. Used to resolve renderer = auto
 * and to report software rasterizers. */

#ifndef DS1EDIT_RENDER_DISPLAY_DEVICE_H
#define DS1EDIT_RENDER_DISPLAY_DEVICE_H

#include <stddef.h>

struct ALLEGRO_DISPLAY;

/* 1 and the name in out (truncated to cap), or 0 and "" when unknown. On
   OpenGL this makes the display's backbuffer the target bitmap. */
int display_device_name(struct ALLEGRO_DISPLAY *d, char *out, size_t cap);

#endif
