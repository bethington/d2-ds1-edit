#include <stdio.h>
#include <string.h>
#include "support/editor_test_state.h"
#include "core/ds1.h"
#include "core/ds1_save_io.h"

int main(int argc, char **argv)
{
    FILE *out;
    int written, closed;
    char error[1024];
    if (argc != 5 || (strcmp(argv[1], "dump") && strcmp(argv[1], "save")) ||
        strcmp(argv[3], "--out")) return 2;
    editor_test_state_init(1, 0, 0);
    if (ds1_read(argv[2], 0, 0, 0)) return 2;
    if (!strcmp(argv[1], "save"))
    {
        if (strlen(argv[4]) >= sizeof glb_ds1[0].name) return 2;
        strcpy(glb_ds1[0].name, argv[4]);
        written = ds1_save_checked(0, 0, error, sizeof error);
        if (!written)
        {
            fprintf(stderr, "%s\n", error);
            if (!strcmp(error, ds1_save_legacy_tags_error))
            {
                printf("DS1_SAVE_REJECTED legacy_tag_conversion_unverified\n");
                editor_test_state_destroy();
                return 3;
            }
        }
        editor_test_state_destroy();
        return written ? 0 : 1;
    }
    out = fopen(argv[4], "wb");
    if (!out) { editor_test_state_destroy(); return 2; }
    written = editor_test_write_snapshot(out, 0);
    closed = fclose(out);
    editor_test_state_destroy();
    return written && !closed ? 0 : 1;
}
