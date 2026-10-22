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

void setUp(void)
{
    image = calloc(1, sizeof *image); TEST_ASSERT_NOT_NULL(image);
    image->ptr = calloc(512, 1); TEST_ASSERT_NOT_NULL(image->ptr);
    image->size = 256;
    memset(bit_bytes, 0, sizeof bit_bytes); bits_written = 0;
    dcc_init();
}
void tearDown(void)
{
    /* These cases have only the top-level file allocations, including when a
     * malformed header leaves unsafe counts in the pre-fix implementation. */
    free(image->ptr); free(image); image = NULL;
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
int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(cross_byte_unsigned_and_signed_fields_retain_all_bits);
    RUN_TEST(zero_width_signed_field_and_full_word_are_defined);
    RUN_TEST(byte_reads_respect_partial_byte_tail_and_reject_negative_counts);
    RUN_TEST(frame_offsets_are_sign_extended_to_the_host_type);
    RUN_TEST(valid_header_has_exact_identity_counts_and_offset);
    RUN_TEST(excessive_directions_are_rejected_before_publication);
    RUN_TEST(excessive_frames_are_rejected_before_publication);
    RUN_TEST(invalid_direction_offsets_never_create_a_bitstream);
    RUN_TEST(truncated_header_cannot_leave_an_unsafe_claimed_direction_count);
    return UNITY_END();
}
