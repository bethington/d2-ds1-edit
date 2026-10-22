/* Synthetic archive transport; production resource order, TXT parsing and
 * overlay fallback are linked unchanged. No original game data is used. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#include "unity.h"
#include "structs.h"
#include "misc.h"
#include "core/txtread.h"

CONFIG_S glb_config;
GLB_DS1EDIT_S glb_ds1edit;
GLB_MPQ_S glb_mpq_struct[MAX_MPQ_FILE], *glb_mpq;
DS1_S *glb_ds1;
char glb_tiles_path[30], glb_ds1edit_data_dir[80];
char *glb_path_lvltypes_mem, *glb_path_lvltypes_def;
char *glb_path_lvlprest_mem, *glb_path_lvlprest_def;
char *glb_path_obj_mem, *glb_path_obj_def;
char *glb_path_objects_mem, *glb_path_objects_def;
char **glb_txt_req_ptr[RQ_MAX];
static char *required[] = {"Id", "Name", NULL};
static jmp_buf error_jmp;
static int expect_error, archive_calls, overlay_calls;
static char error_text[512], last_path[512];
static const char *payloads[4], *overlays[1];
static const char *virtual_path = "data\\global\\excel\\lvltypes.txt";
static void *provided_buffer;
static size_t provided_size;

/* Force the same ownership transition a moving realloc performs. The only
 * buffers resized in this target are provide()'s exactly sized TXT buffers. */
void *resource_test_realloc(void *buffer, size_t size)
{
    void *moved;
    TEST_ASSERT_EQUAL_PTR(provided_buffer, buffer);
    TEST_ASSERT_EQUAL(provided_size, size);
    moved = malloc(size); TEST_ASSERT_NOT_NULL(moved);
    memcpy(moved, buffer, size);
    free(buffer);
    provided_buffer = moved;
    return moved;
}

void ds1edit_error(const char *message)
{
    snprintf(error_text, sizeof error_text, "%s", message);
    if (expect_error) longjmp(error_jmp, 1);
    TEST_FAIL_MESSAGE(message);
    abort();
}
/* Asset-loading paths are unavailable; these are never successful substitutes. */
int dt1_add(char *path) { (void)path; ds1edit_error("DT1 decode outside resource harness"); return -1; }
int dt1_add_special(char *path) { return dt1_add(path); }

