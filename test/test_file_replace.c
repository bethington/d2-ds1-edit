/* Atomic output replacement (src/core/file_replace.c).
 *
 * The headless renders publish every output through this module: a part file
 * is written in full, then moved over the destination in one step. A file
 * already at the destination must survive every failure with its bytes, and a
 * complete new output must never be deleted because the final move failed.
 * file_write_replace_all() is the exact routine the single-pass software
 * headless render (preview.c wpreview_sw_shot) calls with its image and index
 * writers, so the sentinel tests below run the same publish logic. */

#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#include "unity/unity.h"
#include "core/file_replace.h"

static const char SENTINEL[] = "USER DATA - must survive";

static int fail_rename(const char *from, const char *to)
{
   (void) from;
   (void) to;
   return -1;
}

/* only the move is broken; open/remove fall back to the real ones */
static const DS1_SAVE_IO broken_move = { NULL, NULL, NULL, NULL, fail_rename, NULL };

static int moves_left;                          /* moves allowed before failing */
static int counted_rename(const char *from, const char *to)
{
   if (moves_left-- <= 0)
      return -1;
   return file_replace_default_io()->rename(from, to);
}
static const DS1_SAVE_IO second_move_fails = { NULL, NULL, NULL, NULL, counted_rename, NULL };

void setUp(void) {}
void tearDown(void) { file_replace_set_io(NULL); }

static void put(const char *path, const void *data, size_t n)
{
   FILE *f = file_replace_fopen(path, "wb");

   TEST_ASSERT_NOT_NULL_MESSAGE(f, path);
   TEST_ASSERT_EQUAL_size_t(n, fwrite(data, 1, n, f));
   TEST_ASSERT_EQUAL_INT(0, fclose(f));
}

static size_t get(const char *path, char *buf, size_t cap)
{
   FILE  *f = file_replace_fopen(path, "rb");
   size_t n;

   if (f == NULL)
      return (size_t) -1;
   n = fread(buf, 1, cap, f);
   fclose(f);
   return n;
}

static void assert_bytes(const char *path, const char *want, size_t n)
{
   char got[256];

   TEST_ASSERT_EQUAL_size_t_MESSAGE(n, get(path, got, sizeof(got)), path);
   TEST_ASSERT_EQUAL_MEMORY_MESSAGE(want, got, n, path);
}

static void part_of(char *out, size_t cap, const char *dest)
{
   TEST_ASSERT_EQUAL_INT(1, file_replace_part_path(out, cap, dest));
}

void test_part_path_is_dest_plus_suffix_and_refuses_overflow(void)
{
   char out[32];

   TEST_ASSERT_EQUAL_INT(1, file_replace_part_path(out, sizeof(out), "a/b.bmp"));
   TEST_ASSERT_EQUAL_STRING("a/b.bmp.ds1part", out);
   TEST_ASSERT_EQUAL_INT(0, file_replace_part_path(out, 10, "a/b.bmp"));
   TEST_ASSERT_EQUAL_INT(0, file_replace_part_path(out, sizeof(out), NULL));
}

void test_replace_moves_the_part_over_an_existing_file(void)
{
   const char *dest = "test_fr_a.out";
   char part[64];

   part_of(part, sizeof(part), dest);
   put(dest, SENTINEL, sizeof(SENTINEL));
   put(part, "new", 3);
   TEST_ASSERT_EQUAL_INT(0, file_replace(part, dest, NULL, 0));
   assert_bytes(dest, "new", 3);
   TEST_ASSERT_FALSE(file_replace_exists(part));
   file_replace_remove(dest);
}

void test_replace_creates_a_missing_destination(void)
{
   const char *dest = "test_fr_b.out";
   char part[64];

   file_replace_remove(dest);
   part_of(part, sizeof(part), dest);
   put(part, "fresh", 5);
   TEST_ASSERT_EQUAL_INT(0, file_replace(part, dest, NULL, 0));
   assert_bytes(dest, "fresh", 5);
   TEST_ASSERT_FALSE(file_replace_exists(part));
   file_replace_remove(dest);
}

