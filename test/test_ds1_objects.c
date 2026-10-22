#include <stdint.h>
#include <string.h>
#include "unity.h"
#include "support/editor_test_state.h"
#include "core/ds1.h"
#include "misc.h"

void setUp(void) { editor_test_state_init(1, 1, 1); }
void tearDown(void) { editor_test_state_destroy(); }

static void growth_preserves_objects_undo_order_and_zeroes_new_slots(void)
{
    OBJ_S object, backup, zero = {0};
    DS1_S *map = &glb_ds1[0];
    map->obj[99].id = 57; map->obj[99].ds1_flags = 0x81234567;
    map->obj[99].path_num = 1; map->obj[99].path[0].action = 73;
    map->obj_undo[99].id = 42; map->drawing_order[99] = 87;
    object = map->obj[99]; backup = map->obj_undo[99];
    TEST_ASSERT_EQUAL(0, misc_increase_ds1_objects_max(0, 1));
    TEST_ASSERT_EQUAL(150, map->current_obj_max);
    TEST_ASSERT_EQUAL_MEMORY(&object, &map->obj[99], sizeof object);
    TEST_ASSERT_EQUAL_MEMORY(&backup, &map->obj_undo[99], sizeof backup);
    TEST_ASSERT_EQUAL(87, map->drawing_order[99]);
    TEST_ASSERT_EQUAL_MEMORY(&zero, &map->obj[149], sizeof zero);
    TEST_ASSERT_EQUAL_MEMORY(&zero, &map->obj_undo[149], sizeof zero);
    TEST_ASSERT_EQUAL(0, map->drawing_order[149]);
    TEST_ASSERT_EQUAL(0, misc_increase_ds1_objects_max(0, 50));
    TEST_ASSERT_EQUAL(250, map->current_obj_max);
    TEST_ASSERT_EQUAL_MEMORY(&object, &map->obj[99], sizeof object);
}
static void negative_growth_retains_existing_no_op_behavior(void)
{
    OBJ_S *before = glb_ds1[0].obj;
    TEST_ASSERT_EQUAL(0, misc_increase_ds1_objects_max(0, -1));
    TEST_ASSERT_EQUAL_PTR(before, glb_ds1[0].obj);
    TEST_ASSERT_EQUAL(100, glb_ds1[0].current_obj_max);
}
static void word(unsigned char *data, int *offset, uint32_t value)
{
    int b;
    for (b = 0; b < 4; ++b) data[(*offset)++] = (unsigned char)(value >> (8 * b));
}
static void real_reader_can_load_more_than_initial_object_capacity(void)
{
    unsigned char data[4096] = {0};
    int offset = 0, i;
    editor_test_state_init(1, 0, 0);
    word(data, &offset, 18); word(data, &offset, 0); word(data, &offset, 0);
    word(data, &offset, 0); word(data, &offset, 0); word(data, &offset, 0);
    word(data, &offset, 1); word(data, &offset, 1);
    for (i = 0; i < 4; ++i) word(data, &offset, 0); /* wall/orientation/floor/shadow */
    word(data, &offset, 101);
    for (i = 0; i < 101; ++i)
    {
        word(data, &offset, 1); word(data, &offset, 23);
        word(data, &offset, 0); word(data, &offset, 0); word(data, &offset, 0x80000000u + i);
    }
    word(data, &offset, 0); /* no NPC paths */
    editor_test_set_image(data, sizeof data, offset);
    editor_test_expect_error = 1;
    if (setjmp(editor_test_error_jmp)) TEST_FAIL_MESSAGE(editor_test_last_error);
    TEST_ASSERT_EQUAL(0, ds1_read("logical-input.ds1", 0, 0, 0));
    editor_test_expect_error = 0;
    TEST_ASSERT_EQUAL(101, glb_ds1[0].obj_num);
    TEST_ASSERT_EQUAL(150, glb_ds1[0].current_obj_max);
    TEST_ASSERT_EQUAL_UINT32(0x80000064u, glb_ds1[0].obj[100].ds1_flags);
    TEST_ASSERT_EQUAL(1, editor_test_grow_calls);
}
int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(growth_preserves_objects_undo_order_and_zeroes_new_slots);
    RUN_TEST(negative_growth_retains_existing_no_op_behavior);
    RUN_TEST(real_reader_can_load_more_than_initial_object_capacity);
    return UNITY_END();
}
