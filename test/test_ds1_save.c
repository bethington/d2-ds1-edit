#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include "unity.h"
#include "support/editor_test_state.h"
#include "core/ds1.h"
#include "core/project.h"
#include "core/ds1_save_io.h"

enum { NONE, OPEN, WRITE, BYTE, CLOSE, BACKUP, PUBLISH, PUBLISH_AND_ROLLBACK };
static int fault, rename_calls, writes, byte_writes;
static int opens, closes, removals;
static int write_at, byte_at, collide;
static char collision_path[512];
static char target[256], base[256], error[1024];
static const char original[] = "original map remains recoverable";

FILE *test_save_open(const char *path, const char *mode)
{
    ++opens;
    if (collide)
    {
        FILE *existing;
        collide = 0;
        TEST_ASSERT_NOT_NULL(strchr(mode, 'x'));
        snprintf(collision_path, sizeof collision_path, "%s", path);
        existing = fopen(path, "wb"); TEST_ASSERT_NOT_NULL(existing);
        fwrite("occupied", 1, 8, existing); fclose(existing);
        errno = EEXIST; return NULL;
    }
    if (fault == OPEN) { errno = EACCES; return NULL; }
    return fopen(path, mode);
}
size_t test_save_write(const void *data, size_t size, size_t count, FILE *out)
{
    ++writes;
    if (fault == WRITE && (!write_at || writes == write_at))
    {
        /* Put a partial value on disk, so existence/nonempty checks cannot pass. */
        if (size > 1) fwrite(data, 1, size - 1, out);
        errno = ENOSPC; return 0;
    }
    return fwrite(data, size, count, out);
}
int test_save_byte(int value, FILE *out)
{
    ++byte_writes;
    if (fault == BYTE && (!byte_at || byte_writes == byte_at)) { errno = ENOSPC; return EOF; }
    return fputc(value, out);
}
int test_save_close(FILE *out)
{
    ++closes;
    int result = fclose(out); /* even the failing close owns and closes its handle */
    if (fault == CLOSE) { errno = ENOSPC; return EOF; }
    return result;
}
int test_save_rename(const char *from, const char *to)
{
    ++rename_calls;
    if ((fault == BACKUP && rename_calls == 1) ||
        ((fault == PUBLISH || fault == PUBLISH_AND_ROLLBACK) && rename_calls == 2) ||
        (fault == PUBLISH_AND_ROLLBACK && rename_calls == 3))
    { errno = EACCES; return -1; }
    return rename(from, to);
}
int test_save_remove(const char *path) { ++removals; return remove(path); }

static int save(int temporary)
{
    DS1_SAVE_IO io = {test_save_open, test_save_write, test_save_byte,
                      test_save_close, test_save_rename, test_save_remove};
    return ds1_save_with_io(0, temporary, &io, error, sizeof error);
}
static void put_file(const char *path, const char *bytes)
{
    FILE *out = fopen(path, "wb");
    TEST_ASSERT_NOT_NULL(out);
    TEST_ASSERT_EQUAL(strlen(bytes), fwrite(bytes, 1, strlen(bytes), out));
    TEST_ASSERT_EQUAL(0, fclose(out));
}
static int has_bytes(const char *path, const char *expected)
{
    char bytes[256];
    FILE *in = fopen(path, "rb");
    size_t count;
    if (!in) return 0;
    count = fread(bytes, 1, sizeof bytes, in); fclose(in);
    return count == strlen(expected) && memcmp(bytes, expected, count) == 0;
}
static void backup_path(char *out, int number)
{ snprintf(out, 256, "%s-%03d.ds1", base, number); }

