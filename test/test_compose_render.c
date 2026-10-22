#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "unity.h"
#include "structs.h"
#include "core/compose_render.h"
#include "core/compose_cof.h"
#include "core/build_info.h"

GLB_DS1EDIT_S glb_ds1edit;
static RGBA_PALETTE palette;
static COMPOSE_RENDER_PARAMS_S params;
static COMPOSE_RENDER_RESULT_S output;
static unsigned char cof_bytes[56],sprites[2][256];
static int present[2],sprite_lengths[2],fetches[16],offset_tr,malformed,extra_component;
static void word(unsigned char *bytes,int offset,uint32_t value)
{ int b; for(b=0;b<4;++b) bytes[offset+b]=(unsigned char)(value>>(8*b)); }
static int copy_bytes(char **buffer,long *length,const void *source,int size)
{ *buffer=malloc((size_t)size); TEST_ASSERT_NOT_NULL(*buffer); memcpy(*buffer,source,(size_t)size); *length=size; return 0; }
int misc_load_mpq_file(char *name,char **buffer,long *length,int verbose)
{
    int slot=-1; (void)verbose; *buffer=NULL; *length=0;
    if(strstr(name,"\\COF\\") || strstr(name,"\\cof\\")) return copy_bytes(buffer,length,cof_bytes,sizeof cof_bytes);
    if(strstr(name,"\\HD\\")) slot=0;
    else if(strstr(name,"\\TR\\")) slot=1;
    else { ++fetches[2]; if(extra_component && strstr(name,".dc6")) return copy_bytes(buffer,length,sprites[0],sprite_lengths[0]); return -1; }
    ++fetches[slot];
    if(!present[slot] || !strstr(name,".dc6")) return -1;
    return copy_bytes(buffer,length,sprites[slot],sprite_lengths[slot]);
}
void anim_build_layer_cache(LAY_INF_S *layer) { (void)layer; abort(); }
void ds1edit_error(const char *message) { fprintf(stderr,"%s\n",message); abort(); }
static void sprite(int slot)
{
    unsigned char *bytes=sprites[slot]; int f,position=40;
    memset(bytes,0,256); word(bytes,0,6); word(bytes,4,1); word(bytes,16,2); word(bytes,20,2);
    for(f=0;f<4;++f) {
        unsigned char *payload=bytes+position+32;
        word(bytes,24+f*4,(uint32_t)position); word(bytes,position+4,2); word(bytes,position+8,2);
        word(bytes,position+12,(uint32_t)(slot && offset_tr?-1:-2));
        word(bytes,position+16,(uint32_t)(slot && offset_tr?0:-1)); word(bytes,position+28,8);
        payload[0]=2; payload[1]=payload[2]=(unsigned char)(slot?22:11); payload[3]=0x80;
        payload[4]=2; payload[5]=payload[6]=(unsigned char)(slot?22:11); payload[7]=0x80;
        if(malformed) payload[0]=3;
        position+=40;
    }
    sprite_lengths[slot]=position;
}
void setUp(void)
{
    static const unsigned char priority[]={0,1,1,0,1,0,0,1}; int i;
    TEST_ASSERT_TRUE(al_init()); al_set_new_bitmap_flags(ALLEGRO_MEMORY_BITMAP);
    memset(&palette,0,sizeof palette);
    palette.colors[11].r=240; palette.colors[11].a=255;
    palette.colors[22].b=220; palette.colors[22].a=255; a5_current_palette=&palette;
    memset(&params,0,sizeof params); memset(&output,0,sizeof output); memset(cof_bytes,0,sizeof cof_bytes);
    params.base="data\\global\\chars"; params.token="ZZ"; params.mode="NU"; params.wclass="HTH"; params.skin="LIT";
    cof_bytes[0]=2; cof_bytes[1]=2; cof_bytes[2]=2; cof_bytes[3]=20;
    cof_bytes[28]=0; cof_bytes[37]=1; memcpy(cof_bytes+48,priority,sizeof priority);
    for(i=0;i<2;++i) present[i]=1;
    offset_tr=malformed=extra_component=0; memset(fetches,0,sizeof fetches);
    sprite(0); sprite(1);
}
void tearDown(void) { compose_render_free(&output); a5_current_palette=NULL; al_uninstall_system(); }
static void pixel(int f,int x,int y,int index)
{
    unsigned char expected[4]={0};
    if(index) { expected[0]=palette.colors[index].r; expected[2]=palette.colors[index].b; expected[3]=palette.colors[index].a; }
    TEST_ASSERT_EQUAL_MEMORY(expected,output.frames[f]+((size_t)y*output.width+x)*4,4);
}
static void real_composition_changes_overlap_priority_by_frame_and_direction(void)
{
    COMPOSE_COF_S cof;
    TEST_ASSERT_EQUAL(1,compose_cof_parse(cof_bytes,sizeof cof_bytes,&cof));
    TEST_ASSERT_EQUAL(1,compose_cof_priority_at(&cof,0,0,1));
    TEST_ASSERT_EQUAL(0,compose_cof_priority_at(&cof,0,1,1)); compose_cof_free(&cof);
    TEST_ASSERT_EQUAL(1,compose_render(&params,&output));
    TEST_ASSERT_EQUAL(2,output.width); TEST_ASSERT_EQUAL(2,output.height); TEST_ASSERT_EQUAL(2,output.frame_count);
    pixel(0,0,0,22); pixel(1,1,1,11);
    TEST_ASSERT_EQUAL(2,fetches[0]); TEST_ASSERT_EQUAL(2,fetches[1]);
    compose_render_free(&output); params.direction=1;
    TEST_ASSERT_EQUAL(1,compose_render(&params,&output)); pixel(0,0,0,11); pixel(1,1,1,22);
}
static void signed_layer_origins_create_exact_union_and_transparent_borders(void)
{
    offset_tr=1; sprite(1);
    TEST_ASSERT_EQUAL(1,compose_render(&params,&output));
    TEST_ASSERT_EQUAL(3,output.width); TEST_ASSERT_EQUAL(3,output.height);
    pixel(0,0,0,11); pixel(0,1,1,22); pixel(0,2,2,22); pixel(0,0,2,0); pixel(1,1,1,11);
}
static void absent_optional_component_and_no_loadable_component_are_distinct(void)
{
    present[1]=0; TEST_ASSERT_EQUAL(1,compose_render(&params,&output)); pixel(0,0,0,11);
    compose_render_free(&output); present[0]=0;
    TEST_ASSERT_EQUAL(0,compose_render(&params,&output)); TEST_ASSERT_NULL(output.frames); TEST_ASSERT_EQUAL(0,output.frame_count);
}
static void current_palette_is_used_without_swapping_channels_or_dropping_alpha(void)
{
    palette.colors[22].r=17; palette.colors[22].b=91; palette.colors[22].a=128;
    TEST_ASSERT_EQUAL(1,compose_render(&params,&output)); pixel(0,0,0,22);
}
static void malformed_dc6_component_cannot_become_a_successful_empty_animation(void)
{
    present[1]=0; malformed=1; sprite(0);
    TEST_ASSERT_EQUAL(0,compose_render(&params,&output)); TEST_ASSERT_NULL(output.frames);
}
static void undeclared_components_are_not_loaded_or_allowed_to_expand_the_canvas(void)
{
    extra_component=1; TEST_ASSERT_EQUAL(1,compose_render(&params,&output));
    TEST_ASSERT_EQUAL(0,fetches[2]);
}
int main(int argc,char **argv)
{
    if(argc==2 && !strcmp(argv[1],"--build-info")) return ds1edit_print_build_info();
    UNITY_BEGIN();
    RUN_TEST(real_composition_changes_overlap_priority_by_frame_and_direction);
    RUN_TEST(signed_layer_origins_create_exact_union_and_transparent_borders);
    RUN_TEST(absent_optional_component_and_no_loadable_component_are_distinct);
    RUN_TEST(current_palette_is_used_without_swapping_channels_or_dropping_alpha);
    RUN_TEST(malformed_dc6_component_cannot_become_a_successful_empty_animation);
    RUN_TEST(undeclared_components_are_not_loaded_or_allowed_to_expand_the_canvas);
    return UNITY_END();
}
