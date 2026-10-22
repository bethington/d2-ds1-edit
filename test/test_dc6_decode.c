#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "unity.h"
#include "structs.h"
#include "core/dc6.h"
#include "core/index_frame.h"

GLB_DS1EDIT_S glb_ds1edit;
static unsigned char file_bytes[512];
static size_t file_length, payload_end;
static DS1EDIT_INDEX_FRAME *frames;
static size_t frame_count;
static char error_text[256];
static RGBA_PALETTE palette;
static int cache_calls;
static COF_S animation;

/* Only fetch and post-decode animation cache are outside this target. The
 * decoder and Allegro memory bitmap writes are actual production code. */
int misc_load_mpq_file(char *name, char **buffer, long *length, int output)
{
    (void)name; (void)output;
    *length = (long)file_length;
    *buffer = malloc(file_length); TEST_ASSERT_NOT_NULL(*buffer);
    memcpy(*buffer, file_bytes, file_length);
    return 0;
}
void anim_build_layer_cache(LAY_INF_S *layer) { (void)layer; ++cache_calls; }

static void word(size_t offset, uint32_t value)
{
    int b;
    for (b = 0; b < 4; ++b) file_bytes[offset + b] = (unsigned char)(value >> (8*b));
}
static void append_frame(int slot, int width, int height, int x, int y, unsigned flags,
                         const unsigned char *stream, size_t length)
{
    size_t start = file_length;
    word(24 + (size_t)slot*4, (uint32_t)start);
    word(start, flags); word(start+4, width); word(start+8, height);
    word(start+12, (uint32_t)x); word(start+16, (uint32_t)y);
    word(start+20, 0); word(start+24, 0x12345678); /* nextBlock is not an offset-table replacement */
    word(start+28, (uint32_t)length);
    memcpy(file_bytes+start+32, stream, length);
    payload_end = start+32+length;
    file_bytes[payload_end] = 0xee; file_bytes[payload_end+1] = 0xcd; file_bytes[payload_end+2] = 0x91;
    file_length = payload_end+3;
}
static const unsigned char first_stream[] = {1,11,0x81,2,12,13,0x80,0x81,1,21,0x80};
static void make_file(int multiple)
{
    static const unsigned char second[] = {0,2,31,0,0x80};
    static const unsigned char third[] = {2,41,42,0x80,2,51,52,0x80};
    static const unsigned char fourth[] = {1,61,0x80};
    memset(file_bytes, 0, sizeof file_bytes);
    word(0, 6); word(4, 1); word(8, 0); word(12, 0xeeeeeeee);
    word(16, multiple ? 2 : 1); word(20, multiple ? 2 : 1);
    file_length = multiple ? 40 : 28;
    append_frame(0, 4, 2, -3, -5, 0, first_stream, sizeof first_stream);
    if (multiple)
    {
        append_frame(1, 2, 1, 5, -1, 1, second, sizeof second);
        append_frame(2, 2, 2, 1, 2, 0, third, sizeof third);
        append_frame(3, 1, 1, -2, 3, 0, fourth, sizeof fourth);
    }
}
void setUp(void)
{
    int i;
    TEST_ASSERT_TRUE(al_init());
    al_set_new_bitmap_flags(ALLEGRO_MEMORY_BITMAP);
    memset(&glb_ds1edit, 0, sizeof glb_ds1edit);
    for (i = 0; i < 256; ++i)
    {
        palette.colors[i].r = (uint8_t)i;
        palette.colors[i].g = (uint8_t)(i+11);
        palette.colors[i].b = (uint8_t)(i+27);
        palette.colors[i].a = i ? 255 : 0;
    }
    palette.colors[12] = palette.colors[11]; /* indexed proof must survive duplicate RGB */
    a5_current_palette = &palette;
    frames = NULL; frame_count = 0; error_text[0] = 0; cache_calls = 0;
    memset(&animation, 0, sizeof animation);
    make_file(1);
}
void tearDown(void)
{
    int layer, f;
    for (layer = 0; layer < COMPOSIT_NB; ++layer)
    {
        for (f = 0; f < animation.lay_inf[layer].bmp_num; ++f)
            if (animation.lay_inf[layer].bmp && animation.lay_inf[layer].bmp[f])
                al_destroy_bitmap(animation.lay_inf[layer].bmp[f]);
        free(animation.lay_inf[layer].bmp);
    }
    ds1edit_index_frames_free(frames, frame_count);
    frames = NULL; frame_count = 0; a5_current_palette = NULL;
}
static int decode(int direction, size_t length)
{ return dc6_decode_indices(file_bytes, length, direction, &frames, &frame_count, error_text, sizeof error_text); }

