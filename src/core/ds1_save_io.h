#ifndef DS1_SAVE_IO_H
#define DS1_SAVE_IO_H
#include <stdio.h>
#include <stddef.h>

/* Narrow fault-injection seam. close must release its handle even on failure.
 * rename uses the CRT's no-replacement-on-Windows semantics. */
typedef struct DS1_SAVE_IO {
    FILE *(*open)(const char *, const char *);
    size_t (*write)(const void *, size_t, size_t, FILE *);
    int (*write_byte)(int, FILE *);
    int (*close)(FILE *);
    int (*rename)(const char *, const char *);
    int (*remove)(const char *);
} DS1_SAVE_IO;

/* Shared diagnostic lets the test probe identify this deliberate rejection
 * without confusing ordinary I/O failures with unsupported-format protection. */
extern const char ds1_save_legacy_tags_error[];

int ds1_save_with_io(int index, int temporary, const DS1_SAVE_IO *io,
                     char *error, size_t error_cap);
/* Internal serializer: never publishes files or changes editor state. */
int ds1_write_stream(int index, FILE *out, const DS1_SAVE_IO *io,
                     char *error, size_t error_cap);
#endif
