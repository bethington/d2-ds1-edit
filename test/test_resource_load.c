/*
 * misc_load_mpq_file(): the lookup order (mod directories, then open MPQs) and
 * the input it must refuse. The two readers below it are stand-ins that record
 * the name they were asked for.
 */
#include <stdlib.h>
#include <string.h>

#include "unity/unity.h"
#include "structs.h"
#include "misc.h"
#include "mpq/MpqView.h"

GLB_DS1EDIT_S glb_ds1edit;
CONFIG_S glb_config;
GLB_MPQ_S glb_mpq_struct[MAX_MPQ_FILE];
GLB_MPQ_S *glb_mpq;

static char s_asked[1024];
static int s_mod_calls, s_mpq_calls;
static int s_mod_hit, s_mpq_hit;

static int answer(const char *filename, void **buffer, long *buf_len, int hit)
{
   snprintf(s_asked, sizeof(s_asked), "%s", filename);
   if (!hit)
      return -1;
   *buffer = calloc(1, 4);
   *buf_len = 4;
   return 7;
}

int mod_load_in_mem(char *moddir, char *filename, void **buffer, long *buf_len, int output)
{
   (void)output;
   if (moddir == NULL)
      return -1;
   s_mod_calls++;
   return answer(filename, buffer, buf_len, s_mod_hit);
}

int mpq_batch_load_in_mem(char *filename, void **buffer, long *buf_len, int output)
{
   (void)output;
   s_mpq_calls++;
   return answer(filename, buffer, buf_len, s_mpq_hit);
}

void setUp(void)
{
   static char mod_dir[] = "mod";

   memset(&glb_ds1edit, 0, sizeof(glb_ds1edit));
   memset(&glb_config, 0, sizeof(glb_config));
   memset(s_asked, 0, sizeof(s_asked));
   s_mod_calls = s_mpq_calls = s_mod_hit = s_mpq_hit = 0;
   glb_config.mod_dir[0] = mod_dir;
   glb_mpq_struct[0].is_open = TRUE;
}

void tearDown(void)
{
   glb_mpq_struct[0].is_open = FALSE;
}

static int load(char *name, char **buf, long *len)
{
   *buf = (char *)"stale";
   *len = 99;
   return misc_load_mpq_file(name, buf, len, FALSE);
}

static void expect_refused(char *name)
{
   char *buf;
   long len;

   TEST_ASSERT_EQUAL_INT(-1, load(name, &buf, &len));
   TEST_ASSERT_NULL(buf);
   TEST_ASSERT_EQUAL_INT(0, len);
   TEST_ASSERT_EQUAL_INT(0, s_mod_calls);
   TEST_ASSERT_EQUAL_INT(0, s_mpq_calls);
}

void test_a_name_longer_than_the_buffer_is_refused(void)
{
   char name[sizeof(glb_ds1edit.strtmp) + 1];
   char *buf;
   long len;

   memset(name, 'a', sizeof(name));
   name[sizeof(name) - 1] = 0; /* one character too many */
   expect_refused(name);

   name[sizeof(name) - 2] = 0; /* the longest that fits */
   TEST_ASSERT_EQUAL_INT(-1, load(name, &buf, &len));
   TEST_ASSERT_EQUAL_STRING(name, s_asked);
}

void test_empty_and_missing_names_are_refused(void)
{
   char empty[] = "";

   expect_refused(empty);
   expect_refused(NULL);
}

void test_missing_outputs_are_refused(void)
{
   char name[] = "a.ds1";
   char *buf;
   long len;

   TEST_ASSERT_EQUAL_INT(-1, misc_load_mpq_file(name, NULL, &len, FALSE));
   TEST_ASSERT_EQUAL_INT(-1, misc_load_mpq_file(name, &buf, NULL, FALSE));
}

void test_a_file_found_nowhere_leaves_no_stale_buffer(void)
{
   char name[] = "data/global/a.ds1";
   char *buf;
   long len;

   TEST_ASSERT_EQUAL_INT(-1, load(name, &buf, &len));
   TEST_ASSERT_NULL(buf);
   TEST_ASSERT_EQUAL_INT(0, len);
   TEST_ASSERT_EQUAL_INT(1, s_mod_calls);
   TEST_ASSERT_EQUAL_INT(1, s_mpq_calls);
   TEST_ASSERT_EQUAL_STRING("data\\global\\a.ds1", s_asked);
}

void test_the_mod_directory_wins_over_the_archives(void)
{
   char name[] = "a.ds1";
   char *buf;
   long len;

   s_mod_hit = s_mpq_hit = 1;
   TEST_ASSERT_EQUAL_INT(7, load(name, &buf, &len));
   TEST_ASSERT_EQUAL_INT(4, len);
   TEST_ASSERT_EQUAL_INT(0, s_mpq_calls);
   free(buf);

   s_mod_hit = 0;
   TEST_ASSERT_EQUAL_INT(7, load(name, &buf, &len));
   TEST_ASSERT_EQUAL_INT(1, s_mpq_calls);
   free(buf);
}

int main(void)
{
   UNITY_BEGIN();
   RUN_TEST(test_a_name_longer_than_the_buffer_is_refused);
   RUN_TEST(test_empty_and_missing_names_are_refused);
   RUN_TEST(test_missing_outputs_are_refused);
   RUN_TEST(test_a_file_found_nowhere_leaves_no_stale_buffer);
   RUN_TEST(test_the_mod_directory_wins_over_the_archives);
   return UNITY_END();
}
