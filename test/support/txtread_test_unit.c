/* Compile the actual TXT implementation with a moving allocator. Resolution,
 * parsing and archive fallback are not replaced. No GUI/asset paths are run. */
#include <stdlib.h>
void *resource_test_realloc(void *buffer, size_t size);
#define realloc resource_test_realloc
#include "../../src/core/txtread.c"
