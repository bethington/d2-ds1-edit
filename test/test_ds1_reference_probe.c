#include <stdio.h>
#include <string.h>
#include "support/editor_test_state.h"
#include "core/ds1.h"

int main(int argc, char **argv)
{
    FILE *out;
    int written, closed;
    if (argc != 5 || strcmp(argv[1], "dump") || strcmp(argv[3], "--out")) return 2;
    editor_test_state_init(1, 0, 0);
    if (ds1_read(argv[2], 0, 0, 0)) return 2;
    out = fopen(argv[4], "wb");
    if (!out) { editor_test_state_destroy(); return 2; }
    written = editor_test_write_snapshot(out, 0);
    closed = fclose(out);
    editor_test_state_destroy();
    return written && !closed ? 0 : 1;
}
