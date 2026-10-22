#ifndef EDITOR_TEST_STATE_H
#define EDITOR_TEST_STATE_H
#include <setjmp.h>
#include <stdio.h>
#include <stddef.h>
#include "structs.h"

void editor_test_state_init(int map_count, int width, int height);
void editor_test_state_destroy(void);
int editor_test_write_snapshot(FILE *out, int map_index);
/* Physical padding makes old out-of-reported-range reads deterministic in RED
 * tests. The reported logical length remains the parser's only valid input. */
void editor_test_set_image(const unsigned char *data, size_t physical, long logical);
extern jmp_buf editor_test_error_jmp;
extern int editor_test_expect_error;
extern int editor_test_grow_calls;
extern int editor_test_workspace_coords;
extern char editor_test_last_error[512];
#endif
