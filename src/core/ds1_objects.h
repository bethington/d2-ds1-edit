#ifndef DS1_OBJECTS_H
#define DS1_OBJECTS_H
/* Shared implementation used by misc's compatibility wrapper and real-reader
 * tests. Preserves the editor's existing growth/granularity policy. */
int ds1_objects_grow(int ds1_idx, long nb_objects);
#endif
