#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "unity.h"
#include "support/editor_test_state.h"
#include "editor/tiles.h"
#include "editor/undo.h"
#include "core/ds1.h"

typedef struct MAP_CELLS {
    CELL_F_S floors[12]; CELL_W_S walls[24]; CELL_S_S shadows[6];
} MAP_CELLS;
static MAP_CELLS initial[2];

static void capture(int index, MAP_CELLS *out)
{
    memcpy(out->floors, glb_ds1[index].floor_buff, sizeof out->floors);
    memcpy(out->walls, glb_ds1[index].wall_buff, sizeof out->walls);
    memcpy(out->shadows, glb_ds1[index].shadow_buff, sizeof out->shadows);
}
static void equal_cells(int index, const MAP_CELLS *expected)
{
    TEST_ASSERT_EQUAL_MEMORY(expected->floors, glb_ds1[index].floor_buff, sizeof expected->floors);
    TEST_ASSERT_EQUAL_MEMORY(expected->walls, glb_ds1[index].wall_buff, sizeof expected->walls);
    TEST_ASSERT_EQUAL_MEMORY(expected->shadows, glb_ds1[index].shadow_buff, sizeof expected->shadows);
}
static void select_cell(int index, int x, int y)
{
    undo_new_tile_buffer(index);
    edittile_select_one(index, x, y);
    undo_close_tile_buffer(index);
}
static void assert_saved_raw_state(int index)
{
    FILE *before = tmpfile(), *after = tmpfile();
    int a, b;
    char error[1024];
    TEST_ASSERT_NOT_NULL(before); TEST_ASSERT_NOT_NULL(after);
    TEST_ASSERT_EQUAL(1, editor_test_write_snapshot(before, index));
    TEST_ASSERT_EQUAL_MESSAGE(1, ds1_save_checked(index, 0, error, sizeof error), error);
    free(glb_ds1[1].obj); free(glb_ds1[1].obj_undo); free(glb_ds1[1].drawing_order);
    glb_ds1[1].obj = glb_ds1[1].obj_undo = NULL; glb_ds1[1].drawing_order = NULL;
    ds1_free(1);
    TEST_ASSERT_EQUAL(0, ds1_read(glb_ds1[index].name, 1, 0, 0));
    TEST_ASSERT_EQUAL(1, editor_test_write_snapshot(after, 1));
    rewind(before); rewind(after);
    do { a = fgetc(before); b = fgetc(after); TEST_ASSERT_EQUAL(a, b); } while (a != EOF);
    fclose(before); fclose(after);
}
void setUp(void)
{
    int index, i;
    editor_test_state_init(2, 3, 2);
    for (index = 0; index < 2; ++index)
    {
        DS1_S *map = &glb_ds1[index];
        for (i = 0; i < map->floor_len; ++i)
        {
            map->floor_buff[i].prop1 = 1; map->floor_buff[i].prop2 = (UBYTE)(10 + i);
            map->floor_buff[i].prop3 = 0x34; map->floor_buff[i].prop4 = 0x56;
            map->floor_buff[i].bt_idx = 100 + i;
        }
        for (i = 0; i < map->wall_len; ++i)
        {
            map->wall_buff[i].prop1 = 1; map->wall_buff[i].prop2 = (UBYTE)(30 + i);
            map->wall_buff[i].prop3 = 0x45; map->wall_buff[i].prop4 = 0x67;
            map->wall_buff[i].orientation = (UBYTE)(1 + i % 20);
            map->wall_buff[i].bt_idx = 200 + i;
        }
        for (i = 0; i < map->shadow_len; ++i)
        {
            map->shadow_buff[i].prop1 = 1; map->shadow_buff[i].prop2 = (UBYTE)(60 + i);
            map->shadow_buff[i].prop3 = 0x56; map->shadow_buff[i].prop4 = 0x78;
            map->shadow_buff[i].bt_idx = 300 + i;
        }
        capture(index, &initial[index]);
    }
}
void tearDown(void)
{
    char path[256]; int index, buffer;
    for (index = 0; index < 2; ++index)
    {
        remove(glb_ds1[index].name);
        for (buffer = 0; buffer < glb_ds1[index].undo.buf_num; ++buffer)
        {
            snprintf(path, sizeof path, "%sundo%dtile%d.bin", glb_ds1edit_tmp_dir, index, buffer);
            remove(path);
        }
        snprintf(path, sizeof path, "%sauthored-%d-000.ds1", glb_ds1edit_tmp_dir, index); remove(path);
    }
    editor_test_state_destroy();
}
static void delete_undo_restores_every_layer_and_neighbor(void)
{
    MAP_CELLS selected;
    select_cell(0, 1, 0); capture(0, &selected);
    edittile_delete_selected_tiles(0);
    TEST_ASSERT_EQUAL_UINT8(0, glb_ds1[0].floor_buff[2].prop2);
    TEST_ASSERT_EQUAL_UINT8(0, glb_ds1[0].wall_buff[7].orientation);
    TEST_ASSERT_EQUAL_UINT8(0, glb_ds1[0].shadow_buff[1].flags);
    TEST_ASSERT_EQUAL_MEMORY(&selected.floors[0], &glb_ds1[0].floor_buff[0], sizeof(CELL_F_S) * 2);
    TEST_ASSERT_EQUAL_MEMORY(&selected.floors[4], &glb_ds1[0].floor_buff[4], sizeof(CELL_F_S) * 8);
    equal_cells(1, &initial[1]);
    assert_saved_raw_state(0);
    undo_apply_tile_buffer(0);
    equal_cells(0, &selected);
    assert_saved_raw_state(0);
}
static void two_deletes_and_two_undos_restore_in_order(void)
{
    MAP_CELLS selected, once;
    select_cell(0, 0, 0); capture(0, &selected);
    edittile_delete_selected_tiles(0); capture(0, &once);
    /* Direct selection is setup for the second independent edit. */
    SET_SELECTED(glb_ds1[0].floor_buff[10].flags);
    capture(0, &once);
    edittile_delete_selected_tiles(0);
    TEST_ASSERT_EQUAL_UINT8(0, glb_ds1[0].floor_buff[10].prop2);
    undo_apply_tile_buffer(0); equal_cells(0, &once);
    /* The second selection was made after the first edit, so it persists. */
    SET_SELECTED(selected.floors[10].flags);
    undo_apply_tile_buffer(0); equal_cells(0, &selected);
}
static void no_op_undo_and_empty_edit_are_bounded(void)
{
    undo_apply_tile_buffer(0); equal_cells(0, &initial[0]);
    edittile_delete_selected_tiles(0); equal_cells(0, &initial[0]);
    undo_apply_tile_buffer(0); equal_cells(0, &initial[0]);
    undo_apply_tile_buffer(0); equal_cells(0, &initial[0]);
}
static void hidden_layer_is_not_selected_or_deleted(void)
{
    CELL_W_S hidden = glb_ds1[0].wall_buff[3];
    glb_ds1[0].wall_layer_mask[3] = 0;
    select_cell(0, 0, 0);
    TEST_ASSERT_FALSE(IS_SELECTED(glb_ds1[0].wall_buff[3].flags));
    edittile_delete_selected_tiles(0);
    TEST_ASSERT_EQUAL_MEMORY(&hidden, &glb_ds1[0].wall_buff[3], sizeof hidden);
    undo_apply_tile_buffer(0);
    TEST_ASSERT_EQUAL_MEMORY(&hidden, &glb_ds1[0].wall_buff[3], sizeof hidden);
}
static void row_segments_and_map_slots_are_independent(void)
{
    MAP_CELLS first, second;
    SET_SELECTED(glb_ds1[0].floor_buff[4].flags);
    SET_SELECTED(glb_ds1[0].floor_buff[6].flags);
    SET_SELECTED(glb_ds1[1].wall_buff[23].flags);
    capture(0, &first); capture(1, &second);
    edittile_delete_selected_tiles(0); edittile_delete_selected_tiles(1);
    TEST_ASSERT_EQUAL_UINT8(0, glb_ds1[0].floor_buff[6].prop2);
    undo_apply_tile_buffer(0); equal_cells(0, &first);
    TEST_ASSERT_EQUAL_UINT8(0, glb_ds1[1].wall_buff[23].orientation);
    undo_apply_tile_buffer(1); equal_cells(1, &second);
}
int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(delete_undo_restores_every_layer_and_neighbor);
    RUN_TEST(two_deletes_and_two_undos_restore_in_order);
    RUN_TEST(no_op_undo_and_empty_edit_are_bounded);
    RUN_TEST(hidden_layer_is_not_selected_or_deleted);
    RUN_TEST(row_segments_and_map_slots_are_independent);
    return UNITY_END();
}
