/* Owned editor state for actual DS1/edit/undo tests. Rendering/asset labels are
 * excluded; no game installation or MPQ is consulted. Reader/writer are real. */
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#ifdef _WIN32
#include <direct.h>
#include <process.h>
#define test_pid _getpid
#define test_mkdir(path) _mkdir(path)
#define test_rmdir _rmdir
#else
#include <sys/stat.h>
#include <unistd.h>
#define test_pid getpid
#define test_mkdir(path) mkdir(path, 0700)
#define test_rmdir rmdir
#endif
#include "support/editor_test_state.h"
#include "core/ds1.h"
#include "core/project.h"
#include "core/dt1.h"
#include "editor/objects.h"
#include "error.h"
#include "misc.h"
#include "render/preview.h"

DS1_S *glb_ds1;
CONFIG_S glb_config;
GLB_DS1EDIT_S glb_ds1edit;
WRKSPC_DATAS_S glb_wrkspc_datas[WRKSPC_MAX] = {
    {"DS1EDIT_WRKSPC_TILE_X"}, {"DS1EDIT_WRKSPC_TILE_Y"}, {"DS1EDIT_WRKSPC_ZOOM"},
    {"DS1EDIT_VERSION"}, {"DS1EDIT_SAVE_COUNT"}};
char glb_tiles_path[30] = "Data\\Global\\Tiles\\";
char glb_ds1edit_tmp_dir[80];
char glb_ds1edit_data_dir[80];
jmp_buf editor_test_error_jmp;
int editor_test_expect_error;
int editor_test_grow_calls;
int editor_test_workspace_coords;
char editor_test_last_error[512];
static int owned_maps;
static unsigned serial;
static char owned_directory[80];
static unsigned char *image;
static size_t image_physical;
static long image_logical;

void ds1edit_error(const char *message)
{
    snprintf(editor_test_last_error, sizeof editor_test_last_error, "%s", message);
    if (editor_test_expect_error) longjmp(editor_test_error_jmp, 1);
    fprintf(stderr, "editor test error: %s\n", message);
    exit(2);
}

void editor_test_set_image(const unsigned char *data, size_t physical, long logical)
{
    free(image);
    image = (unsigned char *)malloc(physical);
    if (!image) abort();
    memcpy(image, data, physical);
    image_physical = physical;
    image_logical = logical;
}

int misc_load_mpq_file(char *name, char **buffer, long *length, int output)
{
    (void)output;
    *buffer = NULL; *length = 0;
    if (image && strcmp(name, "logical-input.ds1") == 0)
    {
        *buffer = (char *)malloc(image_physical);
        if (!*buffer) abort();
        memcpy(*buffer, image, image_physical);
        *length = image_logical;
        return 0;
    }
    return -1;
}

/* Capacity growth is deliberately unavailable in this initial small-map
 * harness. It cannot silently substitute successful object allocation. */
int misc_increase_ds1_objects_max(int index, long count)
{
    (void)index; (void)count;
    ++editor_test_grow_calls;
    return 1;
}
/* No DT1s, asset labels or preview windows are loaded by these authored cases. */
int dt1_del(int index) { (void)index; return 0; }
void change_zoom(int index, ZOOM_E zoom) { (void)index; (void)zoom; }
void coord_to_tile(int index, int ax, int ay, int *x, int *y)
{
    (void)index; (void)ax; (void)ay;
    /* Save metadata tests supply a fixed preview origin. This hook does not
     * validate actual projection; parsing/serialization/state changes are real. */
    if (editor_test_workspace_coords) { *x = 0; *y = 0; return; }
    ds1edit_error("preview coordinate conversion is outside the authored map harness");
}
#ifndef EDITOR_TEST_REAL_OBJECTS
void editobj_make_obj_desc(int index, int object) { (void)index; (void)object; }
void editobj_make_obj_label(int index) { (void)index; }
void editobj_set_drawing_order(int index) { (void)index; }
#endif

#ifdef EDITOR_TEST_REAL_OBJECTS
/* These unrelated asset/modal paths are unavailable, never successful stubs.
 * Path buttons draw into a real Allegro memory bitmap in the object tests. */
