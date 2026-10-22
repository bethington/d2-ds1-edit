/* Observation adapter for the real production decoders. No inverse palette
 * conversion, game DLL invocation, or second decoder is present here. */
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <direct.h>
#define make_directory(path) _mkdir(path)
#else
#include <sys/stat.h>
#define make_directory(path) mkdir(path,0700)
#endif
#include "structs.h"
#include "core/dcc.h"
#include "core/dc6.h"
#include "core/dt1.h"
#include "core/index_frame.h"

GLB_DS1EDIT_S glb_ds1edit;
static DT1_S tilesets[DT1_MAX];
DT1_S *glb_dt1=tilesets;
static const unsigned char *input_bytes;
static size_t input_length;
static RGBA_PALETTE palette;

#if defined(_M_IX86) || defined(__i386__)
#define PROBE_ARCH "x86"
#elif defined(_M_ARM64) || defined(__aarch64__)
#define PROBE_ARCH "arm64"
#elif defined(_M_X64) || defined(__x86_64__)
#define PROBE_ARCH "x86_64"
#else
#define PROBE_ARCH "unknown"
#endif

void ds1edit_error(const char *message)
{ fprintf(stderr,"%s\n",message); exit(2); }
/* The probe calls dc6_decode_indices, never animation publication. */
void anim_build_layer_cache(LAY_INF_S *layer)
{ (void)layer; ds1edit_error("animation publication is outside the indexed decoder probe"); }
int misc_load_mpq_file(char *name,char **buffer,long *length,int output)
{
    (void)name; (void)output;
    *buffer=malloc(input_length); *length=0;
    if(!*buffer) return -1;
    memcpy(*buffer,input_bytes,input_length); *length=(long)input_length; return 0;
}
int mod_load_in_mem(char *directory,char *name,void **buffer,long *length)
{
    char *loaded=NULL; int result;
    (void)directory;
    result=misc_load_mpq_file(name,&loaded,length,0); *buffer=loaded; return result;
}
static int write_file(const char *directory,const char *name,const void *data,size_t length)
{
    char path[4096]; FILE *out; int result;
    if(snprintf(path,sizeof path,"%s/%s",directory,name)>=(int)sizeof path) return 0;
    out=fopen(path,"wbx"); if(!out) return 0;
    result=fwrite(data,1,length,out)==length;
    if(fclose(out)) result=0;
    return result;
}
static int load_input(const char *path,unsigned char **data)
{
    FILE *in=fopen(path,"rb"); long length; int result=0;
    *data=NULL; if(!in) return 0;
    if(fseek(in,0,SEEK_END) || (length=ftell(in))<=0 || length>128*1024*1024 || fseek(in,0,SEEK_SET)) goto done;
    *data=malloc((size_t)length); if(!*data) goto done;
    if(fread(*data,1,(size_t)length,in)!=(size_t)length) goto done;
    input_bytes=*data; input_length=(size_t)length; result=1;
done:
    fclose(in); if(!result) { free(*data); *data=NULL; } return result;
}
int main(int argc,char **argv)
{
    const char *kind=NULL,*path=NULL,*directory=NULL;
    unsigned char *data=NULL;
    DS1EDIT_INDEX_FRAME *frames=NULL;
    size_t count=0,f;
    int direction=-1,slot=-1,status=2,i,initialized=0;
    char error[512]={0},manifest_path[4096]; FILE *manifest=NULL;
    if(argc==2 && !strcmp(argv[1],"--build-info"))
        return printf("{\"compiler\":\"%s %s\",\"configuration\":\"%s\","
            "\"platform\":\"%s-%s\",\"source_digest\":\"%s\"}\n",
            PROBE_COMPILER_ID,PROBE_COMPILER_VERSION,PROBE_CONFIG,
            PROBE_SYSTEM,PROBE_ARCH,PROBE_SOURCE_DIGEST)<0?1:0;
    if(argc!=10 || strcmp(argv[1],"decode")) return 2;
    for(i=2;i<argc;i+=2) {
        if(!strcmp(argv[i],"--kind") && !kind) kind=argv[i+1];
        else if(!strcmp(argv[i],"--input") && !path) path=argv[i+1];
        else if(!strcmp(argv[i],"--out-dir") && !directory) directory=argv[i+1];
        else if(!strcmp(argv[i],"--direction") && direction==-1) {
            char *end; long value; errno=0; value=strtol(argv[i+1],&end,10);
            if(errno || !argv[i+1][0] || *end || value<0 || value>31) return 2;
            direction=(int)value;
        } else return 2;
    }
    if(!kind || !path || !directory || direction<0 ||
       (strcmp(kind,"dt1") && strcmp(kind,"dcc") && strcmp(kind,"dc6"))) return 2;
    if(!load_input(path,&data)) goto done;
    if(!al_init()) goto done;
    initialized=1; al_set_new_bitmap_flags(ALLEGRO_MEMORY_BITMAP);
    for(i=1;i<256;++i) { palette.colors[i].r=(uint8_t)i; palette.colors[i].a=255; }
    a5_current_palette=&palette; glb_ds1edit.cmd_line.no_vis_debug=TRUE;
    if(!strcmp(kind,"dcc")) {
        if(!dcc_decode_indices(data,input_length,direction,&frames,&count,error,sizeof error)) goto done;
    } else if(!strcmp(kind,"dc6")) {
        if(!dc6_decode_indices(data,input_length,direction,&frames,&count,error,sizeof error)) goto done;
    } else {
        if(direction!=0 || (slot=dt1_add("probe.dt1"))<0) goto done;
        count=(size_t)glb_dt1[slot].block_num;
    }
    if(!count || make_directory(directory)) goto done; /* exclusive run; no stale frame acceptance */
    if(snprintf(manifest_path,sizeof manifest_path,"%s/frames.json",directory)>=(int)sizeof manifest_path) goto done;
    manifest=fopen(manifest_path,"wx"); if(!manifest) goto done;
    fprintf(manifest,"{\"schema\":\"ds1edit.index-frames/1\",\"kind\":\"%s\","
        "\"rows\":\"top-down\",\"transparency\":\"index-0\","
        "\"origin_space\":\"%s\",\"frames\":[",kind,
        slot>=0?"subtile coordinates before bitmap y adjustment":"source frame coordinates");
    for(f=0;f<count;++f) {
        DS1EDIT_INDEX_FRAME observation,*frame;
        BLOCK_S *block=NULL; char name[64];
        memset(&observation,0,sizeof observation);
        if(slot>=0) {
            CACHED_TILE *tile=glb_dt1[slot].block_cache[ZM_11][f];
            block=&((BLOCK_S *)glb_dt1[slot].bh_buffer)[f];
            if(tile) { observation.width=observation.stride=tile->width; observation.height=tile->height;
                observation.pixels=tile->indices; observation.pixels_len=(size_t)tile->width*tile->height; }
            observation.frame=(int32_t)f;
            observation.origin_y=block->orientation==0 || block->orientation==15?0:
                block->orientation<15?-observation.height:-96;
            frame=&observation;
        } else frame=&frames[f];
        if(f) fputc(',',manifest);
        fprintf(manifest,"{\"width\":%d,\"height\":%d,\"stride\":%d,\"origin_x\":%d,\"origin_y\":%d,"
            "\"frame\":%d,\"direction\":%d,\"source_flags\":%u,\"pixels_len\":%zu,",
            frame->width,frame->height,frame->stride,frame->origin_x,frame->origin_y,
            frame->frame,frame->direction,(unsigned)frame->source_flags,frame->pixels_len);
        snprintf(name,sizeof name,"frame-%04zu.indices",f);
        if(!write_file(directory,name,frame->pixels,frame->pixels_len)) goto done;
        fprintf(manifest,"\"pixels\":\"%s\",\"write_mask\":",name);
        if(frame->write_mask) {
            snprintf(name,sizeof name,"frame-%04zu.mask",f);
            if(!write_file(directory,name,frame->write_mask,frame->pixels_len)) goto done;
            fprintf(manifest,"\"%s\"",name);
        } else fputs("null",manifest); /* DT1 cache does not observe literal-zero vs skip writes. */
        if(block) fprintf(manifest,",\"dt1\":{\"orientation\":%ld,\"main_index\":%ld,\"sub_index\":%ld,"
            "\"rarity\":%ld,\"animated\":%u,\"roof_y\":%u}",block->orientation,block->main_index,
            block->sub_index,block->rarity,(unsigned)block->animated,(unsigned)block->roof_y);
        fputc('}',manifest);
    }
    fputs("]}\n",manifest);
    if(ferror(manifest)) goto done;
    if(fclose(manifest)) { manifest=NULL; goto done; }
    manifest=NULL; status=0;
done:
    if(manifest) fclose(manifest);
    if(status) fprintf(stderr,"visual probe failed: %s\n",error[0]?error:"invalid request, input, runtime or output");
    ds1edit_index_frames_free(frames,count);
    if(slot>=0) dt1_free(slot);
    free(data); if(initialized) al_uninstall_system(); return status;
}
