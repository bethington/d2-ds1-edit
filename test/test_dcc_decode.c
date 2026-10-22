/* Actual DCC bitstream/header operations. Indexed multi-frame cases follow. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "unity.h"
#include "types.h"
#include "core/dcc.h"

static DCC_S *image;
static unsigned char bit_bytes[64];
static unsigned bits_written;
#ifndef DCC_TEST_BITS_ONLY
static DCC_S *decoded;
static RGBA_PALETTE palette;
static DS1EDIT_INDEX_FRAME *raw_frames;
static size_t raw_count;
#endif

void setUp(void)
{
    image = calloc(1, sizeof *image); TEST_ASSERT_NOT_NULL(image);
    image->ptr = calloc(512, 1); TEST_ASSERT_NOT_NULL(image->ptr);
    image->size = 256;
    memset(bit_bytes, 0, sizeof bit_bytes); bits_written = 0;
    dcc_init();
#ifndef DCC_TEST_BITS_ONLY
    decoded = NULL;
    raw_frames = NULL; raw_count = 0;
#endif
}
void tearDown(void)
{
    /* These cases have only the top-level file allocations, including when a
     * malformed header leaves unsafe counts in the pre-fix implementation. */
    free(image->ptr); free(image); image = NULL;
#ifndef DCC_TEST_BITS_ONLY
    dcc_destroy(decoded); decoded = NULL;
    ds1edit_index_frames_free(raw_frames,raw_count); raw_frames = NULL; raw_count = 0;
    a5_current_palette = NULL;
