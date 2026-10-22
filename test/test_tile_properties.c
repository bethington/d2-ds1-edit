/* Real tile association and legacy reader, with authored block tables. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "unity.h"
#include "support/editor_test_state.h"
#include "core/ds1.h"

void setUp(void)
{
    editor_test_state_init(1, 0, 0);
    glb_ds1[0].block_table = calloc(3, sizeof(BLOCK_TABLE_S));
    TEST_ASSERT_NOT_NULL(glb_ds1[0].block_table);
    glb_ds1[0].bt_num = 3;
}
void tearDown(void) { editor_test_state_destroy(); }

static void table_for(long main, long sub, int orientation)
{
    BLOCK_TABLE_S *table = glb_ds1[0].block_table;
    int i;
    for (i = 0; i < 3; ++i)
    {
        memset(&table[i], 0, sizeof table[i]);
        table[i].orientation = orientation;
        table[i].main_index = main;
        table[i].sub_index = sub;
        table[i].used_by_editor = 1;
    }
    table[0].main_index += 64; /* control: a seven-bit main index is wrong */
    table[1].used_by_editor = 0;
}
static void check_key(unsigned main, unsigned sub, unsigned presence, unsigned low, unsigned upper)
{
    CELL_W_S wall = {0}, wall_expected;
    CELL_F_S floor = {0}, floor_expected;
    CELL_S_S shadow = {0}, shadow_expected;
    wall.prop1 = floor.prop1 = shadow.prop1 = (UBYTE)presence;
    wall.prop2 = floor.prop2 = shadow.prop2 = (UBYTE)sub;
    wall.prop3 = floor.prop3 = shadow.prop3 = (UBYTE)(((main & 15) << 4) | low);
    wall.prop4 = floor.prop4 = shadow.prop4 = (UBYTE)((main >> 4) | upper);
    wall.flags = floor.flags = shadow.flags = 0xa5;
    wall.orientation = 7;
    wall_expected = wall; floor_expected = floor; shadow_expected = shadow;
    wall_expected.bt_idx = floor_expected.bt_idx = shadow_expected.bt_idx = 2;
    table_for(main, sub, 7); wprop_2_block(0, &wall);
    TEST_ASSERT_EQUAL_MEMORY(&wall_expected, &wall, sizeof wall);
    table_for(main, sub, 0); fprop_2_block(0, &floor);
    TEST_ASSERT_EQUAL_MEMORY(&floor_expected, &floor, sizeof floor);
    table_for(main, sub, 13); sprop_2_block(0, &shadow);
    TEST_ASSERT_EQUAL_MEMORY(&shadow_expected, &shadow, sizeof shadow);
}
static void every_six_bit_main_and_eight_bit_sub_key_preserves_flags(void)
{
    unsigned main, sub, bit;
    for (main = 0; main < 64; ++main)
        for (sub = 0; sub < 256; ++sub)
        {
            check_key(main, sub, 1, 0, 0);
            for (bit = 0; bit < 8; ++bit) check_key(main, sub, 1u << bit, 0, 0);
            for (bit = 0; bit < 4; ++bit) check_key(main, sub, 1, 1u << bit, 0);
            for (bit = 2; bit < 8; ++bit) check_key(main, sub, 1, 0, 1u << bit);
        }
}
static void empty_missing_and_disabled_associations_are_distinct(void)
{
    CELL_W_S wall = {0}; CELL_F_S floor = {0}; CELL_S_S shadow = {0};
    wall.bt_idx = floor.bt_idx = shadow.bt_idx = 99;
    wprop_2_block(0, &wall); fprop_2_block(0, &floor); sprop_2_block(0, &shadow);
    TEST_ASSERT_EQUAL(0, wall.bt_idx); TEST_ASSERT_EQUAL(0, floor.bt_idx); TEST_ASSERT_EQUAL(0, shadow.bt_idx);
    wall.prop1 = floor.prop1 = shadow.prop1 = 1;
    glb_ds1[0].bt_num = 0;
    wprop_2_block(0, &wall); fprop_2_block(0, &floor); sprop_2_block(0, &shadow);
    TEST_ASSERT_EQUAL(-1, wall.bt_idx); TEST_ASSERT_EQUAL(-1, floor.bt_idx); TEST_ASSERT_EQUAL(-1, shadow.bt_idx);
}
static void roof_orientation_fallback_keeps_exact_then_same_sub_then_zero_priority(void)
{
    CELL_W_S wall = {0}; BLOCK_TABLE_S *table = glb_ds1[0].block_table;
    int orientation;
    for (orientation = 18; orientation <= 19; ++orientation)
    {
        table_for(3, 9, orientation);
        wall.prop1 = 1; wall.prop2 = 9; wall.prop3 = 0x30; wall.orientation = (UBYTE)orientation;
        table[0].main_index = 3; table[0].orientation = 37 - orientation;
        table[1] = table[0]; table[1].sub_index = 0;
        wprop_2_block(0, &wall); TEST_ASSERT_EQUAL(2, wall.bt_idx);
        table[2].used_by_editor = 0;
        wprop_2_block(0, &wall); TEST_ASSERT_EQUAL(0, wall.bt_idx);
        table[0].used_by_editor = 0;
        wprop_2_block(0, &wall); TEST_ASSERT_EQUAL(1, wall.bt_idx);
        table[1].used_by_editor = 0;
        wprop_2_block(0, &wall); TEST_ASSERT_EQUAL(-1, wall.bt_idx);
    }
}
static void all_25_legacy_orientations_go_through_the_actual_reader(void)
{
    static const UBYTE expected[] = {0,1,2,1,2,3,3,5,5,6,6,7,7,8,9,10,11,12,13,14,15,16,17,18,20};
    UBYTE data[12 + 5 * 25 * 4 + 4] = {0};
    unsigned i;
    editor_test_state_init(1, 0, 0);
    data[0] = 2; data[4] = 24; /* v2, width25, height1, no filenames/objects */
    for (i = 0; i < 25; ++i)
    {
        data[12 + i * 4] = 1;
        data[12 + 25 * 4 + i * 4] = 1;
        data[12 + 50 * 4 + i * 4] = (UBYTE)i;
    }
    editor_test_set_image(data, sizeof data, sizeof data);
    editor_test_expect_error = 1;
    if (setjmp(editor_test_error_jmp)) TEST_FAIL_MESSAGE(editor_test_last_error);
    TEST_ASSERT_EQUAL(0, ds1_read("logical-input.ds1", 0, 0, 0));
    editor_test_expect_error = 0;
    TEST_ASSERT_EQUAL(25, glb_ds1[0].wall_len);
    for (i = 0; i < 25; ++i) TEST_ASSERT_EQUAL(expected[i], glb_ds1[0].wall_buff[i].orientation);
}
int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(every_six_bit_main_and_eight_bit_sub_key_preserves_flags);
    RUN_TEST(empty_missing_and_disabled_associations_are_distinct);
    RUN_TEST(roof_orientation_fallback_keeps_exact_then_same_sub_then_zero_priority);
    RUN_TEST(all_25_legacy_orientations_go_through_the_actual_reader);
    return UNITY_END();
}
