/* Derived from win_ds1edit by Paul Siramy.
 * See NOTICE at the repository root for attribution and license status. */

#ifndef _MISC_H_

#define _MISC_H_

void   misc_pal_d2_2_vga               (int pal_idx);
int    misc_qsort_helper_block_table_1 (const void * e1, const void * e2);
int    misc_qsort_helper_block_table_2 (const void * e1, const void * e2);
void   misc_check_tiles_conflicts      (int ds1_idx);
void   misc_make_block_table           (int ds1_idx);
double misc_gamma_value                (int gt);
void   ds1edit_init_txt_requirements   (void);  /* defined in main.c */
ALLEGRO_BITMAP * misc_walkable_combination(int mask, int z, int i);
void   misc_read_gamma                 (void);
void   misc_update_pal_with_gamma      (void);
/* misc_make_cmaps_helper removed — logic moved to palette_build_select_colormap() */
void   misc_make_cmaps                 (void);
int    misc_load_pal_from_disk         (int pal_idx);
void   misc_save_pal_on_disk           (int pal_idx, UBYTE * d2_pal_ptr);
int    misc_my_fgets                   (char * dst, int max, FILE * in);
char * misc_search_name                (char * tmp);
void   misc_open_1_ds1                 (int ds1_idx, char * name, int type, int def, int new_width, int new_height);
/* Same, but a map that cannot be loaded is reported instead of ending the
 * program: returns 0, or -1 with the reason in `error` and the slot left
 * empty. misc_open_1_ds1() is this plus the historical exit, for command-line
 * maps where the exit code matters. */
int    misc_open_1_ds1_checked         (int ds1_idx, char * name, int type, int def, int new_width, int new_height,
                                        char * error, size_t error_cap);
void   misc_open_several_ds1           (char * filename);
void   misc_walkable_tile_info     (void);
int    misc_seach_block_or4            (int ds1_idx, BLOCK_TABLE_S * bt_ptr, int b, int m, int s);
void   misc_search_walk_infos          (int ds1_idx, int x, int y, UBYTE * dsttable);
int    misc_load_mpq_file              (char * filename, char ** buffer, long * buf_len, int output);
int    misc_get_txt_column_num         (RQ_ENUM txt_idx, char * col_name);
void   misc_open_1_ds1_force_dt1       (int ds1_idx);
void   misc_pl2_correct                (int i);
int    misc_cmd_line_parse             (int argc, char ** argv);
/*
void   misc_restore_mouse_background   (void);
void   misc_save_mouse_background      (int x, int y);
void   misc_draw_mouse_cursor          (int x, int y, int restore_background_first);
void   misc_set_mouse_cursor           (BITMAP * sprite);
*/
void   misc_draw_screen                (int mx, int my);

/* Draw the whole frame into the backbuffer without showing it. A loop that puts
   a popup over the map calls this before the popup on every pass, then flips:
   after a flip the backbuffer holds an older frame or nothing at all, so drawing
   only the popup made the window alternate between two pictures (#51, #52). */
void misc_compose_screen(int mx, int my);

/* Wall time in ms that the last misc_draw_screen() took, present included.
   wpreview_draw_tiles() calls it, so without this the main loop's "render"
   figure silently folds compositing and al_flip_display together -- and those
   two point at completely different bugs. */
extern double glb_present_ms;
int    misc_increase_ds1_objects_max   (int ds1_idx, long nb_objects);
void   ds1edit_recreate_render_targets (void);
void   ds1edit_restore_gpu_bitmaps (void);
extern char glb_display_driver[200];       /* "Direct3D" / "OpenGL: <renderer>" */
const char *ds1edit_build_identity (void); /* "<version> (<Debug|Release>)" */
#endif
