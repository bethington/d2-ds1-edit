#include <stdio.h>
#include <stdint.h>
#include <allegro5/allegro.h>
#include "core/build_info.h"
#include "ds1edit_build_info_config.h"
#if defined(_M_IX86) || defined(__i386__)
#define DS1EDIT_BUILD_ARCH "x86"
#elif defined(_M_ARM64) || defined(__aarch64__)
#define DS1EDIT_BUILD_ARCH "arm64"
#elif defined(_M_X64) || defined(__x86_64__)
#define DS1EDIT_BUILD_ARCH "x86_64"
#else
#define DS1EDIT_BUILD_ARCH "unknown"
#endif
int ds1edit_print_build_info(void)
{
    uint32_t runtime=al_get_allegro_version();
    return printf("{\"compiler\":\"%s %s\",\"configuration\":\"%s\","
        "\"platform\":\"%s-%s\",\"source_digest\":\"%s\",\"build_recipe_digest\":\"%s\",\"version\":\"%s\","
        "\"packages\":{\"allegro_compile\":\"%s\",\"allegro_runtime\":\"%u.%u.%u.%u\"}}\n",
        DS1EDIT_BUILD_COMPILER,DS1EDIT_BUILD_COMPILER_VERSION,DS1EDIT_BUILD_CONFIG,
        DS1EDIT_BUILD_SYSTEM,DS1EDIT_BUILD_ARCH,DS1EDIT_BUILD_SOURCE_DIGEST,DS1EDIT_BUILD_RECIPE_DIGEST,DS1EDIT_VERSION_STR,
        ALLEGRO_VERSION_STR,(unsigned)(runtime>>24),(unsigned)((runtime>>16)&255),
        (unsigned)((runtime>>8)&255),(unsigned)(runtime&255))<0?1:0;
}
