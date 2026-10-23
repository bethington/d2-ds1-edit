/* Which map renderer runs: the INI's `renderer = software | gpu | auto`,
 * resolved against the device the display bound. During the transition
 * (spec, Selection) `auto` picks software only on a known software
 * rasterizer. No Allegro dependency. */

#ifndef DS1EDIT_RENDER_SELECT_H
#define DS1EDIT_RENDER_SELECT_H

#ifdef __cplusplus
extern "C" {
#endif

enum
{
   DS1EDIT_RENDERER_GPU      = 0,
   DS1EDIT_RENDERER_SOFTWARE = 1,
   DS1EDIT_RENDERER_AUTO     = 2
};

int         render_select_parse(const char *text);
const char *render_select_name(int renderer);
int         render_select_is_software_device(const char *device);
int         render_select_resolve(int setting, const char *device);
void        render_select_set_active(int renderer);
int         render_select_active(void);
/* 1 when preview.c's Allegro passes draw the map (tiles and objects, OOB
   sprites included); 0 when the software compositor already did. */
int         render_select_gpu_draws_map(void);
/* The HUD's renderer indicator: "render=sw" / "render=gpu" for an explicit
   setting, "auto->sw" / "auto->gpu" when `renderer = auto` chose. */
const char *render_select_hud_label(int setting, int active);

#ifdef __cplusplus
}
#endif

#endif
