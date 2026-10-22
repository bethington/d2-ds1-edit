#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef WIN32
#include <direct.h>
#define remove_dir _rmdir
#define make_dir(p) _mkdir(p)
#else
#include <unistd.h>
#include <sys/stat.h>
#define remove_dir rmdir
#define make_dir(p) mkdir(p, 0700)
#endif
#include "unity.h"
#include "support/editor_test_state.h"
#include "core/d2install.h"

static char install[256];
static char explicit_patch[] = "explicit patch.mpq";
static char explicit_data[] = "explicit data.mpq";
static const char *names[] = {"Patch_D2.MPQ", "d2exp.mpq", "D2DATA.MPQ", "d2char.mpq"};

static void put_archive(int slot)
{
    char path[512]; FILE *out;
    snprintf(path, sizeof path, "%s/%s", install, names[slot]);
    out = fopen(path, "wb"); TEST_ASSERT_NOT_NULL(out);
    TEST_ASSERT_EQUAL(1, fwrite("x", 1, 1, out));
    TEST_ASSERT_EQUAL(0, fclose(out));
}
void setUp(void)
{
    editor_test_state_init(1, 0, 0);
    snprintf(install, sizeof install, "%sDiablo II test", glb_ds1edit_tmp_dir);
    TEST_ASSERT_EQUAL(0, make_dir(install));
    glb_config.d2_install = install;
}
void tearDown(void)
{
    int i; char path[512];
    for (i = 0; i < MAX_MPQ_FILE; ++i)
    {
        if (glb_config.mpq_file[i] != explicit_patch && glb_config.mpq_file[i] != explicit_data)
            free(glb_config.mpq_file[i]);
        glb_config.mpq_file[i] = NULL;
        snprintf(path, sizeof path, "%s/%s", install, names[i]);
        remove(path); remove_dir(path);
    }
    remove_dir(install);
    editor_test_state_destroy();
}
static void explicit_paths_win_and_auto_paths_keep_slot_order(void)
{
    int i;
    for (i = 0; i < 4; ++i) put_archive(i);
    glb_config.mpq_file[0] = explicit_patch; glb_config.mpq_file[2] = explicit_data;
    TEST_ASSERT_EQUAL(2, d2install_resolve_mpqs());
    TEST_ASSERT_EQUAL_PTR(explicit_patch, glb_config.mpq_file[0]);
    TEST_ASSERT_EQUAL_PTR(explicit_data, glb_config.mpq_file[2]);
    TEST_ASSERT_NOT_NULL(strstr(glb_config.mpq_file[1], "d2exp.mpq"));
    TEST_ASSERT_NOT_NULL(strstr(glb_config.mpq_file[3], "d2char.mpq"));
    TEST_ASSERT_EQUAL(0, d2install_resolve_mpqs());
}
static void missing_install_does_not_invent_archives(void)
{
    char missing[256]; int i;
    snprintf(missing, sizeof missing, "%smissing install", glb_ds1edit_tmp_dir);
    glb_config.d2_install = missing;
    TEST_ASSERT_EQUAL(0, d2install_resolve_mpqs());
    for (i = 0; i < 4; ++i) TEST_ASSERT_NULL(glb_config.mpq_file[i]);
}
static void partial_install_exposes_missing_slots(void)
{
    put_archive(0); put_archive(2);
    TEST_ASSERT_EQUAL(2, d2install_resolve_mpqs());
    TEST_ASSERT_NOT_NULL(glb_config.mpq_file[0]); TEST_ASSERT_NOT_NULL(glb_config.mpq_file[2]);
    TEST_ASSERT_NULL(glb_config.mpq_file[1]); TEST_ASSERT_NULL(glb_config.mpq_file[3]);
}
static void case_spaces_and_trailing_separator_resolve_real_files(void)
{
    char trailing[257]; int i;
    for (i = 0; i < 4; ++i) put_archive(i);
    snprintf(trailing, sizeof trailing, "%s/", install); glb_config.d2_install = trailing;
    TEST_ASSERT_EQUAL(4, d2install_resolve_mpqs());
    for (i = 0; i < 4; ++i)
    {
        FILE *in = fopen(glb_config.mpq_file[i], "rb");
        TEST_ASSERT_NOT_NULL(in); TEST_ASSERT_EQUAL('x', fgetc(in)); fclose(in);
    }
}
static void archive_named_directory_is_not_an_install_resource(void)
{
    char path[512];
    snprintf(path, sizeof path, "%s/%s", install, names[0]);
    TEST_ASSERT_EQUAL(0, make_dir(path));
    TEST_ASSERT_EQUAL(0, d2install_resolve_mpqs());
    TEST_ASSERT_NULL(glb_config.mpq_file[0]);
}
static void detection_invalid_output_is_bounded(void)
{
    char guard[2] = {'a', 'b'};
    TEST_ASSERT_EQUAL(0, d2install_detect(NULL, 512));
    TEST_ASSERT_EQUAL(0, d2install_detect(guard, 1));
    TEST_ASSERT_EQUAL('a', guard[0]); TEST_ASSERT_EQUAL('b', guard[1]);
}
int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(explicit_paths_win_and_auto_paths_keep_slot_order);
    RUN_TEST(missing_install_does_not_invent_archives);
    RUN_TEST(partial_install_exposes_missing_slots);
    RUN_TEST(case_spaces_and_trailing_separator_resolve_real_files);
    RUN_TEST(archive_named_directory_is_not_an_install_resource);
    RUN_TEST(detection_invalid_output_is_bounded);
    return UNITY_END();
}
