/* See render_select.h. */

#include <ctype.h>
#include <string.h>

#include "render/render_select.h"

/* Renderer strings of rasterizers that run on the CPU. "GDI Generic" is
   Microsoft's OpenGL 1.1 fallback; llvmpipe/softpipe/swrast are Mesa's;
   "Microsoft Basic Render Driver" is WARP behind Direct3D (and behind Mesa's
   d3d12 driver, whose string wraps it). */
static const char *const k_software_devices[] = {
   "GDI Generic", "llvmpipe", "softpipe", "swrast", "Software Rasterizer",
   "Microsoft Basic Render Driver", "WARP"
};

static int s_active = DS1EDIT_RENDERER_GPU;

static int word_is(const char *start, size_t len, const char *word)
{
   size_t i;
   if (strlen(word) != len)
      return 0;
   for (i = 0; i < len; i++)
      if (tolower((unsigned char) start[i]) != word[i])
         return 0;
   return 1;
}

int render_select_parse(const char *text)
{
   const char *start, *end;

   if (text == NULL)
      return -1;
   start = text;
   while (isspace((unsigned char) *start))
      start++;
   end = start + strlen(start);
   while ((end > start) && isspace((unsigned char) end[-1]))
      end--;
   if (word_is(start, (size_t) (end - start), "software"))
      return DS1EDIT_RENDERER_SOFTWARE;
   if (word_is(start, (size_t) (end - start), "gpu"))
      return DS1EDIT_RENDERER_GPU;
   if (word_is(start, (size_t) (end - start), "auto"))
      return DS1EDIT_RENDERER_AUTO;
   return -1;
}

const char *render_select_name(int renderer)
{
   switch (renderer)
   {
   case DS1EDIT_RENDERER_GPU:      return "gpu";
   case DS1EDIT_RENDERER_SOFTWARE: return "software";
   case DS1EDIT_RENDERER_AUTO:     return "auto";
   default:                        return "?";
   }
}

int render_select_is_software_device(const char *device)
{
   size_t i;

   if (device == NULL)
      return 0;
   for (i = 0; i < sizeof(k_software_devices) / sizeof(k_software_devices[0]); i++)
      if (strstr(device, k_software_devices[i]) != NULL)
         return 1;
   return 0;
}

int render_select_resolve(int setting, const char *device)
{
   switch (setting)
   {
   case DS1EDIT_RENDERER_SOFTWARE:
      return DS1EDIT_RENDERER_SOFTWARE;
   case DS1EDIT_RENDERER_AUTO:
      return render_select_is_software_device(device) ? DS1EDIT_RENDERER_SOFTWARE
                                                      : DS1EDIT_RENDERER_GPU;
   default:
      return DS1EDIT_RENDERER_GPU;
   }
}

void render_select_set_active(int renderer)
{
   s_active = (renderer == DS1EDIT_RENDERER_SOFTWARE) ? DS1EDIT_RENDERER_SOFTWARE
                                                      : DS1EDIT_RENDERER_GPU;
}

int render_select_active(void)
{
   return s_active;
}

int render_select_gpu_draws_map(void)
{
   return s_active != DS1EDIT_RENDERER_SOFTWARE;
}

const char *render_select_hud_label(int setting, int active)
{
   int sw = (active == DS1EDIT_RENDERER_SOFTWARE);

   if (setting == DS1EDIT_RENDERER_AUTO)
      return sw ? "auto->sw" : "auto->gpu";
   return sw ? "render=sw" : "render=gpu";
}