int misc_get_txt_column_num(RQ_ENUM index, char *column)
{
    (void)index; (void)column;
    ds1edit_error("TXT-driven object description window is outside this harness");
    return -1;
}
void anim_update_gfx(int progress)
{
    (void)progress;
    ds1edit_error("asset animation reload is outside this harness");
}
void ds1edit_recreate_render_targets(void)
{ ds1edit_error("native display resize is outside this memory-bitmap harness"); }
#endif

void editor_test_state_destroy(void)
{
    int i;
    editor_test_expect_error = 0;
    if (glb_ds1)
    {
        for (i = 0; i < owned_maps; ++i)
        {
            if (glb_ds1[i].undo.fptr) fclose(glb_ds1[i].undo.fptr);
            if (glb_ds1[i].undo.name[0] && owned_directory[0] &&
                strncmp(glb_ds1[i].undo.name, owned_directory, strlen(owned_directory)) == 0)
                remove(glb_ds1[i].undo.name);
            free(glb_ds1[i].obj); glb_ds1[i].obj = NULL;
            free(glb_ds1[i].obj_undo); glb_ds1[i].obj_undo = NULL;
            free(glb_ds1[i].drawing_order); glb_ds1[i].drawing_order = NULL;
            ds1_free(i);
        }
        free(glb_ds1); glb_ds1 = NULL;
    }
    free(image); image = NULL;
    if (owned_directory[0]) test_rmdir(owned_directory);
    owned_directory[0] = 0;
    owned_maps = 0;
}