/* The move fails: the destination keeps its bytes and the complete new file
   is kept, named in the error. */
void test_failed_move_keeps_destination_and_part(void)
{
   const char *dest = "test_fr_c.out";
   char part[64], err[512];

   part_of(part, sizeof(part), dest);
   put(dest, SENTINEL, sizeof(SENTINEL));
   put(part, "complete new output", 19);
   file_replace_set_io(&broken_move);
   TEST_ASSERT_EQUAL_INT(-1, file_replace(part, dest, err, sizeof(err)));
   file_replace_set_io(NULL);
   assert_bytes(dest, SENTINEL, sizeof(SENTINEL));
   assert_bytes(part, "complete new output", 19);
   TEST_ASSERT_NOT_NULL(strstr(err, part));
   TEST_ASSERT_NOT_NULL(strstr(err, "unchanged"));
   file_replace_remove(dest);
   file_replace_remove(part);
}

/* A real (not injected) failure: on Windows a destination held open without
   delete sharing cannot be replaced. The old remove()+rename() lost the new
   output here; now both files survive. */
void test_locked_destination_keeps_both_files(void)
{
#ifdef _WIN32
   const char *dest = "test_fr_lock.out";
   char part[64], err[512];
   HANDLE h;

   part_of(part, sizeof(part), dest);
   put(dest, SENTINEL, sizeof(SENTINEL));
   put(part, "complete new output", 19);
   h = CreateFileA(dest, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
   TEST_ASSERT_TRUE(h != INVALID_HANDLE_VALUE);
   TEST_ASSERT_EQUAL_INT(-1, file_replace(part, dest, err, sizeof(err)));
   CloseHandle(h);
   assert_bytes(dest, SENTINEL, sizeof(SENTINEL));
   assert_bytes(part, "complete new output", 19);
   file_replace_remove(dest);
   file_replace_remove(part);
#else
   TEST_IGNORE_MESSAGE("Windows-only: POSIX rename(2) replaces a file held open");
#endif
}

void test_replace_all_stops_at_the_first_failure_and_says_so(void)
{
   const char *dests[2] = { "test_fr_d1.out", "test_fr_d2.out" };
   char p1[64], p2[64], err[1024];
   const char *parts[2];

   part_of(p1, sizeof(p1), dests[0]);
   part_of(p2, sizeof(p2), dests[1]);
   parts[0] = p1;
   parts[1] = p2;
   put(dests[0], SENTINEL, sizeof(SENTINEL));
   put(dests[1], SENTINEL, sizeof(SENTINEL));
   put(p1, "img", 3);
   put(p2, "idx", 3);
   moves_left = 1;
   file_replace_set_io(&second_move_fails);
   TEST_ASSERT_EQUAL_INT(-1, file_replace_all(parts, dests, 2, err, sizeof(err)));
   file_replace_set_io(NULL);
   assert_bytes(dests[0], "img", 3);                       /* the first went through */
   assert_bytes(dests[1], SENTINEL, sizeof(SENTINEL));     /* the second is unchanged */
   assert_bytes(p2, "idx", 3);                             /* and its new file is kept */
   TEST_ASSERT_FALSE(file_replace_exists(p1));
   TEST_ASSERT_NOT_NULL(strstr(err, p2));
   TEST_ASSERT_NOT_NULL(strstr(err, "test_fr_d1.out was already replaced"));
   file_replace_remove(dests[0]);
   file_replace_remove(dests[1]);
   file_replace_remove(p2);
}

/* ---- file_write_replace_all: the single-pass headless publish ------------ */

typedef struct WRITER
{
   const char *bytes;
   int         fail;                            /* write a truncated file, then fail */
   int         calls;
} WRITER;

static int writer(const char *part, void *user, char *err, size_t cap)
{
   WRITER *w = (WRITER *) user;
   FILE   *f = file_replace_fopen(part, "wb");

   w->calls++;
   if (f == NULL)
      return 0;
   fwrite(w->bytes, 1, w->fail ? 2 : strlen(w->bytes), f);
   fclose(f);
   if (w->fail)
      snprintf(err, cap, "disk full writing %s", part);
   return !w->fail;
}

static const FILE_PART_WRITER writers[2] = { writer, writer };

static void two_sentinels(const char **dests)
{
   put(dests[0], SENTINEL, sizeof(SENTINEL));
   put(dests[1], SENTINEL, sizeof(SENTINEL));
}

static void assert_no_parts(const char **dests)
{
   char p[64];

   part_of(p, sizeof(p), dests[0]);
   TEST_ASSERT_FALSE_MESSAGE(file_replace_exists(p), p);
   part_of(p, sizeof(p), dests[1]);
   TEST_ASSERT_FALSE_MESSAGE(file_replace_exists(p), p);
}

void test_index_failure_leaves_both_sentinels_and_no_parts(void)
{
   const char *dests[2] = { "test_fr_s.bmp", "test_fr_s.idx" };
   WRITER img = { "IMAGE BYTES", 0, 0 }, idx = { "INDEX BYTES", 1, 0 };
   void *users[2];
   char err[512];

   users[0] = &img;
   users[1] = &idx;
   two_sentinels(dests);
   TEST_ASSERT_EQUAL_INT(-1, file_write_replace_all(dests, writers, users, 2, err, sizeof(err)));
   assert_bytes(dests[0], SENTINEL, sizeof(SENTINEL));     /* the image was complete: not published */
   assert_bytes(dests[1], SENTINEL, sizeof(SENTINEL));
   assert_no_parts(dests);
   TEST_ASSERT_NOT_NULL(strstr(err, "disk full"));
   TEST_ASSERT_NOT_NULL(strstr(err, "nothing was replaced"));
   file_replace_remove(dests[0]);
   file_replace_remove(dests[1]);
}

void test_image_failure_leaves_sentinel_and_skips_the_index(void)
{
   const char *dests[2] = { "test_fr_t.bmp", "test_fr_t.idx" };
   WRITER img = { "IMAGE BYTES", 1, 0 }, idx = { "INDEX BYTES", 0, 0 };
   void *users[2];
   char err[512];

   users[0] = &img;
   users[1] = &idx;
   two_sentinels(dests);
   TEST_ASSERT_EQUAL_INT(-1, file_write_replace_all(dests, writers, users, 2, err, sizeof(err)));
   TEST_ASSERT_EQUAL_INT(0, idx.calls);
   assert_bytes(dests[0], SENTINEL, sizeof(SENTINEL));
   assert_bytes(dests[1], SENTINEL, sizeof(SENTINEL));
   assert_no_parts(dests);
   file_replace_remove(dests[0]);
   file_replace_remove(dests[1]);
}

void test_failure_never_creates_a_missing_destination(void)
{
   const char *dests[2] = { "test_fr_u.bmp", "test_fr_u.idx" };
   WRITER img = { "IMAGE BYTES", 0, 0 }, idx = { "INDEX BYTES", 1, 0 };
   void *users[2];

   users[0] = &img;
   users[1] = &idx;
   file_replace_remove(dests[0]);
   file_replace_remove(dests[1]);
   TEST_ASSERT_EQUAL_INT(-1, file_write_replace_all(dests, writers, users, 2, NULL, 0));
   TEST_ASSERT_FALSE(file_replace_exists(dests[0]));
   TEST_ASSERT_FALSE(file_replace_exists(dests[1]));
   assert_no_parts(dests);
}

void test_complete_render_replaces_both_sentinels_and_leaves_no_parts(void)
{
   const char *dests[2] = { "test_fr_v.bmp", "test_fr_v.idx" };
   WRITER img = { "IMAGE BYTES", 0, 0 }, idx = { "INDEX BYTES", 0, 0 };
   void *users[2];

   users[0] = &img;
   users[1] = &idx;
   two_sentinels(dests);
   TEST_ASSERT_EQUAL_INT(0, file_write_replace_all(dests, writers, users, 2, NULL, 0));
   assert_bytes(dests[0], "IMAGE BYTES", 11);
   assert_bytes(dests[1], "INDEX BYTES", 11);
   assert_no_parts(dests);
   file_replace_remove(dests[0]);
   file_replace_remove(dests[1]);
}

void test_image_only_render_publishes_one_output(void)
{
   const char *dests[1] = { "test_fr_w.bmp" };
   WRITER img = { "IMAGE BYTES", 0, 0 };
   void *users[1];

   users[0] = &img;
   put(dests[0], SENTINEL, sizeof(SENTINEL));
   TEST_ASSERT_EQUAL_INT(0, file_write_replace_all(dests, writers, users, 1, NULL, 0));
   assert_bytes(dests[0], "IMAGE BYTES", 11);
   file_replace_remove(dests[0]);
}

/* Both parts complete, the index move fails: the residual case. The image is
   new, the index file is unchanged and the complete new index is kept. */
void test_index_move_failure_keeps_old_index_and_new_part(void)
{
   const char *dests[2] = { "test_fr_x.bmp", "test_fr_x.idx" };
   WRITER img = { "IMAGE BYTES", 0, 0 }, idx = { "INDEX BYTES", 0, 0 };
   void *users[2];
   char err[1024], p2[64];

   users[0] = &img;
   users[1] = &idx;
   part_of(p2, sizeof(p2), dests[1]);
   two_sentinels(dests);
   moves_left = 1;
   file_replace_set_io(&second_move_fails);
   TEST_ASSERT_EQUAL_INT(-1, file_write_replace_all(dests, writers, users, 2, err, sizeof(err)));
   file_replace_set_io(NULL);
   assert_bytes(dests[0], "IMAGE BYTES", 11);
   assert_bytes(dests[1], SENTINEL, sizeof(SENTINEL));
   assert_bytes(p2, "INDEX BYTES", 11);
   TEST_ASSERT_NOT_NULL(strstr(err, p2));
   file_replace_remove(dests[0]);
   file_replace_remove(dests[1]);
   file_replace_remove(p2);
}

/* A UTF-8 name with a space ("test fr ete.out", both e's acute): written,
   published and found again under the same name (on Windows through the wide
   API, so the name on disk is the real one). */
void test_unicode_and_space_path(void)
{
   const char *dest = "test fr \xC3\xA9t\xC3\xA9.out";
   char part[64];

   part_of(part, sizeof(part), dest);
   put(dest, SENTINEL, sizeof(SENTINEL));
   put(part, "new", 3);
   TEST_ASSERT_EQUAL_INT(0, file_replace(part, dest, NULL, 0));
   assert_bytes(dest, "new", 3);
   TEST_ASSERT_FALSE(file_replace_exists(part));
#ifdef _WIN32
   {
      static const wchar_t name[] = { 't', 'e', 's', 't', ' ', 'f', 'r', ' ', 0xE9, 't', 0xE9,
                                      '.', 'o', 'u', 't', 0 };
      FILE *f = _wfopen(name, L"rb");

      TEST_ASSERT_NOT_NULL(f);
      fclose(f);
   }
#endif
   file_replace_remove(dest);
   TEST_ASSERT_FALSE(file_replace_exists(dest));
}

int main(void)
{
   UNITY_BEGIN();
   RUN_TEST(test_part_path_is_dest_plus_suffix_and_refuses_overflow);
   RUN_TEST(test_replace_moves_the_part_over_an_existing_file);
   RUN_TEST(test_replace_creates_a_missing_destination);
   RUN_TEST(test_failed_move_keeps_destination_and_part);
   RUN_TEST(test_locked_destination_keeps_both_files);
   RUN_TEST(test_replace_all_stops_at_the_first_failure_and_says_so);
   RUN_TEST(test_index_failure_leaves_both_sentinels_and_no_parts);
   RUN_TEST(test_image_failure_leaves_sentinel_and_skips_the_index);
   RUN_TEST(test_failure_never_creates_a_missing_destination);
   RUN_TEST(test_complete_render_replaces_both_sentinels_and_leaves_no_parts);
   RUN_TEST(test_image_only_render_publishes_one_output);
   RUN_TEST(test_index_move_failure_keeps_old_index_and_new_part);
   RUN_TEST(test_unicode_and_space_path);
   return UNITY_END();
}
