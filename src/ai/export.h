#ifndef _DS1EDIT_AI_EXPORT_H_
#define _DS1EDIT_AI_EXPORT_H_

// Batch-export floor tile grids from all DS1 files under a directory tree.
// Writes one JSON per DS1 into <output_dir>/grids/, preserving the relative
// subdirectory structure.  Pure binary parsing -- no DT1 or display needed.
// Returns 0 on success, -1 on fatal error.
int ai_export_grids(const char *ds1_dir, const char *output_dir);

// Export a visual catalog of every floor tile found in DT1 files under a
// directory tree.  Writes one PNG per tile into <output_dir>/tiles/ and a
// tile_index.json that maps tile identifiers to filenames.
// Requires Allegro image addon initialised (for al_save_bitmap).
// Returns 0 on success, -1 on fatal error.
int ai_export_tile_catalog(const char *dt1_dir, const char *output_dir);

#endif