void setUp(void)
{
    int i;
    editor_test_state_init(2, 3, 2);
    snprintf(base, sizeof base, "%smap with spaces", glb_ds1edit_tmp_dir);
    snprintf(target, sizeof target, "%s.ds1", base);
    snprintf(glb_ds1[0].name, sizeof glb_ds1[0].name, "%s", target);
    glb_ds1[0].save_count = 41;
    for (i = 0; i < glb_ds1[0].wall_len; ++i)
    {
        glb_ds1[0].wall_buff[i].prop1 = 1;
        glb_ds1[0].wall_buff[i].prop2 = (UBYTE)(10 + i);
        glb_ds1[0].wall_buff[i].orientation = (UBYTE)(i % 20);
    }
    fault = NONE; rename_calls = writes = byte_writes = write_at = byte_at = collide = 0;
    opens = closes = removals = 0;
    error[0] = collision_path[0] = 0;
}
void tearDown(void)
{
    char path[256]; int i;
    remove(target);
    if (collision_path[0]) remove(collision_path);
    for (i = 0; i < 5; ++i) { backup_path(path, i); remove(path); }
    snprintf(path, sizeof path, "%s.tmp", base); remove(path);
    editor_test_state_destroy();
}
static void failure_then_recovery(int which)
{
    char backup[256];
    put_file(target, original);
    fault = which;
    TEST_ASSERT_EQUAL_MESSAGE(0, save(0), "failed I/O must not report success");
    TEST_ASSERT_NOT_EQUAL(0, error[0]);
    TEST_ASSERT_EQUAL_STRING(target, glb_ds1[0].name);
    TEST_ASSERT_EQUAL_UINT32(41, glb_ds1[0].save_count);
    TEST_ASSERT_TRUE_MESSAGE(has_bytes(target, original), "failure must restore original destination");
    fault = NONE; rename_calls = 0;
    TEST_ASSERT_EQUAL_MESSAGE(1, save(0), error);
    backup_path(backup, 0);
    TEST_ASSERT_TRUE(has_bytes(backup, original));
    TEST_ASSERT_TRUE(writes > 0 && byte_writes > 0);
}
static void short_write(void) { failure_then_recovery(WRITE); }
static void failed_byte(void) { failure_then_recovery(BYTE); }
static void failed_close(void) { failure_then_recovery(CLOSE); }
static void denied_open(void) { failure_then_recovery(OPEN); }
static void failed_backup(void) { failure_then_recovery(BACKUP); }
static void failed_publish(void) { failure_then_recovery(PUBLISH); }
static void rollback_failure_names_recoverable_backup(void)
{
    char backup[256];
    put_file(target, original); fault = PUBLISH_AND_ROLLBACK;
    TEST_ASSERT_EQUAL(0, save(0));
    backup_path(backup, 0);
    TEST_ASSERT_TRUE(has_bytes(backup, original));
    TEST_ASSERT_NOT_NULL(strstr(error, backup));
    TEST_ASSERT_EQUAL_STRING(target, glb_ds1[0].name);
    TEST_ASSERT_EQUAL_UINT32(41, glb_ds1[0].save_count);
}
static void fresh_and_second_save_skip_existing_backup(void)
{
    char first[256], second[256];
    FILE *in;
    TEST_ASSERT_EQUAL_MESSAGE(1, save(0), error);
    backup_path(first, 0); put_file(first, "reserved backup");
    TEST_ASSERT_EQUAL_MESSAGE(1, save(0), error);
    TEST_ASSERT_TRUE(has_bytes(first, "reserved backup"));
    backup_path(second, 1);
    in = fopen(second, "rb");
    TEST_ASSERT_NOT_NULL_MESSAGE(in, "second backup required");
    fclose(in);
    /* Reload the actual writer output with the real reader. */
    free(glb_ds1[1].obj); free(glb_ds1[1].obj_undo); free(glb_ds1[1].drawing_order);
    glb_ds1[1].obj = glb_ds1[1].obj_undo = NULL; glb_ds1[1].drawing_order = NULL;
    ds1_free(1);
    TEST_ASSERT_EQUAL(0, ds1_read(target, 1, 0, 0));
    TEST_ASSERT_EQUAL(18, glb_ds1[1].version);
    TEST_ASSERT_EQUAL(3, glb_ds1[1].width);
    TEST_ASSERT_EQUAL(2, glb_ds1[1].height);
    TEST_ASSERT_EQUAL(4, glb_ds1[1].wall_num);
    TEST_ASSERT_EQUAL_UINT8(33, glb_ds1[1].wall_buff[23].prop2);
}
static void temporary_failure_preserves_previous_temporary(void)
{
    char tmp[256];
    snprintf(tmp, sizeof tmp, "%s.tmp", base);
    put_file(target, original); put_file(tmp, "previous autosave");
    fault = WRITE;
    TEST_ASSERT_EQUAL(0, save(1));
    TEST_ASSERT_TRUE(has_bytes(tmp, "previous autosave"));
    TEST_ASSERT_TRUE(has_bytes(target, original));
    fault = NONE; rename_calls = 0;
    TEST_ASSERT_EQUAL_MESSAGE(1, save(1), error);
    TEST_ASSERT_TRUE(has_bytes(target, original));
    TEST_ASSERT_EQUAL_STRING(target, glb_ds1[0].name);
}
static void project_parent_failure_preserves_name_and_source(void)
{
    char source[256], blocked[256];
    snprintf(source, sizeof source, "%stiles/map.ds1", glb_ds1edit_tmp_dir);
    TEST_ASSERT_EQUAL(1, project_ensure_parent_dirs(source));
    put_file(source, original);
    snprintf(glb_ds1[0].name, sizeof glb_ds1[0].name, "%s", source);
    snprintf(blocked, sizeof blocked, "%sblocked-project", glb_ds1edit_tmp_dir);
    put_file(blocked, "a file cannot be a parent directory");
    glb_project.is_open = 1;
    snprintf(glb_project.path, sizeof glb_project.path, "%s", blocked);
    {
        char destination[256];
        TEST_ASSERT_EQUAL(1, project_redirect_ds1_save_path(source, destination, sizeof destination));
        TEST_ASSERT_EQUAL_MESSAGE(0, project_ensure_parent_dirs(destination), "parent creation must report failure");
    }
    TEST_ASSERT_EQUAL(0, save(0));
    TEST_ASSERT_EQUAL_STRING(source, glb_ds1[0].name);
    TEST_ASSERT_TRUE(has_bytes(source, original));
    TEST_ASSERT_EQUAL_UINT32(41, glb_ds1[0].save_count);
    remove(source); remove(blocked);
}
static void project_copy_commits_name_only_after_success(void)
{
    char source[256], redirected[256];
    snprintf(source, sizeof source, "%stiles/original.ds1", glb_ds1edit_tmp_dir);
    TEST_ASSERT_EQUAL(1, project_ensure_parent_dirs(source)); put_file(source, original);
    snprintf(glb_ds1[0].name, sizeof glb_ds1[0].name, "%s", source);
    glb_project.is_open = 1;
    snprintf(glb_project.path, sizeof glb_project.path, "%sproject", glb_ds1edit_tmp_dir);
    TEST_ASSERT_EQUAL(1, project_redirect_ds1_save_path(source, redirected, sizeof redirected));
    fault = CLOSE;
    TEST_ASSERT_EQUAL(0, save(0));
    TEST_ASSERT_EQUAL_STRING(source, glb_ds1[0].name);
    TEST_ASSERT_TRUE(has_bytes(source, original));
    fault = NONE;
    TEST_ASSERT_EQUAL_MESSAGE(1, save(0), error);
    TEST_ASSERT_EQUAL_STRING(redirected, glb_ds1[0].name);
    TEST_ASSERT_TRUE(has_bytes(source, original));
    remove(source); remove(redirected);
}
static void workspace_counter_commits_after_publication(void)
{
    int faults[] = {WRITE, BYTE, CLOSE, OPEN, BACKUP, PUBLISH};
    unsigned i;
    glb_config.workspace_enable = 1;
    editor_test_workspace_coords = 1;
    put_file(target, original);
    for (i = 0; i < sizeof faults / sizeof faults[0]; ++i)
    {
        fault = faults[i]; rename_calls = 0;
        TEST_ASSERT_EQUAL(0, save(0));
        TEST_ASSERT_EQUAL_UINT32(41, glb_ds1[0].save_count);
        TEST_ASSERT_TRUE(has_bytes(target, original));
    }
    fault = NONE; rename_calls = 0;
    TEST_ASSERT_EQUAL_MESSAGE(1, save(0), error);
    TEST_ASSERT_EQUAL_UINT32(42, glb_ds1[0].save_count);
    free(glb_ds1[1].obj); free(glb_ds1[1].obj_undo); free(glb_ds1[1].drawing_order);
    glb_ds1[1].obj = glb_ds1[1].obj_undo = NULL; glb_ds1[1].drawing_order = NULL;
    ds1_free(1);
    TEST_ASSERT_EQUAL(0, ds1_read(target, 1, 0, 0));
    TEST_ASSERT_EQUAL_UINT32(42, glb_ds1[1].save_count);
}
static void late_serialization_failures_preserve_original(void)
{
    int total_writes, total_bytes;
    TEST_ASSERT_EQUAL_MESSAGE(1, save(0), error);
    total_writes = writes; total_bytes = byte_writes;
    TEST_ASSERT_TRUE(total_writes > 5 && total_bytes > 10);
    put_file(target, original);
    writes = byte_writes = rename_calls = 0;
    fault = WRITE; write_at = total_writes;
    TEST_ASSERT_EQUAL(0, save(0));
    TEST_ASSERT_EQUAL(total_writes, writes);
    TEST_ASSERT_TRUE(has_bytes(target, original));
    writes = byte_writes = rename_calls = 0;
    fault = BYTE; byte_at = total_bytes;
    TEST_ASSERT_EQUAL(0, save(0));
    TEST_ASSERT_EQUAL(total_bytes, byte_writes);
    TEST_ASSERT_TRUE(has_bytes(target, original));
}
static void occupied_stage_is_not_truncated_or_removed(void)
{
    collide = 1;
    TEST_ASSERT_EQUAL_MESSAGE(1, save(0), error);
    TEST_ASSERT_TRUE(has_bytes(collision_path, "occupied"));
}
static void legacy_manual_and_temporary_saves_are_rejected_before_io(void)
{
    int version, temporary;
    char tmp[256];
    snprintf(tmp, sizeof tmp, "%s.tmp", base);
    put_file(target, original); put_file(tmp, "previous autosave");
    glb_config.workspace_enable = 1;
    editor_test_workspace_coords = 1;
    glb_ds1[0].tag_type = 0;
    glb_ds1[0].tag_buff[0].num = 0x34560000;
    for (version = 2; version <= 3; ++version)
    {
        glb_ds1[0].version = version;
        for (temporary = 0; temporary <= 1; ++temporary)
        {
            TEST_ASSERT_EQUAL_MESSAGE(0, save(temporary), "unverified legacy conversion must not report success");
            TEST_ASSERT_NOT_NULL(strstr(error, "tag-layer conversion"));
            TEST_ASSERT_EQUAL(0, opens); TEST_ASSERT_EQUAL(0, writes);
            TEST_ASSERT_EQUAL(0, byte_writes); TEST_ASSERT_EQUAL(0, closes);
            TEST_ASSERT_EQUAL(0, rename_calls); TEST_ASSERT_EQUAL(0, removals);
            TEST_ASSERT_TRUE(has_bytes(target, original));
            TEST_ASSERT_TRUE(has_bytes(tmp, "previous autosave"));
            TEST_ASSERT_EQUAL_STRING(target, glb_ds1[0].name);
            TEST_ASSERT_EQUAL_UINT32(41, glb_ds1[0].save_count);
            TEST_ASSERT_EQUAL_UINT32(0x34560000, glb_ds1[0].tag_buff[0].num);
        }
    }
}
static void legacy_copy_on_save_does_not_create_project_tree(void)
{
    char source[256];
    snprintf(source, sizeof source, "%stiles/legacy.ds1", glb_ds1edit_tmp_dir);
    TEST_ASSERT_EQUAL(1, project_ensure_parent_dirs(source)); put_file(source, original);
    snprintf(glb_ds1[0].name, sizeof glb_ds1[0].name, "%s", source);
    glb_project.is_open = 1;
    snprintf(glb_project.path, sizeof glb_project.path, "%slegacy project", glb_ds1edit_tmp_dir);
    glb_ds1[0].version = 3;
    TEST_ASSERT_EQUAL(0, save(0));
    TEST_ASSERT_FALSE(al_filename_exists(glb_project.path));
    TEST_ASSERT_EQUAL_STRING(source, glb_ds1[0].name);
    TEST_ASSERT_EQUAL_UINT32(41, glb_ds1[0].save_count);
    TEST_ASSERT_EQUAL(0, opens); TEST_ASSERT_EQUAL(0, rename_calls);
    TEST_ASSERT_TRUE(has_bytes(source, original));
    remove(source);
}
static void project_path_overflow_is_rejected_before_io(void)
{
    char source[256];
    snprintf(source, sizeof source, "%stiles/original.ds1", glb_ds1edit_tmp_dir);
    TEST_ASSERT_EQUAL(1, project_ensure_parent_dirs(source)); put_file(source, original);
    strcpy(glb_ds1[0].name, source);
    glb_project.is_open = 1;
    memset(glb_project.path, 'p', sizeof glb_project.path - 1);
    glb_project.path[sizeof glb_project.path - 1] = 0;
    TEST_ASSERT_EQUAL(0, save(0));
    TEST_ASSERT_NOT_NULL(strstr(error, "path"));
    TEST_ASSERT_EQUAL(0, opens); TEST_ASSERT_EQUAL(0, rename_calls);
    TEST_ASSERT_EQUAL_STRING(source, glb_ds1[0].name);
    TEST_ASSERT_TRUE(has_bytes(source, original));
    remove(source);
}
static void project_sibling_copy_does_not_overwrite_source(void)
{
    char source[256], redirected[256];
    snprintf(glb_project.path, sizeof glb_project.path, "%smod space", glb_ds1edit_tmp_dir);
    glb_project.is_open = 1;
    snprintf(source, sizeof source, "%smod space-other/tiles/ACT2/same.ds1", glb_ds1edit_tmp_dir);
    TEST_ASSERT_EQUAL(1, project_ensure_parent_dirs(source)); put_file(source, original);
    strcpy(glb_ds1[0].name, source);
    TEST_ASSERT_EQUAL(1, project_redirect_ds1_save_path(source, redirected, sizeof redirected));
    TEST_ASSERT_EQUAL_MESSAGE(1, save(0), error);
    TEST_ASSERT_TRUE(has_bytes(source, original));
    TEST_ASSERT_EQUAL_STRING(redirected, glb_ds1[0].name);
    TEST_ASSERT_TRUE(al_filename_exists(redirected));
    remove(source); remove(redirected);
}
int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(short_write); RUN_TEST(failed_byte); RUN_TEST(failed_close);
    RUN_TEST(denied_open); RUN_TEST(failed_backup); RUN_TEST(failed_publish);
    RUN_TEST(rollback_failure_names_recoverable_backup);
    RUN_TEST(fresh_and_second_save_skip_existing_backup);
    RUN_TEST(temporary_failure_preserves_previous_temporary);
    RUN_TEST(project_parent_failure_preserves_name_and_source);
    RUN_TEST(project_copy_commits_name_only_after_success);
    RUN_TEST(workspace_counter_commits_after_publication);
    RUN_TEST(late_serialization_failures_preserve_original);
    RUN_TEST(occupied_stage_is_not_truncated_or_removed);
    RUN_TEST(legacy_manual_and_temporary_saves_are_rejected_before_io);
    RUN_TEST(legacy_copy_on_save_does_not_create_project_tree);
    RUN_TEST(project_path_overflow_is_rejected_before_io);
    RUN_TEST(project_sibling_copy_does_not_overwrite_source);
    return UNITY_END();
}
