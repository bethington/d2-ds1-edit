/* Actual AnimData load/hash/lookup; only archive byte transport is authored. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "unity.h"
#include "structs.h"
#include "core/animdata.h"

GLB_DS1EDIT_S glb_ds1edit;
static int fetches;
static const unsigned char *override_bytes;
static long override_length;

int misc_load_mpq_file(char *name, char **buffer, long *length, int output)
{
    FILE *in;
    (void)output;
    TEST_ASSERT_EQUAL_STRING("Data\\Global\\AnimData.d2", name);
    ++fetches;
    if (override_bytes)
    {
        *length=override_length;
        *buffer=malloc((size_t)*length);
        TEST_ASSERT_NOT_NULL(*buffer);
        memcpy(*buffer,override_bytes,(size_t)*length);
        return 0;
    }
    in = fopen(ANIMDATA_FIXTURE_PATH, "rb"); TEST_ASSERT_NOT_NULL(in);
    TEST_ASSERT_EQUAL(0, fseek(in, 0, SEEK_END));
    *length = ftell(in); TEST_ASSERT_TRUE(*length > 1024);
    rewind(in);
    *buffer = malloc((size_t)*length); TEST_ASSERT_NOT_NULL(*buffer);
    TEST_ASSERT_EQUAL(*length, fread(*buffer, 1, (size_t)*length, in));
    fclose(in);
    return 0;
}
void setUp(void) { memset(&glb_ds1edit, 0, sizeof glb_ds1edit); fetches = 0; override_bytes=NULL; override_length=0; }
void tearDown(void) { free(glb_ds1edit.anim_data.buffer); glb_ds1edit.anim_data.buffer = NULL; }

static void real_load_indexes_empty_and_colliding_buckets(void)
{
    unsigned hash = ('A'+'B'+'C'+'D'+'E'+'F'+'1'+'2') & 255;
    long frames = -1, speed = -1;
    animdata_load();
    TEST_ASSERT_EQUAL(1, fetches);
    TEST_ASSERT_EQUAL(160, sizeof(ANIM_DATA_RECORD_S));
    TEST_ASSERT_EQUAL(2, glb_ds1edit.anim_data.nb_records[hash]);
    TEST_ASSERT_NULL(glb_ds1edit.anim_data.block_pointer[0]);
    TEST_ASSERT_EQUAL(0, animdata_get_cof_info_quiet("ABCDEF12", &frames, &speed));
    TEST_ASSERT_EQUAL(17, frames); TEST_ASSERT_EQUAL(256, speed);
    TEST_ASSERT_EQUAL(0, animdata_get_cof_info_quiet("BACDEF12", &frames, &speed));
    TEST_ASSERT_EQUAL(31, frames); TEST_ASSERT_EQUAL(128, speed);
    TEST_ASSERT_EQUAL_UINT8(143, glb_ds1edit.anim_data.block_pointer[hash][0].flags[143]);
    TEST_ASSERT_EQUAL(0, animdata_get_cof_info_quiet("ZIQQQQ01", &frames, &speed));
    TEST_ASSERT_EQUAL(3, frames); TEST_ASSERT_EQUAL(0, speed);
}
static void hash_and_lookup_accept_case_and_documented_cof_extension(void)
{
    long frames, speed;
    unsigned hash = ('A'+'B'+'C'+'D'+'E'+'F'+'1'+'2') & 255;
    TEST_ASSERT_EQUAL(hash, animdata_hash_value("abcDEF12"));
    TEST_ASSERT_EQUAL(hash, animdata_hash_value("abcDEF12.COF"));
    animdata_load();
    TEST_ASSERT_EQUAL(0, animdata_get_cof_info_quiet("aBcDeF12", &frames, &speed));
    TEST_ASSERT_EQUAL(17, frames);
    TEST_ASSERT_EQUAL(0, animdata_get_cof_info_quiet("aBcDeF12.cOf", &frames, &speed));
    TEST_ASSERT_EQUAL(17, frames); TEST_ASSERT_EQUAL(256, speed);
}
static void misses_and_null_outputs_never_retain_old_values(void)
{
    long frames = 17, speed = 256;
    animdata_load();
    TEST_ASSERT_EQUAL(-1, animdata_get_cof_info_quiet("CAFEDB12", &frames, &speed));
    TEST_ASSERT_EQUAL(0, frames); TEST_ASSERT_EQUAL(0, speed);
    frames = speed = 99;
    TEST_ASSERT_EQUAL(-1, animdata_get_cof_info_quiet(NULL, &frames, &speed));
    TEST_ASSERT_EQUAL(0, frames); TEST_ASSERT_EQUAL(0, speed);
    speed = 99;
    TEST_ASSERT_EQUAL(-1, animdata_get_cof_info_quiet("ABCDEF12", NULL, &speed));
    TEST_ASSERT_EQUAL(0, speed);
}
static void actual_lookup_drives_millisecond_policy_and_reload(void)
{
    animdata_load();
    TEST_ASSERT_EQUAL(40, animdata_get_frame_delay_ms("ABCDEF12", 73));
    TEST_ASSERT_EQUAL(80, animdata_get_frame_delay_ms("BACDEF12", 73));
    TEST_ASSERT_EQUAL(73, animdata_get_frame_delay_ms("ZIQQQQ01", 73));
    TEST_ASSERT_EQUAL(73, animdata_get_frame_delay_ms("missing", 73));
    animdata_load();
    TEST_ASSERT_EQUAL(2, fetches);
    TEST_ASSERT_EQUAL(80, animdata_get_frame_delay_ms("BACDEF12", 73));
}
static void truncated_record_cannot_publish_pointers_or_leave_old_lookup_state(void)
{
    const unsigned char truncated[]={1,0,0,0,'A'};
    long frames=99,speed=99;
    animdata_load();
    override_bytes=truncated; override_length=sizeof truncated;
    animdata_load();
    TEST_ASSERT_NULL(glb_ds1edit.anim_data.buffer);
    TEST_ASSERT_EQUAL(0,glb_ds1edit.anim_data.buffer_size);
    TEST_ASSERT_EQUAL(-1,animdata_get_cof_info_quiet("ABCDEF12",&frames,&speed));
    TEST_ASSERT_EQUAL(0,frames); TEST_ASSERT_EQUAL(0,speed);
    override_bytes=NULL;
    animdata_load();
    TEST_ASSERT_EQUAL(0,animdata_get_cof_info_quiet("ABCDEF12",&frames,&speed));
    TEST_ASSERT_EQUAL(17,frames);
}
static void count_extremes_short_buckets_and_unidentified_tails_are_rejected(void)
{
    unsigned char data[1025]={0};
    const unsigned char counts[][4]={{255,255,255,255},{0,0,0,128},{255,255,255,127},{1,0,0,0}};
    size_t i;
    override_bytes=data;
    override_length=1024;
    animdata_load(); TEST_ASSERT_NOT_NULL(glb_ds1edit.anim_data.buffer);
    for (i=0;i<sizeof counts/sizeof counts[0];++i)
    {
        memcpy(data,counts[i],4); animdata_load();
        TEST_ASSERT_NULL(glb_ds1edit.anim_data.buffer);
        TEST_ASSERT_EQUAL(0,glb_ds1edit.anim_data.buffer_size);
    }
    memset(data,0,sizeof data);
    override_length=1023; animdata_load(); TEST_ASSERT_NULL(glb_ds1edit.anim_data.buffer);
    override_length=1025; animdata_load(); TEST_ASSERT_NULL(glb_ds1edit.anim_data.buffer);
    override_length=1024; animdata_load(); TEST_ASSERT_NOT_NULL(glb_ds1edit.anim_data.buffer);
}
static void every_truncated_fixture_prefix_leaves_no_partial_lookup_table(void)
{
    FILE *in=fopen(ANIMDATA_FIXTURE_PATH,"rb");
    unsigned char data[1504];
    long length;
    int bucket;
    TEST_ASSERT_NOT_NULL(in);
    TEST_ASSERT_EQUAL(sizeof data,fread(data,1,sizeof data,in)); fclose(in);
    override_bytes=data;
    for (length=1;length<(long)sizeof data;++length)
    {
        override_length=length; animdata_load();
        TEST_ASSERT_NULL(glb_ds1edit.anim_data.buffer);
        for (bucket=0;bucket<256;++bucket)
        {
            TEST_ASSERT_NULL(glb_ds1edit.anim_data.block_pointer[bucket]);
            TEST_ASSERT_EQUAL(0,glb_ds1edit.anim_data.nb_records[bucket]);
        }
    }
    override_length=sizeof data; animdata_load();
    TEST_ASSERT_NOT_NULL(glb_ds1edit.anim_data.buffer);
}
int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(real_load_indexes_empty_and_colliding_buckets);
    RUN_TEST(hash_and_lookup_accept_case_and_documented_cof_extension);
    RUN_TEST(misses_and_null_outputs_never_retain_old_values);
    RUN_TEST(actual_lookup_drives_millisecond_policy_and_reload);
    RUN_TEST(truncated_record_cannot_publish_pointers_or_leave_old_lookup_state);
    RUN_TEST(count_extremes_short_buckets_and_unidentified_tails_are_rejected);
    RUN_TEST(every_truncated_fixture_prefix_leaves_no_partial_lookup_table);
    return UNITY_END();
}
