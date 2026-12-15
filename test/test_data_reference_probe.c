/* Byte transport only; parsing and lookup use the production code. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "structs.h"
#include "core/animdata.h"
#include "core/compose_cof.h"

GLB_DS1EDIT_S glb_ds1edit;
static const unsigned char *input;
static long input_length;

int misc_load_mpq_file(char *name,char **out,long *length,int output)
{
    (void)name; (void)output;
    *out=malloc(input_length?(size_t)input_length:1); *length=0;
    if (!*out) return -1;
    if(input_length) memcpy(*out,input,(size_t)input_length);
    *length=input_length; return 0;
}
#if defined(_M_IX86) || defined(__i386__)
#define PROBE_ARCH "x86"
#elif defined(_M_ARM64) || defined(__aarch64__)
#define PROBE_ARCH "arm64"
#elif defined(_M_X64) || defined(__x86_64__)
#define PROBE_ARCH "x86_64"
#else
#define PROBE_ARCH "unknown"
#endif

int main(int argc,char **argv)
{
    unsigned char *data=NULL;
    FILE *in=NULL,*out=NULL;
    COMPOSE_COF_S cof;
    const char *kind;
    int result=2,i,records=0,ok;
    memset(&cof,0,sizeof cof);
    if(argc==2 && !strcmp(argv[1],"--build-info"))
        return printf("{\"compiler\":\"%s %s\",\"configuration\":\"%s\",\"platform\":\"%s-%s\",\"source_digest\":\"%s\"}\n",
            PROBE_COMPILER_ID,PROBE_COMPILER_VERSION,PROBE_CONFIG,PROBE_SYSTEM,PROBE_ARCH,PROBE_SOURCE_DIGEST)<0?1:0;
    if(argc!=8 || strcmp(argv[1],"parse") || strcmp(argv[2],"--kind") || strcmp(argv[4],"--input") || strcmp(argv[6],"--out")) goto done;
    kind=argv[3]; if(strcmp(kind,"cof") && strcmp(kind,"animdata")) goto done;
    in=fopen(argv[5],"rb"); if(!in) goto done;
    if(fseek(in,0,SEEK_END) || (input_length=ftell(in))<0 || input_length>1024*1024 || fseek(in,0,SEEK_SET)) goto done;
    data=malloc(input_length?(size_t)input_length:1); if(!data) goto done;
    if(fread(data,1,(size_t)input_length,in)!=(size_t)input_length) goto done;
    fclose(in); in=NULL; input=data;
    if(!strcmp(kind,"cof")) { if(!compose_cof_parse(data,input_length,&cof)) goto done; }
    else {
        animdata_load(); if(!glb_ds1edit.anim_data.buffer) goto done;
        for(i=0;i<256;++i) records+=glb_ds1edit.anim_data.nb_records[i];
    }
    out=fopen(argv[7],"wx"); if(!out) goto done;
    if(!strcmp(kind,"cof")) ok=fprintf(out,"{\"schema\":\"ds1edit.data-parse/1\",\"kind\":\"cof\",\"layers\":%d,\"frames\":%d,\"directions\":%d,\"priority_len\":%ld}\n",
        cof.layer_count,cof.frames_per_dir,cof.direction_count,cof.priority_len)>0;
    else ok=fprintf(out,"{\"schema\":\"ds1edit.data-parse/1\",\"kind\":\"animdata\",\"buckets\":256,\"records\":%d}\n",records)>0;
    if(fclose(out)) ok=0;
    out=NULL; result=ok?0:2;
done:
    if(in) fclose(in);
    if(out) fclose(out);
    compose_cof_free(&cof); free(glb_ds1edit.anim_data.buffer); free(data);
    if(result) fprintf(stderr,"data probe rejected input/request/output\n");
    return result;
}