static int provide(const char *payload, void **buffer, long *length)
{
    *buffer = NULL; *length = 0;
    if (!payload) return -1;
    *length = (long)strlen(payload);
    *buffer = malloc((size_t)*length + 1); TEST_ASSERT_NOT_NULL(*buffer);
    provided_buffer = *buffer; provided_size = (size_t)*length + 1;
    memcpy(*buffer, payload, (size_t)*length + 1);
    return 0;
}
int mod_load_in_mem(char *dir, char *path, void **buffer, long *length)
{
    ++overlay_calls; snprintf(last_path, sizeof last_path, "%s", path);
    if (dir && stricmp(path, virtual_path) == 0)
    {
        if (!strcmp(dir, "overlay-first")) return provide(overlays[0], buffer, length);
    }
    return provide(NULL, buffer, length);
}
int mpq_batch_load_in_mem(char *path, void **buffer, long *length, int output)
{
    int slot = (int)(glb_mpq - glb_mpq_struct);
    (void)output;
    ++archive_calls; snprintf(last_path, sizeof last_path, "%s", path);
    if (stricmp(path, virtual_path) == 0) return provide(payloads[slot], buffer, length);
    /* Same basename, different complete virtual key. */
    if (stricmp(path, "data\\other\\lvltypes.txt") == 0)
        return provide(slot == 2 ? "other-path" : NULL, buffer, length);
    return provide(NULL, buffer, length);
}
void setUp(void)
{
    int i;
    memset(&glb_config, 0, sizeof glb_config);
    memset(&glb_ds1edit, 0, sizeof glb_ds1edit);
    memset(glb_mpq_struct, 0, sizeof glb_mpq_struct);
    memset(payloads, 0, sizeof payloads); memset(overlays, 0, sizeof overlays);
    memset(glb_txt_req_ptr, 0, sizeof glb_txt_req_ptr);
    glb_txt_req_ptr[RQ_LVLTYPE] = required;
    archive_calls = overlay_calls = expect_error = 0;
    error_text[0] = last_path[0] = 0;
    for (i = 0; i < 4; ++i) { glb_mpq_struct[i].is_open = TRUE; glb_config.mpq_file[i] = "authored"; }
}
void tearDown(void)
{
    expect_error = 0;
    glb_ds1edit.lvltypes_buff = txt_destroy(glb_ds1edit.lvltypes_buff);
}
static void expect_bytes(const char *path, const char *expected)
{
    char *buffer = NULL; long length = 0;
    TEST_ASSERT_NOT_EQUAL(-1, misc_load_mpq_file((char *)path, &buffer, &length, 0));
    TEST_ASSERT_EQUAL(strlen(expected), length);
    TEST_ASSERT_EQUAL_MEMORY(expected, buffer, (size_t)length); free(buffer);
}
static void patch_then_expansion_then_data_then_character_order(void)
{
    int first, i;
    const char *values[] = {"patch", "expansion", "data", "character"};
    for (first = 0; first < 4; ++first)
    {
        for (i = 0; i < 4; ++i) payloads[i] = i < first ? NULL : values[i];
        archive_calls = 0;
        expect_bytes(virtual_path, values[first]);
        TEST_ASSERT_EQUAL(first + 1, archive_calls);
        TEST_ASSERT_EQUAL_PTR(&glb_mpq_struct[first], glb_mpq);
    }
}
static void closed_archives_are_never_consulted(void)
{
    payloads[0] = "closed patch"; payloads[2] = "base";
    glb_mpq_struct[0].is_open = FALSE;
    expect_bytes(virtual_path, "base"); TEST_ASSERT_EQUAL(2, archive_calls);
}
static void overlay_is_explicit_and_not_used_in_vanilla_lane(void)
{
    payloads[0] = "vanilla"; overlays[0] = "first";
    expect_bytes(virtual_path, "vanilla");
    archive_calls = 0;
    glb_config.mod_dir[0] = "overlay-first";
    expect_bytes(virtual_path, "first"); TEST_ASSERT_EQUAL(0, archive_calls);
    overlays[0] = NULL; expect_bytes(virtual_path, "vanilla");
}
static void slash_case_and_duplicate_basename_preserve_full_key(void)
{
    payloads[0] = "correct full path";
    expect_bytes("DATA/GLOBAL/EXCEL/LVLTYPES.TXT", "correct full path");
    TEST_ASSERT_EQUAL_STRING("DATA\\GLOBAL\\EXCEL\\LVLTYPES.TXT", last_path);
    expect_bytes("data/other/lvltypes.txt", "other-path");
}
static void overlong_virtual_path_is_rejected_before_transport(void)
{
    char path[600], *buffer = NULL; long length = 0;
    memset(path, 'a', sizeof path - 1); path[sizeof path - 1] = 0;
    TEST_ASSERT_EQUAL(-1, misc_load_mpq_file(path, &buffer, &length, 0));
    TEST_ASSERT_EQUAL(0, archive_calls); TEST_ASSERT_EQUAL(0, overlay_calls);
    TEST_ASSERT_NULL(buffer); TEST_ASSERT_EQUAL(0, length);
}
static void malformed_overlay_falls_back_once_and_restores_configuration(void)
{
    glb_config.mod_dir[0] = "overlay-first";
    overlays[0] = "Id\n99\n";
    payloads[0] = "Id\tName\n1\tBase game\n";
    TEST_ASSERT_EQUAL(0, txt_ensure_lvltypes());
    TEST_ASSERT_EQUAL(1, archive_calls);
    TEST_ASSERT_EQUAL_STRING("overlay-first", glb_config.mod_dir[0]);
    TEST_ASSERT_EQUAL(1, glb_ds1edit.lvltypes_buff->line_num);
    TEST_ASSERT_EQUAL_STRING("Base game", glb_ds1edit.lvltypes_buff->data +
        glb_ds1edit.lvltypes_buff->col[1].offset);
}
static void malformed_overlay_and_base_return_bounded_failure(void)
{
    glb_config.mod_dir[0] = "overlay-first";
    overlays[0] = "Id\n99\n"; payloads[0] = "Name\nmissing Id\n";
    TEST_ASSERT_EQUAL(-1, txt_ensure_lvltypes());
    TEST_ASSERT_NULL(glb_ds1edit.lvltypes_buff);
    TEST_ASSERT_EQUAL(1, archive_calls);
    TEST_ASSERT_EQUAL_STRING("overlay-first", glb_config.mod_dir[0]);
}
static void valid_overlay_does_not_fall_back_to_base(void)
{
    glb_config.mod_dir[0] = "overlay-first";
    overlays[0] = "Id\tName\n7\tOverlay\n";
    payloads[0] = "Id\tName\n1\tBase\n";
    TEST_ASSERT_EQUAL(0, txt_ensure_lvltypes());
    TEST_ASSERT_EQUAL(0, archive_calls);
    TEST_ASSERT_EQUAL_STRING("Overlay", glb_ds1edit.lvltypes_buff->data +
        glb_ds1edit.lvltypes_buff->col[1].offset);
}
static void required_column_lookup_has_bounded_diagnostic(void)
{
    TEST_ASSERT_EQUAL(1, misc_get_txt_column_num(RQ_LVLTYPE, "nAmE"));
    expect_error = 1;
    if (!setjmp(error_jmp))
    {
        misc_get_txt_column_num(RQ_LVLTYPE, "Missing");
        TEST_FAIL_MESSAGE("missing required column must be diagnosed");
    }
    TEST_ASSERT_NOT_NULL(strstr(error_text, "Missing"));
}
int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(patch_then_expansion_then_data_then_character_order);
    RUN_TEST(closed_archives_are_never_consulted);
    RUN_TEST(overlay_is_explicit_and_not_used_in_vanilla_lane);
    RUN_TEST(slash_case_and_duplicate_basename_preserve_full_key);
    RUN_TEST(overlong_virtual_path_is_rejected_before_transport);
    RUN_TEST(malformed_overlay_falls_back_once_and_restores_configuration);
    RUN_TEST(malformed_overlay_and_base_return_bounded_failure);
    RUN_TEST(valid_overlay_does_not_fall_back_to_base);
    RUN_TEST(required_column_lookup_has_bounded_diagnostic);
    return UNITY_END();
}
