#include <limits.h>
#include <stdint.h>
#include <string.h>
#include "unity/unity.h"
#include "support/editor_test_state.h"
#include "core/ds1.h"

void setUp(void) { editor_test_state_init(1, 0, 0); }
void tearDown(void) { editor_test_state_destroy(); }

static void load_case(const char *name)
{
    char path[256];
    snprintf(path, sizeof path, "%s/%s.ds1", DS1_FIXTURE_DIR, name);
    TEST_ASSERT_EQUAL_INT(0, ds1_read(path, 0, 0, 0));
}

void test_supported_version_matrix_uses_real_parser(void)
{
    int versions[] = {2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18};
    unsigned v;
    for (v = 0; v < sizeof versions / sizeof versions[0]; ++v)
    {
        int cell, layer, version = versions[v];
        char name[20];
        DS1_S *m;
        editor_test_state_init(1, 0, 0);
        snprintf(name, sizeof name, "v%02d", version);
        load_case(name);
        m = &glb_ds1[0];
        TEST_ASSERT_EQUAL_INT(version, m->version);
        TEST_ASSERT_EQUAL_INT(3, m->width); TEST_ASSERT_EQUAL_INT(2, m->height);
        TEST_ASSERT_EQUAL_INT(version >= 8 ? 3 : 1, m->act);
        TEST_ASSERT_EQUAL_INT(version < 4 ? 1 : 2, m->wall_num);
        TEST_ASSERT_EQUAL_INT(version >= 16 ? 2 : 1, m->floor_num);
        for (cell = 0; cell < 6; ++cell)
        {
            for (layer = 0; layer < m->wall_num; ++layer)
            {
                CELL_W_S *c = &m->wall_buff[cell * m->wall_num + layer];
                TEST_ASSERT_EQUAL_UINT8(1, c->prop1);
                TEST_ASSERT_EQUAL_UINT8(10 + layer * 17 + cell, c->prop2);
                TEST_ASSERT_EQUAL_UINT8(32 + layer, c->prop3);
                TEST_ASSERT_EQUAL_UINT8(64 + cell, c->prop4);
            }
            for (layer = 0; layer < m->floor_num; ++layer)
                TEST_ASSERT_EQUAL_UINT8(50 + layer * 17 + cell, m->floor_buff[cell * m->floor_num + layer].prop2);
            TEST_ASSERT_EQUAL_UINT8(90 + cell, m->shadow_buff[cell].prop2);
        }
        TEST_ASSERT_EQUAL_INT(1, m->obj_num);
        TEST_ASSERT_EQUAL_INT(23, m->obj[0].id);
        TEST_ASSERT_EQUAL_INT(4, m->obj[0].x); TEST_ASSERT_EQUAL_INT(5, m->obj[0].y);
        TEST_ASSERT_EQUAL_UINT32(version > 5 ? 0x12345678 : 0, m->obj[0].ds1_flags);
        if (version >= 14)
        {
            TEST_ASSERT_EQUAL_INT(2, m->obj[0].path_num);
            TEST_ASSERT_EQUAL_INT(6, m->obj[0].path[0].x);
            TEST_ASSERT_EQUAL_INT(version >= 15 ? 7 : 1, m->obj[0].path[0].action);
        }
    }
}

void test_zero_objects_and_named_short_group_tail(void)
{
    load_case("v18-empty");
    TEST_ASSERT_EQUAL_INT(0, glb_ds1[0].obj_num);
    editor_test_state_init(1, 0, 0);
    load_case("v12-short-group-tail");
    TEST_ASSERT_EQUAL_INT(1, glb_ds1[0].group_num);
    TEST_ASSERT_EQUAL_UINT32(1, glb_ds1[0].group[0].tile_x);
    TEST_ASSERT_EQUAL_UINT32(0, glb_ds1[0].group[0].tile_y);
    TEST_ASSERT_EQUAL_UINT32(0, glb_ds1[0].group[0].width);
    TEST_ASSERT_EQUAL_UINT32(0, glb_ds1[0].group[0].height);
}

static void put_word(unsigned char *data, int offset, uint32_t word)
{
    int b;
    for (b = 0; b < 4; ++b) data[offset+b] = (unsigned char)(word >> (8*b));
}

static void invalid_image(unsigned char *data, long reported, const char *reason, int resized_height)
{
    editor_test_set_image(data, 1024, reported);
    editor_test_expect_error = 1;
    if (setjmp(editor_test_error_jmp) == 0)
    {
        ds1_read("logical-input.ds1", 0, resized_height ? 1 : 0, resized_height);
        TEST_FAIL_MESSAGE("real parser accepted an out-of-range or invalid image");
    }
    else TEST_ASSERT_NOT_NULL(strstr(editor_test_last_error, reason));
    editor_test_expect_error = 0;
}

void test_short_header_is_rejected(void)
{
    unsigned char data[1024] = {0}; put_word(data, 0, 3);
    invalid_image(data, 4, "header", 0);
}
void test_unsupported_version_is_rejected(void)
{
    unsigned char data[1024] = {0}; put_word(data, 0, 19);
    invalid_image(data, 64, "version", 0);
}
void test_invalid_dimensions_are_rejected(void)
{
    unsigned char data[1024] = {0}; put_word(data, 0, 3); put_word(data, 4, UINT32_MAX);
    invalid_image(data, 40, "dimensions", 0);
}
void test_negative_filename_count_is_rejected(void)
{
    unsigned char data[1024] = {0}; put_word(data, 0, 3); put_word(data, 12, UINT32_MAX);
    invalid_image(data, 40, "filename", 0);
}
void test_unterminated_filename_is_rejected_within_reported_length(void)
{
    unsigned char data[1024] = {0}; put_word(data, 0, 3); put_word(data, 12, 1);
    memset(data + 16, 'A', 185);
    invalid_image(data, 32, "filename", 0);
}
void test_excess_wall_layers_are_rejected(void)
{
    unsigned char data[1024] = {0}; put_word(data, 0, 18); put_word(data, 24, 5); put_word(data, 28, 1);
    /* Extra destination height contains the old parser's misclassified fifth
     * wall stream, allowing a deterministic RED assertion without heap damage. */
    invalid_image(data, 84, "layer", 2);
}
void test_short_tile_stream_is_rejected(void)
{
    unsigned char data[1024] = {0}; put_word(data, 0, 3);
    invalid_image(data, 35, "tile", 0);
}
void test_object_count_is_checked_before_growth(void)
{
    unsigned char data[1024] = {0}; put_word(data, 0, 18); put_word(data, 24, 1); put_word(data, 28, 1);
    put_word(data, 48, INT32_MAX);
    invalid_image(data, 52, "objects", 0);
    TEST_ASSERT_EQUAL_INT(0, editor_test_grow_calls);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_supported_version_matrix_uses_real_parser);
    RUN_TEST(test_zero_objects_and_named_short_group_tail);
    RUN_TEST(test_short_header_is_rejected);
    RUN_TEST(test_unsupported_version_is_rejected);
    RUN_TEST(test_invalid_dimensions_are_rejected);
    RUN_TEST(test_negative_filename_count_is_rejected);
    RUN_TEST(test_unterminated_filename_is_rejected_within_reported_length);
    RUN_TEST(test_excess_wall_layers_are_rejected);
    RUN_TEST(test_short_tile_stream_is_rejected);
    RUN_TEST(test_object_count_is_checked_before_growth);
    return UNITY_END();
}