void editor_test_state_init(int map_count, int width, int height)
{
    int i, attempt;
    editor_test_state_destroy();
    if (map_count < 1 || map_count > DS1_MAX || width < 0 || height < 0) abort();
    glb_ds1 = (DS1_S *)calloc(DS1_MAX, sizeof *glb_ds1);
    if (!glb_ds1) abort();
    owned_maps = map_count;
    memset(&glb_config, 0, sizeof glb_config);
    memset(&glb_ds1edit, 0, sizeof glb_ds1edit);
    glb_config.default_zoom = -1;
    glb_config.screen.width = 640; glb_config.screen.height = 480;
    editor_test_grow_calls = 0;
    editor_test_workspace_coords = 0;
    editor_test_last_error[0] = 0;
    project_close();
    for (attempt = 0; attempt < 100; ++attempt)
    {
        snprintf(owned_directory, sizeof owned_directory, "editor-state-%lu-%u/", (unsigned long)test_pid(), serial++);
        if (test_mkdir(owned_directory) == 0) break;
        if (errno != EEXIST) abort();
    }
    if (attempt == 100) abort();
    snprintf(glb_ds1edit_tmp_dir, sizeof glb_ds1edit_tmp_dir, "%s", owned_directory);
    for (i = 0; i < map_count; ++i)
    {
        DS1_S *map = &glb_ds1[i];
        memset(map->dt1_idx, -1, sizeof map->dt1_idx);
        map->undo.cur_buf_num = -1;
        if (!width || !height) continue;
        map->width = width; map->height = height; map->version = 18; map->act = 1;
        map->floor_num = 2; map->wall_num = 4; map->shadow_num = map->tag_num = 1; map->tag_type = 2;
        snprintf(map->filename, sizeof map->filename, "authored-%d.ds1", i);
        snprintf(map->name, sizeof map->name, "%s%s", owned_directory, map->filename);
#define ALLOC_CELLS(kind, type) \
        map->kind##_line = width * map->kind##_num; \
        map->kind##_len = map->kind##_line * height; \
        map->kind##_buff_len = map->kind##_len * sizeof(type); \
        map->kind##_buff = (type *)calloc(map->kind##_len, sizeof(type)); \
        map->kind##_buff2 = (type *)calloc(map->kind##_len, sizeof(type)); \
        if (!map->kind##_buff || !map->kind##_buff2) abort()
        ALLOC_CELLS(floor, CELL_F_S);
        ALLOC_CELLS(wall, CELL_W_S);
        ALLOC_CELLS(shadow, CELL_S_S);
        ALLOC_CELLS(tag, CELL_T_S);
#undef ALLOC_CELLS
        memset(map->floor_layer_mask, 1, sizeof map->floor_layer_mask);
        memset(map->wall_layer_mask, 1, sizeof map->wall_layer_mask);
        memset(map->shadow_layer_mask, 1, sizeof map->shadow_layer_mask);
        map->current_obj_max = OBJ_MAX_START;
        map->obj = (OBJ_S *)calloc(OBJ_MAX_START, sizeof(OBJ_S));
        map->obj_undo = (OBJ_S *)calloc(OBJ_MAX_START, sizeof(OBJ_S));
        map->drawing_order = (int *)calloc(OBJ_MAX_START, sizeof(int));
        if (!map->obj || !map->obj_undo || !map->drawing_order) abort();
    }
}

static void json_string(FILE *out, const char *text)
{
    const unsigned char *p = (const unsigned char *)text;
    fputc('"', out);
    for (; *p; ++p)
    {
        if (*p == '"' || *p == '\\') { fputc('\\', out); fputc(*p, out); }
        else if (*p < 32 || *p >= 127) fprintf(out, "\\u%04x", *p);
        else fputc(*p, out);
    }
    fputc('"', out);
}

int editor_test_write_snapshot(FILE *out, int index)
{
    DS1_S *m = &glb_ds1[index];
    long i, p;
    const char *name = m->file_buff;
    int first = 1;
    fprintf(out, "{\"schema\":\"ds1edit.map/1\",\"version\":%ld,\"width\":%ld,\"height\":%ld,\"act\":%ld,\"tag_type\":%ld,",
            m->version, m->width, m->height, m->act, m->tag_type);
    fprintf(out, "\"layer_counts\":{\"wall\":%d,\"floor\":%d,\"shadow\":%d,\"tag\":%d},\"files\":[",
            m->wall_num, m->floor_num, m->shadow_num, m->tag_num);
    for (i = 0; i < m->file_num; ++i)
    {
        if (i) fputc(',', out);
        json_string(out, name);
        name += strlen(name) + 1;
    }
    fprintf(out, "],\"walls\":[");
    for (i = 0; i < m->wall_len; ++i)
    {
        CELL_W_S *c = &m->wall_buff[i];
        fprintf(out, "%s[%u,%u,%u,%u,%u]", i ? "," : "", c->prop1, c->prop2, c->prop3, c->prop4, c->orientation);
    }
#define WRITE_PLANE(kind, label, type) \
    fprintf(out, "],\"" label "\":["); \
    for (i = 0; i < m->kind##_len; ++i) { \
        type *c = &m->kind##_buff[i]; \
        fprintf(out, "%s[%u,%u,%u,%u]", i ? "," : "", c->prop1, c->prop2, c->prop3, c->prop4); }
    WRITE_PLANE(floor, "floors", CELL_F_S);
    WRITE_PLANE(shadow, "shadows", CELL_S_S);
#undef WRITE_PLANE
    fprintf(out, "],\"tags\":[");
    for (i = 0; i < m->tag_len; ++i) fprintf(out, "%s%lu", i ? "," : "", (unsigned long)m->tag_buff[i].num);
    fprintf(out, "],\"objects\":[");
    for (i = 0; i < m->obj_num; ++i)
    {
        OBJ_S *o = &m->obj[i];
        fprintf(out, "%s{\"type\":%ld,\"id\":%ld,\"x\":%ld,\"y\":%ld,\"flags\":%lu}", i ? "," : "",
                o->type, o->id, o->x, o->y, (unsigned long)(uint32_t)o->ds1_flags);
    }
    fprintf(out, "],\"groups\":[");
    for (i = 0; i < m->group_num; ++i)
    {
        GROUP_S *g = &m->group[i];
        fprintf(out, "%s[%lu,%lu,%lu,%lu,%lu]", i ? "," : "", (unsigned long)g->tile_x,
                (unsigned long)g->tile_y, (unsigned long)g->width, (unsigned long)g->height, (unsigned long)g->unk);
    }
    fprintf(out, "],\"paths\":[");
    for (i = 0; i < m->obj_num; ++i)
    {
        OBJ_S *o = &m->obj[i];
        if (!o->path_num) continue;
        fprintf(out, "%s{\"object_index\":%ld,\"points\":[", first ? "" : ",", i);
        first = 0;
        for (p = 0; p < o->path_num; ++p)
            fprintf(out, "%s[%ld,%ld,%ld]", p ? "," : "", o->path[p].x, o->path[p].y, o->path[p].action);
        fprintf(out, "]}");
    }
    fprintf(out, "]}\n");
    return !ferror(out);
}
