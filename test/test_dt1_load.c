/* Authored bytes pass through the production DT1 loader and both pixel paths.
 * Only the archive transport and fatal UI reporting are replaced. */
#include <stdlib.h>
#include <string.h>
#include "unity/unity.h"
#include "structs.h"
#include "core/dt1.h"
#include "core/rgba_cache.h"

static unsigned char bytes[2048];
static long byte_count;
static RGBA_PALETTE palette;
static int fetches;
GLB_DS1EDIT_S glb_ds1edit;
static DT1_S tilesets[DT1_MAX];
DT1_S *glb_dt1=tilesets;
static void u32(int offset, uint32_t value)
{ int b; for (b=0;b<4;++b) bytes[offset+b]=(unsigned char)(value>>(8*b)); }
static void u16(int offset, uint16_t value)
{ bytes[offset]=(unsigned char)value; bytes[offset+1]=(unsigned char)(value>>8); }
int misc_load_mpq_file(char *name,char **buffer,long *length,int output)
{
    (void)name; (void)output; ++fetches;
    *buffer=malloc((size_t)byte_count); memcpy(*buffer,bytes,(size_t)byte_count);
    *length=byte_count; return 0;
}
int mod_load_in_mem(char *directory,char *name,void **buffer,long *length)
{ (void)directory; return misc_load_mpq_file(name,(char **)buffer,length,0); }
void ds1edit_error(const char *message)
{ fprintf(stderr,"unexpected fatal DT1 error: %s\n",message); abort(); }
void setUp(void)
{
    int i;
    memset(bytes,0,sizeof bytes); memset(tilesets,0,sizeof tilesets);
    memset(&glb_ds1edit,0,sizeof glb_ds1edit); glb_ds1edit.cmd_line.no_vis_debug=TRUE;
    TEST_ASSERT_TRUE(al_init()); al_set_new_bitmap_flags(ALLEGRO_MEMORY_BITMAP);
    memset(&palette,0,sizeof palette);
    for(i=1;i<256;++i) { palette.colors[i].r=(uint8_t)i; palette.colors[i].a=255; }
    palette.colors[22]=palette.colors[11]; a5_current_palette=&palette; fetches=0;
    u32(0,7); u32(4,6); u32(268,3); u32(272,276);
    for(i=0;i<3;++i) {
        int block=276+96*i, sub=564+276*i;
        u16(block+4,65530); bytes[block+6]=17; bytes[block+7]=(unsigned char)(i==2);
        u32(block+8,(uint32_t)-80); u32(block+12,32);
        u32(block+20,i==1?15:0); u32(block+24,12); u32(block+28,34);
        u32(block+32,(uint32_t)(i+1)); bytes[block+40]=1; bytes[block+64]=128;
        u32(block+72,(uint32_t)sub); u32(block+76,276); u32(block+80,1);
        u16(sub+8,(uint16_t)(i==0?1:0x1001)); u32(sub+16,20);
        if(i==0) { u16(sub+10,256); memset(bytes+sub+20,11,256); }
        else { u16(sub+10,6); bytes[sub+20]=1; bytes[sub+21]=2;
               bytes[sub+22]=11; bytes[sub+23]=22; /* row terminator is 0,0 */ }
    }
    byte_count=1392;
}
void tearDown(void)
{ int i; for(i=0;i<DT1_MAX;++i) if(glb_dt1[i].name[0]) dt1_free(i); al_uninstall_system(); }
static int load(void) { return dt1_add("authored\\tile.dt1"); }
static void actual_loader_preserves_metadata_variants_and_raw_indices(void)
{
    int slot=load(); BLOCK_S *blocks; CACHED_TILE *tile; unsigned char r,g,b,a;
    TEST_ASSERT_EQUAL(0,slot); TEST_ASSERT_EQUAL(3,glb_dt1[slot].block_num);
    blocks=glb_dt1[slot].bh_buffer;
    TEST_ASSERT_EQUAL(65530,blocks[0].roof_y); TEST_ASSERT_EQUAL(17,blocks[0].sound);
    TEST_ASSERT_EQUAL(12,blocks[1].main_index); TEST_ASSERT_EQUAL(34,blocks[1].sub_index);
    TEST_ASSERT_EQUAL(15,blocks[1].orientation); TEST_ASSERT_EQUAL(1,blocks[2].animated);
    TEST_ASSERT_EQUAL(3,blocks[2].rarity);
    TEST_ASSERT_EQUAL_UINT8(1,blocks[0].sub_tiles_flags[20]);
    TEST_ASSERT_EQUAL_UINT8(128,blocks[0].sub_tiles_flags[4]);
    tile=glb_dt1[slot].block_cache[ZM_11][0]; TEST_ASSERT_NOT_NULL(tile);
    TEST_ASSERT_EQUAL(32,tile->width); TEST_ASSERT_EQUAL(80,tile->height);
    TEST_ASSERT_EQUAL_UINT8(0,tile->indices[0]); TEST_ASSERT_EQUAL_UINT8(11,tile->indices[14]);
    TEST_ASSERT_EQUAL_UINT8(11,tile->indices[7*32+31]);
    tile=glb_dt1[slot].block_cache[ZM_11][1];
    TEST_ASSERT_EQUAL_UINT8(11,tile->indices[1]); TEST_ASSERT_EQUAL_UINT8(22,tile->indices[2]);
    al_unmap_rgba(al_get_pixel(glb_dt1[slot].block_zoom[ZM_11][1],2,0),&r,&g,&b,&a);
    TEST_ASSERT_EQUAL_UINT8(11,r); TEST_ASSERT_EQUAL_UINT8(255,a);
    TEST_ASSERT_NULL(glb_dt1[slot].buffer); /* returned caches survive the input bytes */
}
static void shared_tileset_references_survive_map_switch_and_release(void)
{
    int slot=load(); TEST_ASSERT_EQUAL(slot,load()); TEST_ASSERT_EQUAL(1,fetches);
    TEST_ASSERT_EQUAL(2,glb_dt1[slot].ds1_usage);
    dt1_retain_loaded(); TEST_ASSERT_EQUAL(3,glb_dt1[slot].ds1_usage);
    TEST_ASSERT_EQUAL(0,dt1_del(slot)); TEST_ASSERT_EQUAL(0,dt1_del(slot));
    TEST_ASSERT_NOT_NULL(glb_dt1[slot].block_cache[ZM_11]);
    dt1_release_retained(); TEST_ASSERT_EQUAL(0,glb_dt1[slot].ds1_usage);
    TEST_ASSERT_EQUAL_STRING("",glb_dt1[slot].name);
}
static void truncated_fixed_header_is_rejected_without_publishing_a_tileset(void)
{
    byte_count=275; TEST_ASSERT_EQUAL(-1,load());
    TEST_ASSERT_EQUAL(0,glb_dt1[0].ds1_usage); TEST_ASSERT_NULL(glb_dt1[0].buffer);
}
static void out_of_file_subtile_offset_is_rejected_before_drawing(void)
{
    u32(276+72,0x70000000); TEST_ASSERT_EQUAL(-1,load());
    TEST_ASSERT_EQUAL(0,glb_dt1[0].ds1_usage); TEST_ASSERT_NULL(glb_dt1[0].bh_buffer);
}
static void payload_lengths_and_relative_offsets_are_checked_before_drawing(void)
{
    u32(564+16,0x7fffffff); TEST_ASSERT_EQUAL(-1,load());
    u32(564+16,20); u32(276+80,100); TEST_ASSERT_EQUAL(-1,load());
    u32(276+80,1); u32(276+76,200); TEST_ASSERT_EQUAL(-1,load());
    u32(276+76,276); u32(564+16,19); TEST_ASSERT_EQUAL(-1,load());
}
static void malformed_rle_and_excessive_canvas_are_rejected_before_allocation(void)
{
    u16(840+10,3); TEST_ASSERT_EQUAL(-1,load()); /* literal claims two bytes, only one remains */
    u16(840+10,6); u32(276+12,0x7fffffff); TEST_ASSERT_EQUAL(-1,load());
    u32(276+12,32); u32(276+8,0x80000000); u32(276+20,1);
    TEST_ASSERT_EQUAL(-1,load());
}
int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(actual_loader_preserves_metadata_variants_and_raw_indices);
    RUN_TEST(shared_tileset_references_survive_map_switch_and_release);
    RUN_TEST(truncated_fixed_header_is_rejected_without_publishing_a_tileset);
    RUN_TEST(out_of_file_subtile_offset_is_rejected_before_drawing);
    RUN_TEST(payload_lengths_and_relative_offsets_are_checked_before_drawing);
    RUN_TEST(malformed_rle_and_excessive_canvas_are_rejected_before_allocation);
    return UNITY_END();
}
