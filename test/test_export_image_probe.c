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
#include "core/apng_writer.h"
#include "core/asset_export.h"
#include <allegro5/allegro_image.h>
void test_asset_export_stub_reset(void);
#if defined(_M_IX86) || defined(__i386__)
#define PROBE_ARCH "x86"
#elif defined(_M_ARM64) || defined(__aarch64__)
#define PROBE_ARCH "arm64"
#elif defined(_M_X64) || defined(__x86_64__)
#define PROBE_ARCH "x86_64"
#else
#define PROBE_ARCH "unknown"
#endif
static void pixels(unsigned char *frame,int index)
{
    memset(frame,0,24);
    frame[4]=(unsigned char)(40+index*60); frame[5]=17; frame[6]=90; frame[7]=(unsigned char)(index==1?128:255);
    frame[20]=9; frame[21]=(unsigned char)(240-index*50); frame[22]=7; frame[23]=255;
}
int main(int argc,char **argv)
{
    char path[4096]; unsigned char frame[24]; APNG_WRITER_S *writer; int f,ok=1,underfill;
    static const int delays[3][2]={{1,25},{75,1000},{3,0}};
    if(argc==2 && !strcmp(argv[1],"--build-info"))
        return printf("{\"compiler\":\"%s %s\",\"configuration\":\"%s\","
            "\"platform\":\"%s-%s\",\"source_digest\":\"%s\"}\n",
            PROBE_COMPILER_ID,PROBE_COMPILER_VERSION,PROBE_CONFIG,
            PROBE_SYSTEM,PROBE_ARCH,PROBE_SOURCE_DIGEST)<0?1:0;
    if(argc!=3 || (strcmp(argv[1],"emit") && strcmp(argv[1],"emit-underfill"))) return 2;
    underfill=!strcmp(argv[1],"emit-underfill");
    if(make_directory(argv[2])) return 2;
    if(snprintf(path,sizeof path,"%s/animation.png",argv[2])>=(int)sizeof path) return 2;
    writer=apng_writer_open(path,3,2,3,0); if(!writer) return 1;
    for(f=0;f<(underfill?1:3);++f) {
        pixels(frame,f);
        if(!apng_writer_write_frame(writer,frame,delays[f][0],delays[f][1])) ok=0;
    }
    if(!apng_writer_close(writer)) ok=0;
    if(!ok || underfill) return 1;
    if(snprintf(path,sizeof path,"%s/single.png",argv[2])>=(int)sizeof path) return 2;
    writer=apng_writer_open(path,3,2,1,0); if(!writer) return 1;
    pixels(frame,2);
    if(!apng_writer_write_frame(writer,frame,0,100)) ok=0;
    if(!apng_writer_close(writer)) ok=0;
    if(ok) {
        unsigned char dc6[63]={0},multi[512]; RGBA_PALETTE palette;
        FILE *input; size_t length=0; int index;
        test_asset_export_stub_reset(); memset(&palette,0,sizeof palette);
        for(index=1;index<256;++index) {
            palette.colors[index].r=palette.colors[index].g=palette.colors[index].b=(unsigned char)index;
            palette.colors[index].a=255;
        }
        palette.colors[42].r=21; palette.colors[42].g=117; palette.colors[42].b=203; palette.colors[42].a=255;
        if(!al_init()) return 1;
        if(!al_init_image_addon()) { al_uninstall_system(); return 1; }
        al_set_new_bitmap_flags(ALLEGRO_MEMORY_BITMAP); a5_current_palette=&palette;
        dc6[0]=6; dc6[4]=1; dc6[16]=dc6[20]=1; dc6[24]=28;
        dc6[32]=dc6[36]=1; dc6[56]=3; dc6[60]=1; dc6[61]=42; dc6[62]=0x80;
        ok=asset_export_dc6_buffer_png("tiny.dc6",dc6,sizeof dc6,argv[2])==1;
        input=fopen(DC6_FIXTURE_PATH,"rb");
        if(!input) ok=0;
        else {
            length=fread(multi,1,sizeof multi,input);
            if(ferror(input) || fgetc(input)!=EOF) ok=0;
            if(fclose(input)) ok=0;
        }
        if(ok) ok=asset_export_dc6_buffer_png("multi.dc6",multi,(long)length,argv[2])==4;
        input=fopen(DCC_DELTA_FIXTURE_PATH,"rb");
        if(!input) ok=0;
        else {
            length=fread(multi,1,sizeof multi,input);
            if(ferror(input) || fgetc(input)!=EOF) ok=0;
            if(fclose(input)) ok=0;
        }
        if(ok) ok=asset_export_dcc_buffer_png("delta.dcc",multi,(long)length,argv[2])==3;
        a5_current_palette=NULL; al_uninstall_system();
    }
    return ok?0:1;
}