static void exact_indices_short_rows_signed_origins_and_source_flags(void)
{
    static const unsigned char pixels[] = {0,21,0,0,11,0,12,13};
    static const unsigned char writes[] = {0,1,0,0,1,0,1,1};
    static const unsigned char second[] = {31,0};
    TEST_ASSERT_EQUAL_MESSAGE(1, decode(0, file_length), error_text);
    TEST_ASSERT_EQUAL(2, frame_count);
    TEST_ASSERT_EQUAL(4, frames[0].width); TEST_ASSERT_EQUAL(2, frames[0].height);
    TEST_ASSERT_EQUAL(4, frames[0].stride); TEST_ASSERT_EQUAL(8, frames[0].pixels_len);
    TEST_ASSERT_EQUAL(-3, frames[0].origin_x); TEST_ASSERT_EQUAL(-6, frames[0].origin_y);
    TEST_ASSERT_EQUAL(0, frames[0].frame); TEST_ASSERT_EQUAL(0, frames[0].direction);
    TEST_ASSERT_EQUAL_MEMORY(pixels, frames[0].pixels, sizeof pixels);
    TEST_ASSERT_EQUAL_MEMORY(writes, frames[0].write_mask, sizeof writes);
    TEST_ASSERT_EQUAL_MEMORY(second, frames[1].pixels, sizeof second);
    TEST_ASSERT_EQUAL_UINT8(1, frames[1].write_mask[1]); /* literal index0, not skip */
    TEST_ASSERT_EQUAL_UINT32(1, frames[1].source_flags); /* raw flag; effect is unverified */
}
static void direction_and_frame_order_are_not_flattened_or_reversed(void)
{
    static const unsigned char pixels[] = {51,52,41,42};
    TEST_ASSERT_EQUAL_MESSAGE(1, decode(1, file_length), error_text);
    TEST_ASSERT_EQUAL(2, frame_count);
    TEST_ASSERT_EQUAL(1, frames[0].direction); TEST_ASSERT_EQUAL(0, frames[0].frame);
    TEST_ASSERT_EQUAL(1, frames[0].origin_y);
    TEST_ASSERT_EQUAL_MEMORY(pixels, frames[0].pixels, sizeof pixels);
    TEST_ASSERT_EQUAL(1, frames[1].frame); TEST_ASSERT_EQUAL_UINT8(61, frames[1].pixels[0]);
}
static void every_truncated_required_prefix_is_rejected_without_output(void)
{
    size_t length;
    make_file(0);
    for (length = 0; length < payload_end; ++length)
    {
        TEST_ASSERT_EQUAL(0, decode(0, length));
        TEST_ASSERT_NULL(frames); TEST_ASSERT_EQUAL(0, frame_count);
        TEST_ASSERT_TRUE(error_text[0] != 0);
    }
    TEST_ASSERT_EQUAL_MESSAGE(1, decode(0, payload_end), error_text); /* slack bytes are optional */
}
static void invalid_counts_offsets_and_overrun_runs_are_bounded_errors(void)
{
    size_t offset;
    make_file(0); word(16, 33);
    TEST_ASSERT_EQUAL(0, decode(0, file_length)); TEST_ASSERT_NULL(frames);
    make_file(0); word(24, UINT32_MAX);
    TEST_ASSERT_EQUAL(0, decode(0, file_length)); TEST_ASSERT_NULL(frames);
    make_file(0); offset = 28; word(offset+28, UINT32_MAX);
    TEST_ASSERT_EQUAL(0, decode(0, file_length)); TEST_ASSERT_NULL(frames);
    make_file(0); word(offset+4, 0);
    TEST_ASSERT_EQUAL(0, decode(0, file_length)); TEST_ASSERT_NULL(frames);
    make_file(0); word(offset+4, 65536); word(offset+8, 65536);
    TEST_ASSERT_EQUAL(0, decode(0, file_length)); TEST_ASSERT_NULL(frames);
    TEST_ASSERT_NOT_NULL(strstr(error_text, "budget"));
    make_file(0); file_bytes[offset+32] = 5; /* width4 */
    TEST_ASSERT_EQUAL(0, decode(0, file_length)); TEST_ASSERT_NULL(frames);
    TEST_ASSERT_EQUAL(0, frame_count);
    make_file(0); TEST_ASSERT_EQUAL(0, decode(1, file_length));
    TEST_ASSERT_EQUAL(0, decode(-1, file_length));
}
static void colour_at(ALLEGRO_BITMAP *bitmap, int x, int y, int index)
{
    unsigned char r,g,b,a; ALLEGRO_COLOR colour = al_get_pixel(bitmap, x, y);
    al_unmap_rgba(colour, &r, &g, &b, &a);
    TEST_ASSERT_EQUAL_UINT8(palette.colors[index].r, r);
    TEST_ASSERT_EQUAL_UINT8(palette.colors[index].g, g);
    TEST_ASSERT_EQUAL_UINT8(palette.colors[index].b, b);
    TEST_ASSERT_EQUAL_UINT8(palette.colors[index].a, a);
}
static void existing_bitmap_entry_points_clip_and_preserve_skipped_pixels(void)
{
    ALLEGRO_BITMAP *bitmap = al_create_bitmap(6, 4);
    unsigned char remap[256]; int i;
    TEST_ASSERT_NOT_NULL(bitmap);
    a5_clear_to_color(bitmap, 99);
    dc6_decomp_norm((void *)first_stream, bitmap, sizeof first_stream, -1, 2);
    colour_at(bitmap, 0, 2, 99); colour_at(bitmap, 1, 2, 12); colour_at(bitmap, 2, 2, 13);
    colour_at(bitmap, 0, 1, 21); colour_at(bitmap, 5, 2, 99); colour_at(bitmap, 0, 0, 99);
    for (i = 0; i < 256; ++i) remap[i] = (unsigned char)(255-i);
    a5_clear_to_color(bitmap, 99);
    dc6_decomp_cmap((void *)first_stream, bitmap, sizeof first_stream, -1, 2, remap);
    colour_at(bitmap, 0, 2, 99); colour_at(bitmap, 1, 2, 243); colour_at(bitmap, 0, 1, 234);
    al_destroy_bitmap(bitmap);
}
static void actual_animation_consumer_preserves_frame_placement(void)
{
    make_file(0); animation.dir = 1;
    TEST_ASSERT_EQUAL(0, anim_load_dc6("authored.dc6", &animation, 0, 0, NULL));
    TEST_ASSERT_EQUAL(1, cache_calls);
    TEST_ASSERT_EQUAL(1, animation.lay_inf[0].bmp_num);
    TEST_ASSERT_EQUAL(-3, animation.lay_inf[0].off_x);
    TEST_ASSERT_EQUAL(-6, animation.lay_inf[0].off_y);
    TEST_ASSERT_EQUAL(4, al_get_bitmap_width(animation.lay_inf[0].bmp[0]));
    TEST_ASSERT_EQUAL(2, al_get_bitmap_height(animation.lay_inf[0].bmp[0]));
    colour_at(animation.lay_inf[0].bmp[0], 1, 0, 21);
    colour_at(animation.lay_inf[0].bmp[0], 0, 1, 11);
    colour_at(animation.lay_inf[0].bmp[0], 2, 1, 12);
}
static void raw_to_bitmap_remap_preserves_literal_zero_vs_skip(void)
{
    ALLEGRO_BITMAP *bitmap;
    unsigned char remap[256]; int i;
    TEST_ASSERT_EQUAL(1, decode(0, file_length));
    bitmap = al_create_bitmap(4, 2); TEST_ASSERT_NOT_NULL(bitmap);
    for (i = 0; i < 256; ++i) remap[i] = (unsigned char)(255-i);
    a5_clear_to_color(bitmap, 99);
    TEST_ASSERT_EQUAL(1, dc6_draw_index_frame(&frames[0], bitmap, 0, 0, remap));
    colour_at(bitmap, 0, 0, 99); /* transparent skip preserves existing background */
    colour_at(bitmap, 1, 0, 234);
    a5_clear_to_color(bitmap, 99);
    TEST_ASSERT_EQUAL(1, dc6_draw_index_frame(&frames[1], bitmap, 0, 0, remap));
    colour_at(bitmap, 1, 0, 255); /* literal zero remaps, unlike skip */
    colour_at(bitmap, 2, 0, 99);
    al_destroy_bitmap(bitmap);
}
static void actual_animation_consumer_rejects_overrun_instead_of_caching_partial_bitmap(void)
{
    make_file(0); animation.dir = 1;
    file_bytes[28+32] = 5; /* width4, literal run5 */
    TEST_ASSERT_EQUAL(1, anim_load_dc6("authored.dc6", &animation, 0, 0, NULL));
    TEST_ASSERT_EQUAL(0, cache_calls);
    TEST_ASSERT_NULL(animation.lay_inf[0].bmp);
}
int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(exact_indices_short_rows_signed_origins_and_source_flags);
    RUN_TEST(direction_and_frame_order_are_not_flattened_or_reversed);
    RUN_TEST(every_truncated_required_prefix_is_rejected_without_output);
    RUN_TEST(invalid_counts_offsets_and_overrun_runs_are_bounded_errors);
    RUN_TEST(existing_bitmap_entry_points_clip_and_preserve_skipped_pixels);
    RUN_TEST(actual_animation_consumer_preserves_frame_placement);
    RUN_TEST(actual_animation_consumer_rejects_overrun_instead_of_caching_partial_bitmap);
    RUN_TEST(raw_to_bitmap_remap_preserves_literal_zero_vs_skip);
    return UNITY_END();
}
