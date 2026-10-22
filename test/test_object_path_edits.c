#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "unity.h"
#include "support/editor_test_state.h"
#include "core/ds1.h"
#include "editor/objects.h"
#include "editor/paths.h"
#include "ui/input.h"

static OBJ_S original, other;
static void path_click(int button)
{
    PATH_EDIT_WIN_S *win = &glb_ds1[0].path_edit_win;
    PATH_EDIT_BUT_S *item = &win->button[button];
    editpath_draw(0, win->but_x0 + item->x0 + 1, win->but_y0 + item->y0 + 1, 1, 0, 0);
}
static void reset_reload_slot(void)
{
    free(glb_ds1[1].obj); free(glb_ds1[1].obj_undo); free(glb_ds1[1].drawing_order);
    glb_ds1[1].obj = glb_ds1[1].obj_undo = NULL; glb_ds1[1].drawing_order = NULL;
    ds1_free(1);
}
static void assert_persisted(void)
{
    char error[1024];
    int i, p;
    TEST_ASSERT_EQUAL_MESSAGE(1, ds1_save_checked(0, 0, error, sizeof error), error);
    reset_reload_slot();
    TEST_ASSERT_EQUAL(0, ds1_read(glb_ds1[0].name, 1, 0, 0));
    TEST_ASSERT_EQUAL(glb_ds1[0].obj_num, glb_ds1[1].obj_num);
    for (i = 0; i < glb_ds1[0].obj_num; ++i)
    {
        OBJ_S *a = &glb_ds1[0].obj[i], *b = &glb_ds1[1].obj[i];
        TEST_ASSERT_EQUAL(a->type, b->type); TEST_ASSERT_EQUAL(a->id, b->id);
        TEST_ASSERT_EQUAL(a->x, b->x); TEST_ASSERT_EQUAL(a->y, b->y);
        TEST_ASSERT_EQUAL_UINT32(a->ds1_flags, b->ds1_flags);
        TEST_ASSERT_EQUAL(a->path_num, b->path_num);
        for (p = 0; p < a->path_num; ++p)
        {
            TEST_ASSERT_EQUAL(a->path[p].x, b->path[p].x);
            TEST_ASSERT_EQUAL(a->path[p].y, b->path[p].y);
            TEST_ASSERT_EQUAL(a->path[p].action, b->path[p].action);
        }
    }
}
void setUp(void)
{
    OBJ_S *obj;
    editor_test_state_init(2, 3, 2);
    glb_config.nb_type1_per_act = 60; glb_config.nb_type2_per_act = 150;
    memset(a5_key_hit, 0, sizeof a5_key_hit);
    memset(a5_key_suppressed, 0, sizeof a5_key_suppressed);
    glb_ds1edit.screen_buff = al_create_bitmap(640, 480);
    TEST_ASSERT_NOT_NULL(glb_ds1edit.screen_buff);
    glb_ds1[0].obj_num = glb_ds1[1].obj_num = 1;
    obj = &glb_ds1[0].obj[0];
    obj->type = 1; obj->id = 23; obj->x = 4; obj->y = 5;
    obj->ds1_flags = 0x81234567; obj->path_num = 2;
    obj->path[0].x = 6; obj->path[0].y = 7; obj->path[0].action = 8;
    obj->path[1].x = 8; obj->path[1].y = 9; obj->path[1].action = 17;
    SET_SELECTED(obj->flags);
    original = *obj;
    glb_ds1[1].obj[0] = *obj; glb_ds1[1].obj[0].id = 33;
    other = glb_ds1[1].obj[0];
    glb_ds1[0].path_edit_win.obj_idx = -1;
    editpath_init(0); editpath_search_selected_obj(0);
}
void tearDown(void)
{
    char backup[256];
    snprintf(backup, sizeof backup, "%sauthored-0-000.ds1", glb_ds1edit_tmp_dir);
    remove(backup); remove(glb_ds1[0].name);
    al_destroy_bitmap(glb_ds1edit.screen_buff); glb_ds1edit.screen_buff = NULL;
    editor_test_state_destroy();
}
static void delete_and_undo_keep_attached_paths_and_other_map(void)
{
    editobj_prepare_undo(0); editobj_del_obj(0);
    TEST_ASSERT_EQUAL(0, glb_ds1[0].obj_num);
    TEST_ASSERT_EQUAL_MEMORY(&other, &glb_ds1[1].obj[0], sizeof other);
    editobj_undo(0);
    TEST_ASSERT_EQUAL(1, glb_ds1[0].obj_num);
    TEST_ASSERT_EQUAL_MEMORY(&original, &glb_ds1[0].obj[0], sizeof original);
    assert_persisted();
}
static void deleting_empty_map_does_not_create_object(void)
{
    glb_ds1[0].obj_num = 0;
    memset(&glb_ds1[0].obj[0], 0, sizeof(OBJ_S));
    editobj_del_obj(0);
    TEST_ASSERT_EQUAL(0, glb_ds1[0].obj_num);
}
static void copy_preserves_raw_identity_and_paths_then_undo(void)
{
    OBJ_S *copy;
    editobj_prepare_undo(0); editobj_copy_obj(0);
    TEST_ASSERT_EQUAL(2, glb_ds1[0].obj_num);
    copy = &glb_ds1[0].obj[1];
    TEST_ASSERT_EQUAL(original.id, copy->id);
    TEST_ASSERT_EQUAL(original.type, copy->type);
    TEST_ASSERT_EQUAL_UINT32(original.ds1_flags, copy->ds1_flags);
    TEST_ASSERT_EQUAL_MEMORY(original.path, copy->path, sizeof original.path);
    TEST_ASSERT_TRUE(IS_SELECTED(copy->flags));
    TEST_ASSERT_FALSE(IS_SELECTED(glb_ds1[0].obj[0].flags));
    TEST_ASSERT_EQUAL_MEMORY(&other, &glb_ds1[1].obj[0], sizeof other);
    /* Move the selected copy to give each serialized path a distinct owner. */
    editobj_prepare_moving(0); editobj_moving_obj_lab(0, 1, 0, 0, 0); editobj_end_move_obj_lab(0);
    assert_persisted();
    editobj_undo(0);
    TEST_ASSERT_EQUAL_MEMORY(&original, &glb_ds1[0].obj[0], sizeof original);
}
static void moving_clamps_to_map_and_undo_restores_full_object(void)
{
    editobj_prepare_undo(0); editobj_prepare_moving(0);
    editobj_moving_obj_lab(0, -100, 100, 0, 0);
    TEST_ASSERT_EQUAL(0, glb_ds1[0].obj[0].x);
    TEST_ASSERT_EQUAL(9, glb_ds1[0].obj[0].y);
    TEST_ASSERT_EQUAL_MEMORY(original.path, glb_ds1[0].obj[0].path, sizeof original.path);
    editobj_end_move_obj_lab(0);
    assert_persisted();
    editobj_undo(0);
    TEST_ASSERT_EQUAL_MEMORY(&original, &glb_ds1[0].obj[0], sizeof original);
}
static void create_uses_real_description_lookup_and_survives_save(void)
{
    glb_ds1[0].obj_num = 0;
    TEST_ASSERT_EQUAL(0, editobj_insert_obj(0, 3, 4));
    TEST_ASSERT_EQUAL(1, glb_ds1[0].obj_num);
    TEST_ASSERT_EQUAL(1, glb_ds1[0].obj[0].type);
    TEST_ASSERT_EQUAL(0, glb_ds1[0].obj[0].id);
    TEST_ASSERT_EQUAL(-1, glb_ds1[0].obj[0].desc_idx);
    TEST_ASSERT_EQUAL(3, glb_ds1[0].obj[0].x);
    TEST_ASSERT_EQUAL(4, glb_ds1[0].obj[0].y);
    TEST_ASSERT_EQUAL(0, glb_ds1[0].obj[0].path_num);
    assert_persisted();
}
static void replacing_paths_append_cancel_and_commit(void)
{
    path_click(PEB_ALLNEW);
    TEST_ASSERT_EQUAL(0, glb_ds1[0].obj[0].path_num);
    glb_ds1[0].path_edit_win.curr_action = 42;
    editpath_draw(0, -100, -100, 1, 2, 3);
    TEST_ASSERT_EQUAL(1, glb_ds1[0].obj[0].path_num);
    TEST_ASSERT_EQUAL(2, glb_ds1[0].obj[0].path[0].x);
    TEST_ASSERT_EQUAL(3, glb_ds1[0].obj[0].path[0].y);
    TEST_ASSERT_EQUAL(42, glb_ds1[0].obj[0].path[0].action);
    path_click(PEB_STOP); path_click(PEB_CANCEL);
    TEST_ASSERT_EQUAL(2, glb_ds1[0].obj[0].path_num);
    TEST_ASSERT_EQUAL_MEMORY(original.path, glb_ds1[0].obj[0].path, sizeof original.path);
    path_click(PEB_ALLNEW);
    editpath_draw(0, -100, -100, 1, 1, 2);
    path_click(PEB_STOP); path_click(PEB_OK);
    TEST_ASSERT_EQUAL(1, glb_ds1[0].obj[0].path_num);
    TEST_ASSERT_FALSE(glb_ds1[0].path_edit_win.obj_dirty);
    assert_persisted();
}
static void path_capacity_and_off_map_clicks_are_bounded(void)
{
    path_click(PEB_ALLNEW);
    editpath_draw(0, -100, -100, 1, -1, 2);
    TEST_ASSERT_EQUAL_MESSAGE(0, glb_ds1[0].obj[0].path_num, "negative path position must not be stored");
    editpath_draw(0, -100, -100, 1, 15, 2);
    TEST_ASSERT_EQUAL(0, glb_ds1[0].obj[0].path_num);
    editpath_draw(0, -100, -100, 1, 2, -1);
    editpath_draw(0, -100, -100, 1, 2, 10);
    TEST_ASSERT_EQUAL(0, glb_ds1[0].obj[0].path_num);
    editpath_draw(0, -100, -100, 1, 14, 9);
    TEST_ASSERT_EQUAL(1, glb_ds1[0].obj[0].path_num);
    TEST_ASSERT_EQUAL(14, glb_ds1[0].obj[0].path[0].x);
    TEST_ASSERT_EQUAL(9, glb_ds1[0].obj[0].path[0].y);
    glb_ds1[0].obj[0].path_num = WINDS1EDIT_PATH_MAX;
    editpath_draw(0, -100, -100, 1, 1, 2);
    TEST_ASSERT_EQUAL(WINDS1EDIT_PATH_MAX, glb_ds1[0].obj[0].path_num);
}
int main(void)
{
    if (!al_init() || !al_init_primitives_addon()) return 2;
    al_init_font_addon(); al_set_new_bitmap_flags(ALLEGRO_MEMORY_BITMAP);
    a5_font = al_create_builtin_font(); if (!a5_font) return 2;
    UNITY_BEGIN();
    RUN_TEST(delete_and_undo_keep_attached_paths_and_other_map);
    RUN_TEST(deleting_empty_map_does_not_create_object);
    RUN_TEST(copy_preserves_raw_identity_and_paths_then_undo);
    RUN_TEST(moving_clamps_to_map_and_undo_restores_full_object);
    RUN_TEST(create_uses_real_description_lookup_and_survives_save);
    RUN_TEST(replacing_paths_append_cancel_and_commit);
    RUN_TEST(path_capacity_and_off_map_clicks_are_bounded);
    {
        int result = UNITY_END();
        al_destroy_font(a5_font); a5_font = NULL; al_uninstall_system();
        return result;
    }
}