#endif
}
static void bits(uint32_t value, unsigned width)
{
    unsigned b;
    for (b = 0; b < width; ++b)
    {
        if (value & (UINT32_C(1) << b)) bit_bytes[bits_written/8] |= (unsigned char)(1u << (bits_written%8));
        ++bits_written;
    }
}
static DCC_BITSTREAM_S stream(void)
{
    DCC_BITSTREAM_S result = {0};
    result.data = bit_bytes; result.size = bits_written;
    return result;
}
static void word(unsigned offset, uint32_t value)
{
    unsigned b;
    for (b = 0; b < 4; ++b) image->ptr[offset+b] = (unsigned char)(value >> (8*b));
}
static void header(unsigned directions, unsigned frames)
{
    unsigned d;
    image->ptr[0] = 0x74; image->ptr[1] = 6; image->ptr[2] = (unsigned char)directions;
    word(3, frames); word(7, 1); word(11, 128);
    for (d = 0; d < directions && d < 100; ++d) word(15+4*d, 15+4*directions);
}
static void cross_byte_unsigned_and_signed_fields_retain_all_bits(void)
{
    DCC_BITSTREAM_S source; UDWORD value;
    bits(5,3); bits(0x12b,9); bits((uint32_t)-17,6); bits(0x80000001,32);
    source = stream();
    TEST_ASSERT_EQUAL(0, dcc_read_bits(&source,3,0,&value)); TEST_ASSERT_EQUAL_UINT32(5,value);
    TEST_ASSERT_EQUAL(0, dcc_read_bits(&source,9,0,&value)); TEST_ASSERT_EQUAL_UINT32(0x12b,value);
    TEST_ASSERT_EQUAL(0, dcc_read_bits(&source,6,1,&value)); TEST_ASSERT_EQUAL(-17,(int32_t)value);
    TEST_ASSERT_EQUAL(0, dcc_read_bits(&source,32,1,&value)); TEST_ASSERT_EQUAL_UINT32(0x80000001,value);
    TEST_ASSERT_NOT_EQUAL(0, dcc_read_bits(&source,1,0,&value));
    TEST_ASSERT_EQUAL(50, source.cur_bit_num);
}
static void zero_width_signed_field_and_full_word_are_defined(void)
{
    DCC_BITSTREAM_S source; UDWORD value = 0xfeed;
    bits(0x80000001,32); source = stream();
    TEST_ASSERT_EQUAL(0, dcc_read_bits(&source,0,1,&value)); TEST_ASSERT_EQUAL_UINT32(0,value);
    TEST_ASSERT_EQUAL(0, source.cur_bit_num);
    TEST_ASSERT_EQUAL(0, dcc_read_bits(&source,32,1,&value)); TEST_ASSERT_EQUAL_UINT32(0x80000001,value);
}
static void byte_reads_respect_partial_byte_tail_and_reject_negative_counts(void)
{
    DCC_BITSTREAM_S source = {0}; unsigned char output[2] = {0};
    source.data = bit_bytes; source.size = 15;
    TEST_ASSERT_NOT_EQUAL(0, dcc_read_bytes(&source,2,output));
    source.size = 16;
    TEST_ASSERT_NOT_EQUAL(0, dcc_read_bytes(&source,-1,output));
}
static void frame_offsets_are_sign_extended_to_the_host_type(void)
{
    DCC_BITSTREAM_S source;
    DCC_DIRECTION_S *direction = &image->direction[0];
    direction->width_bits = direction->height_bits = 2; /* table code2 =>2bits */
    direction->xoffset_bits = direction->yoffset_bits = 3; /* code3 =>4bits */
    bits(3,2); bits(2,2); bits((uint32_t)-3,4); bits((uint32_t)-5,4); bits(0,1);
    source = stream();
    TEST_ASSERT_EQUAL(0, dcc_frame_header_bitstream(image, &source,0,0));
    TEST_ASSERT_TRUE(image->frame[0][0].xoffset == -3L);
    TEST_ASSERT_TRUE(image->frame[0][0].yoffset == -5L);
    TEST_ASSERT_TRUE(image->frame[0][0].box.xmin == -3L);
    TEST_ASSERT_TRUE(image->frame[0][0].box.xmax == -1L);
    TEST_ASSERT_TRUE(image->frame[0][0].box.ymin == -6L);
}
static void zero_or_excessive_frame_area_is_rejected_before_cells_are_allocated(void)
{
    DCC_BITSTREAM_S source;
    image->direction[0].width_bits = image->direction[0].height_bits = 15;
    bits(65536,32); bits(65536,32); bits(0,1); source = stream();
    TEST_ASSERT_NOT_EQUAL(0,dcc_frame_header_bitstream(image,&source,0,0));
    image->direction[0].width_bits = image->direction[0].height_bits = 0;
    memset(bit_bytes,0,sizeof bit_bytes); bits_written = 0; bits(0,1); source = stream();
    TEST_ASSERT_NOT_EQUAL(0,dcc_frame_header_bitstream(image,&source,0,0));
}
static void valid_header_has_exact_identity_counts_and_offset(void)
{
    header(1,2);
    TEST_ASSERT_EQUAL(0,dcc_file_header(image));
    TEST_ASSERT_EQUAL(0x74,image->header.file_signature);
    TEST_ASSERT_EQUAL(6,image->header.version);
    TEST_ASSERT_EQUAL(1,image->header.directions);
    TEST_ASSERT_EQUAL(2,image->header.frames_per_dir);
    TEST_ASSERT_EQUAL(19,image->header.dir_offset[0]);
}
static void excessive_directions_are_rejected_before_publication(void)
{
    header(33,1);
    TEST_ASSERT_NOT_EQUAL(0,dcc_file_header(image));
    TEST_ASSERT_TRUE(image->header.directions <= DCC_MAX_DIR);
    TEST_ASSERT_FALSE(image->header.already_decoded);
}
static void excessive_frames_are_rejected_before_publication(void)
{
    header(1,257);
    TEST_ASSERT_NOT_EQUAL(0,dcc_file_header(image));
    TEST_ASSERT_TRUE(image->header.frames_per_dir <= DCC_MAX_FRAME);
}
static void invalid_direction_offsets_never_create_a_bitstream(void)
{
    header(1,1); word(15,UINT32_MAX);
    TEST_ASSERT_NOT_EQUAL(0,dcc_file_header(image));
    TEST_ASSERT_FALSE(image->header.already_decoded);
}
static void truncated_header_cannot_leave_an_unsafe_claimed_direction_count(void)
{
    header(255,1); image->size = 15;
    TEST_ASSERT_NOT_EQUAL(0,dcc_file_header(image));
    TEST_ASSERT_TRUE(image->header.directions <= DCC_MAX_DIR);
    TEST_ASSERT_FALSE(image->header.already_decoded);
}
#ifndef DCC_TEST_BITS_ONLY
static void fixture(const char *name, int truncate)
{
    FILE *in; char path[1024]; unsigned char *data; long length; int i;
    TEST_ASSERT_TRUE(al_init()); al_set_new_bitmap_flags(ALLEGRO_MEMORY_BITMAP);
    for (i = 0; i < 256; ++i)
    {
        palette.colors[i].r = (unsigned char)i; palette.colors[i].g = (unsigned char)(i*3);
        palette.colors[i].b = (unsigned char)(i*7); palette.colors[i].a = i ? 255 : 0;
    }
    palette.colors[22] = palette.colors[11]; /* raw index capture must keep them distinct */
    a5_current_palette = &palette;
    snprintf(path,sizeof path,"%s/%s.dcc",DCC_FIXTURE_DIR,name);
    in = fopen(path,"rb"); TEST_ASSERT_NOT_NULL(in);
    fseek(in,0,SEEK_END); length = ftell(in); rewind(in);
    TEST_ASSERT_TRUE(length > 19 && length < 1024);
    data = malloc((size_t)length); TEST_ASSERT_NOT_NULL(data);
    TEST_ASSERT_EQUAL(length,fread(data,1,(size_t)length,in)); fclose(in);
    decoded = dcc_mem_load(data,(int)length-truncate); free(data);
    TEST_ASSERT_NOT_NULL(decoded);
}
static void pixel(ALLEGRO_BITMAP *bitmap, int x, int y, int index)
{
    unsigned char r,g,b,a;
    al_unmap_rgba(al_get_pixel(bitmap,x,y),&r,&g,&b,&a);
    TEST_ASSERT_EQUAL_UINT8(palette.colors[index].r,r);
    TEST_ASSERT_EQUAL_UINT8(palette.colors[index].g,g);
    TEST_ASSERT_EQUAL_UINT8(palette.colors[index].b,b);
    TEST_ASSERT_EQUAL_UINT8(palette.colors[index].a,a);
}
static void actual_decoder_accepts_flat_equal_and_changed_cell_stream(void)
{
    int f;
    fixture("dcc-flat-delta",0);
    TEST_ASSERT_EQUAL_MESSAGE(0,dcc_decode(decoded,1),dcc_error);
    TEST_ASSERT_EQUAL(3,decoded->header.frames_per_dir);
    for (f = 0; f < 3; ++f)
    {
        TEST_ASSERT_EQUAL(4,al_get_bitmap_width(decoded->frame[0][f].bmp));
        pixel(decoded->frame[0][f].bmp,0,0,f == 2 ? 22 : 11);
    }
}
static void actual_decoder_reads_two_bit_raw_colour_cells(void)
{
    fixture("dcc-raw-pixels",0);
    TEST_ASSERT_EQUAL_MESSAGE(0,dcc_decode(decoded,1),dcc_error);
    pixel(decoded->frame[0][0].bmp,0,0,0); pixel(decoded->frame[0][0].bmp,1,0,11);
    pixel(decoded->frame[0][0].bmp,0,1,22); pixel(decoded->frame[0][0].bmp,1,1,33);
}
static void moving_equal_cell_replaces_transparent_pixels_in_the_reuse_buffer(void)
{
    fixture("dcc-moving-equal",0);
    TEST_ASSERT_EQUAL_MESSAGE(0,dcc_decode(decoded,1),dcc_error);
    pixel(decoded->frame[0][0].bmp,1,0,0);
    pixel(decoded->frame[0][1].bmp,2,0,0);
    pixel(decoded->frame[0][2].bmp,1,0,0);
}
static void failed_direction_cannot_become_success_on_a_second_decode(void)
{
    fixture("dcc-moving-equal",1);
    TEST_ASSERT_NOT_EQUAL(0,dcc_decode(decoded,1));
    TEST_ASSERT_NOT_EQUAL(0,dcc_decode(decoded,1));
}
static void raw_flat_delta_indices_do_not_collapse_duplicate_rgb_colours(void)
{
    char error[256]; size_t f,p;
    fixture("dcc-flat-delta",0);
    TEST_ASSERT_EQUAL_MESSAGE(1,dcc_decode_indices(decoded->ptr,(size_t)decoded->size,0,
        &raw_frames,&raw_count,error,sizeof error),error);
    TEST_ASSERT_EQUAL(3,raw_count);
    for (f = 0; f < raw_count; ++f)
    {
        TEST_ASSERT_EQUAL(4,raw_frames[f].width); TEST_ASSERT_EQUAL(4,raw_frames[f].height);
        TEST_ASSERT_EQUAL(-3,raw_frames[f].origin_x); TEST_ASSERT_EQUAL(-8,raw_frames[f].origin_y);
        TEST_ASSERT_EQUAL(f,raw_frames[f].frame); TEST_ASSERT_EQUAL(0,raw_frames[f].direction);
        TEST_ASSERT_EQUAL(16,raw_frames[f].pixels_len);
        for (p = 0; p < 16; ++p) TEST_ASSERT_EQUAL_UINT8(f == 2 ? 22 : 11,raw_frames[f].pixels[p]);
    }
}
static void raw_two_bit_indices_and_explicit_writes_are_exact(void)
{
    static const unsigned char expected[] = {0,11,22,33};
    char error[256]; int i;
    fixture("dcc-raw-pixels",0);
    TEST_ASSERT_EQUAL_MESSAGE(1,dcc_decode_indices(decoded->ptr,(size_t)decoded->size,0,
        &raw_frames,&raw_count,error,sizeof error),error);
    TEST_ASSERT_EQUAL(1,raw_count);
    TEST_ASSERT_EQUAL(2,raw_frames[0].stride);
    TEST_ASSERT_EQUAL(1,raw_frames[0].origin_x); TEST_ASSERT_EQUAL(1,raw_frames[0].origin_y);
    TEST_ASSERT_EQUAL_MEMORY(expected,raw_frames[0].pixels,sizeof expected);
    for (i = 0; i < 4; ++i) TEST_ASSERT_EQUAL_UINT8(1,raw_frames[0].write_mask[i]);
}
static void raw_moving_equal_cells_keep_frame_origins_and_transparent_indices(void)
{
    static const unsigned char expected[] = {11,0,22,33};
    char error[256]; int f;
    fixture("dcc-moving-equal",0);
    TEST_ASSERT_EQUAL_MESSAGE(1,dcc_decode_indices(decoded->ptr,(size_t)decoded->size,0,
        &raw_frames,&raw_count,error,sizeof error),error);
    TEST_ASSERT_EQUAL(3,raw_count);
    for (f = 0; f < 3; ++f)
    {
        TEST_ASSERT_EQUAL(f == 1 ? -1 : -2,raw_frames[f].origin_x);
        TEST_ASSERT_EQUAL(-1,raw_frames[f].origin_y);
        TEST_ASSERT_EQUAL_MEMORY(expected,raw_frames[f].pixels,sizeof expected);
    }
}
static void raw_failure_clears_outputs_and_next_valid_decode_still_works(void)
{
    char error[256]; unsigned char original[1024];
    fixture("dcc-moving-equal",0);
    memcpy(original,decoded->ptr,(size_t)decoded->size);
    TEST_ASSERT_EQUAL(0,dcc_decode_indices(decoded->ptr,(size_t)decoded->size-1,0,
        &raw_frames,&raw_count,error,sizeof error));
    TEST_ASSERT_NULL(raw_frames); TEST_ASSERT_EQUAL(0,raw_count);
    TEST_ASSERT_EQUAL(0,dcc_decode_indices(decoded->ptr,(size_t)decoded->size,-1,
        &raw_frames,&raw_count,error,sizeof error));
    TEST_ASSERT_EQUAL_MESSAGE(1,dcc_decode_indices(decoded->ptr,(size_t)decoded->size,0,
        &raw_frames,&raw_count,error,sizeof error),error);
    TEST_ASSERT_EQUAL_MEMORY(original,decoded->ptr,(size_t)decoded->size);
}
static void every_truncated_prefix_and_oversized_substream_is_rejected(void)
{
    char error[256]; size_t length; int bit;
    fixture("dcc-moving-equal",0);
    for (length=0;length<(size_t)decoded->size;++length) {
        TEST_ASSERT_EQUAL(0,dcc_decode_indices(decoded->ptr,length,0,
            &raw_frames,&raw_count,error,sizeof error));
        TEST_ASSERT_NULL(raw_frames); TEST_ASSERT_EQUAL(0,raw_count);
    }
    /* 32-bit size hint, 2 flags, 7x4 widths, 3x17 frame headers precede EC size. */
    for(bit=113;bit<133;++bit) decoded->ptr[19+bit/8] |= (unsigned char)(1u<<(bit%8));
    TEST_ASSERT_EQUAL(0,dcc_decode_indices(decoded->ptr,(size_t)decoded->size,0,
        &raw_frames,&raw_count,error,sizeof error));
    TEST_ASSERT_NULL(raw_frames); TEST_ASSERT_EQUAL(0,raw_count);
}
#endif
int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(cross_byte_unsigned_and_signed_fields_retain_all_bits);
    RUN_TEST(zero_width_signed_field_and_full_word_are_defined);
    RUN_TEST(byte_reads_respect_partial_byte_tail_and_reject_negative_counts);
    RUN_TEST(frame_offsets_are_sign_extended_to_the_host_type);
    RUN_TEST(zero_or_excessive_frame_area_is_rejected_before_cells_are_allocated);
    RUN_TEST(valid_header_has_exact_identity_counts_and_offset);
    RUN_TEST(excessive_directions_are_rejected_before_publication);
    RUN_TEST(excessive_frames_are_rejected_before_publication);
    RUN_TEST(invalid_direction_offsets_never_create_a_bitstream);
    RUN_TEST(truncated_header_cannot_leave_an_unsafe_claimed_direction_count);
#ifndef DCC_TEST_BITS_ONLY
    RUN_TEST(actual_decoder_accepts_flat_equal_and_changed_cell_stream);
    RUN_TEST(actual_decoder_reads_two_bit_raw_colour_cells);
    RUN_TEST(moving_equal_cell_replaces_transparent_pixels_in_the_reuse_buffer);
    RUN_TEST(failed_direction_cannot_become_success_on_a_second_decode);
    RUN_TEST(raw_flat_delta_indices_do_not_collapse_duplicate_rgb_colours);
    RUN_TEST(raw_two_bit_indices_and_explicit_writes_are_exact);
    RUN_TEST(raw_moving_equal_cells_keep_frame_origins_and_transparent_indices);
    RUN_TEST(raw_failure_clears_outputs_and_next_valid_decode_still_works);
    RUN_TEST(every_truncated_prefix_and_oversized_substream_is_rejected);
#endif
    return UNITY_END();
}
