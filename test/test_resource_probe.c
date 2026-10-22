/* Actual install discovery, ordered archive lookup and MPQ decompression.
 * Called only by the explicit local corpus lane, from an owned output CWD. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "structs.h"
#include "misc.h"
#include "core/d2install.h"
#include "mpq/MpqView.h"

CONFIG_S glb_config;
GLB_DS1EDIT_S glb_ds1edit;
GLB_MPQ_S glb_mpq_struct[MAX_MPQ_FILE];
char **glb_txt_req_ptr[RQ_MAX];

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
{ fprintf(stderr, "%s\n", message); exit(2); }

int main(int argc, char **argv)
{
    int slot, selected = -1, entry, status = 0;
    char *buffer = NULL;
    long length = 0;
    FILE *out;
    if (argc == 2 && !strcmp(argv[1], "--build-info"))
        return printf("{\"compiler\":\"%s %s\",\"configuration\":\"%s\","
                      "\"platform\":\"%s-%s\",\"source_digest\":\"%s\"}\n",
                      PROBE_COMPILER_ID, PROBE_COMPILER_VERSION, PROBE_CONFIG,
                      PROBE_SYSTEM, PROBE_ARCH, PROBE_SOURCE_DIGEST) < 0 ? 1 : 0;
    if ((argc != 5 && argc != 6) || strcmp(argv[1], "dump")) return 2;
    if (argc == 6)
    {
        char *end;
        long value = strtol(argv[5], &end, 10);
        if (*end || value < 0 || value >= MAX_MPQ_FILE) return 2;
        selected = (int)value;
    }
    glb_config.d2_install = argv[2];
    if (d2install_resolve_mpqs() != MAX_MPQ_FILE) status = 3;
    for (slot = 0; !status && slot < MAX_MPQ_FILE; ++slot)
    {
        if (strlen(glb_config.mpq_file[slot]) >= sizeof glb_mpq_struct[slot].file_name)
        { status = 3; break; }
        if (selected >= 0 && slot != selected) continue;
        glb_mpq = &glb_mpq_struct[slot];
        mpq_batch_open(glb_config.mpq_file[slot]);
    }
    if (!status)
    {
        entry = misc_load_mpq_file(argv[3], &buffer, &length, 0);
        if (entry == -1 || buffer == NULL || length < 0) status = 3;
        else
        {
            slot = (int)(glb_mpq - glb_mpq_struct);
            /* Exclusive output: stale/foreign payloads cannot be overwritten. */
            out = fopen(argv[4], "wbx");
            if (!out) status = 4;
            else
            {
                if (fwrite(buffer, 1, (size_t)length, out) != (size_t)length) status = 4;
                if (fclose(out) != 0) status = 4;
            }
            if (!status) printf("RESOURCE_RESULT slot=%d size=%ld\n", slot, length);
        }
    }
    free(buffer);
    for (slot = 0; slot < MAX_MPQ_FILE; ++slot)
    {
        if (glb_mpq_struct[slot].is_open)
        { glb_mpq = &glb_mpq_struct[slot]; mpq_batch_close(); }
        free(glb_config.mpq_file[slot]);
    }
    return status;
}
