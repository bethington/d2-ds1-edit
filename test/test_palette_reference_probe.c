/* Production palette lookup adapter. Inputs are authored bytes, never game art. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "core/palette.h"

#if defined(_M_IX86) || defined(__i386__)
#define PROBE_ARCH "x86"
#elif defined(_M_ARM64) || defined(__aarch64__)
#define PROBE_ARCH "arm64"
#elif defined(_M_X64) || defined(__x86_64__)
#define PROBE_ARCH "x86_64"
#else
#define PROBE_ARCH "unknown"
#endif

int main(int argc, char **argv)
{
    FILE *palette_file, *queries, *out;
    unsigned char bytes[1024], rgb[3];
    RGBA_PALETTE palette;
    long query_size;
    int i, first = 1, failed = 0;
    if (argc == 2 && strcmp(argv[1], "--build-info") == 0)
    {
        return printf("{\"compiler\":\"%s %s\",\"configuration\":\"%s\","
                      "\"platform\":\"%s-%s\",\"source_digest\":\"%s\"}\n",
                      PROBE_COMPILER_ID, PROBE_COMPILER_VERSION, PROBE_CONFIG,
                      PROBE_SYSTEM, PROBE_ARCH, PROBE_SOURCE_DIGEST) < 0 ? 1 : 0;
    }
    if (argc != 7 || strcmp(argv[1], "--palette") ||
        strcmp(argv[3], "--queries") || strcmp(argv[5], "--out"))
    {
        fprintf(stderr, "usage: palette_probe --palette FILE --queries FILE --out FILE\n");
        return 2;
    }
    palette_file = fopen(argv[2], "rb");
    if (!palette_file) return 2;
    if (fread(bytes, 1, sizeof bytes, palette_file) != sizeof bytes ||
        fgetc(palette_file) != EOF || ferror(palette_file))
    {
        fclose(palette_file);
        return 2;
    }
    if (fclose(palette_file)) return 2;
    for (i = 0; i < 256; ++i)
    {
        palette.colors[i].r = bytes[4*i];
        palette.colors[i].g = bytes[4*i+1];
        palette.colors[i].b = bytes[4*i+2];
        palette.colors[i].a = bytes[4*i+3];
    }
    queries = fopen(argv[4], "rb");
    if (!queries) return 2;
    if (fseek(queries, 0, SEEK_END) || (query_size = ftell(queries)) <= 0 ||
        query_size % 3 || fseek(queries, 0, SEEK_SET))
    {
        fclose(queries);
        return 2;
    }
    out = fopen(argv[6], "wb");
    if (!out) { fclose(queries); return 2; }
    if (fprintf(out, "{\"indices\":[") < 0) failed = 1;
    while (query_size > 0 && !failed)
    {
        if (fread(rgb, 1, 3, queries) != 3) { failed = 1; break; }
        if (fprintf(out, "%s%u", first ? "" : ",",
                    (unsigned)palette_find_closest(&palette, rgb[0], rgb[1], rgb[2])) < 0)
            failed = 1;
        first = 0;
        query_size -= 3;
    }
    if (ferror(queries)) failed = 1;
    if (fclose(queries)) failed = 1;
    if (fprintf(out, "]}\n") < 0 || ferror(out)) failed = 1;
    if (fclose(out)) failed = 1;
    return failed ? 1 : 0;
}
