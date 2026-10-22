/* See display_device.h. */

#include <stdio.h>
#include <string.h>

#include <allegro5/allegro.h>
#ifdef DS1EDIT_HAVE_GL
#include <allegro5/allegro_opengl.h>
#endif
#if defined(_WIN32)
#define COBJMACROS
#include <d3d9.h>
#include <allegro5/allegro_direct3d.h>
#endif

#include "render/display_device.h"

int display_device_name(ALLEGRO_DISPLAY *d, char *out, size_t cap)
{
   int flags;

   if ((out == NULL) || (cap == 0))
      return 0;
   out[0] = 0;
   if (d == NULL)
      return 0;
   flags = al_get_display_flags(d);

#ifdef DS1EDIT_HAVE_GL
   if (flags & ALLEGRO_OPENGL)
   {
      const char *r;
      /* glGetString needs this display's context current. */
      al_set_target_backbuffer(d);
      r = (const char *) glGetString(GL_RENDERER);
      if (r == NULL)
         return 0;
      snprintf(out, cap, "%s", r);
      return 1;
   }
#endif

#if defined(_WIN32)
   if (flags & ALLEGRO_DIRECT3D_INTERNAL)
   {
      LPDIRECT3DDEVICE9              dev = al_get_d3d_device(d);
      IDirect3D9                    *d3d = NULL;
      D3DDEVICE_CREATION_PARAMETERS  cp;
      D3DADAPTER_IDENTIFIER9         id;

      if (dev == NULL)
         return 0;
      if (FAILED(IDirect3DDevice9_GetDirect3D(dev, &d3d)) || (d3d == NULL))
         return 0;
      if (SUCCEEDED(IDirect3DDevice9_GetCreationParameters(dev, &cp)) &&
          SUCCEEDED(IDirect3D9_GetAdapterIdentifier(d3d, cp.AdapterOrdinal, 0, &id)))
         snprintf(out, cap, "%s", id.Description);
      IDirect3D9_Release(d3d);
      return out[0] != 0;
   }
#endif

   (void) flags;
   return 0;
}
