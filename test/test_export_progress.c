#include <limits.h>
#include <string.h>
#include "unity.h"
#include "structs.h"
#include "core/export_progress.h"

GLB_DS1EDIT_S glb_ds1edit;
CONFIG_S glb_config;
void misc_draw_screen(int x,int y) { (void)x; (void)y; }
void setUp(void) { export_progress_end(); }
void tearDown(void) { export_progress_end(); }
static void cancellation_clears_at_end_and_next_task_can_run(void)
{
    export_progress_begin("first"); TEST_ASSERT_TRUE(export_task_is_active());
    export_progress_set_stage(EXPORT_STAGE_NATIVE_EXPORT,"decode",3);
    export_progress_advance(1); export_progress_request_cancel();
    TEST_ASSERT_TRUE(export_progress_cancel_requested());
    TEST_ASSERT_EQUAL(EXPORT_RESULT_PENDING,export_progress_state()->result);
    export_progress_end(); TEST_ASSERT_FALSE(export_task_is_active());
    export_progress_begin("second"); TEST_ASSERT_FALSE(export_progress_cancel_requested());
    TEST_ASSERT_EQUAL(0,export_progress_state()->items_done);
    TEST_ASSERT_EQUAL_STRING("second",export_progress_state()->title);
}
static void inactive_updates_cannot_create_a_task_or_success_result(void)
{
    export_progress_request_cancel(); export_progress_advance(1);
    export_progress_set_stage(EXPORT_STAGE_EXTRACT,"done",1);
    TEST_ASSERT_FALSE(export_task_is_active()); TEST_ASSERT_FALSE(export_progress_cancel_requested());
    TEST_ASSERT_EQUAL(0,export_progress_percent(1));
    TEST_ASSERT_EQUAL(EXPORT_RESULT_PENDING,export_progress_state()->result);
}
static void bounded_strings_and_stage_changes_clear_previous_item(void)
{
    char long_text[512]; memset(long_text,'x',sizeof long_text-1); long_text[511]=0;
    export_progress_begin(long_text); export_progress_set_stage(EXPORT_STAGE_PREPARE,long_text,2);
    export_progress_set_current_item(long_text);
    TEST_ASSERT_EQUAL(EXPORT_PROGRESS_TITLE_MAX-1,strlen(export_progress_state()->title));
    TEST_ASSERT_EQUAL(EXPORT_PROGRESS_ITEM_MAX-1,strlen(export_progress_state()->current_item));
    export_progress_advance(2); export_progress_set_stage(EXPORT_STAGE_NATIVE_EXPORT,NULL,-1);
    TEST_ASSERT_EQUAL(0,export_progress_state()->items_total); TEST_ASSERT_EQUAL(0,export_progress_state()->items_done);
    TEST_ASSERT_EQUAL_STRING("",export_progress_state()->current_item);
    TEST_ASSERT_EQUAL_STRING("",export_progress_state()->stage_label);
}
static void excessive_advance_saturates_without_signed_overflow(void)
{
    export_progress_begin("many items"); export_progress_set_stage(EXPORT_STAGE_LOCAL_UPSCALE,"scale",INT_MAX);
    export_progress_advance(1); export_progress_advance(INT_MAX);
    TEST_ASSERT_EQUAL(INT_MAX,export_progress_state()->items_done);
    TEST_ASSERT_EQUAL(100,export_progress_percent(0));
    export_progress_advance(-1); TEST_ASSERT_EQUAL(INT_MAX,export_progress_state()->items_done);
}
static void percent_calculation_does_not_overflow_for_a_large_valid_total(void)
{
    export_progress_begin("many items"); export_progress_set_stage(EXPORT_STAGE_LOCAL_UPSCALE,"scale",INT_MAX);
    export_progress_advance(INT_MAX); TEST_ASSERT_EQUAL(100,export_progress_percent(0));
}
int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(cancellation_clears_at_end_and_next_task_can_run);
    RUN_TEST(inactive_updates_cannot_create_a_task_or_success_result);
    RUN_TEST(bounded_strings_and_stage_changes_clear_previous_item);
    RUN_TEST(excessive_advance_saturates_without_signed_overflow);
    RUN_TEST(percent_calculation_does_not_overflow_for_a_large_valid_total);
    return UNITY_END();
}
