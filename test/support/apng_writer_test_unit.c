/* Real writer with deterministic failures at the stdio boundary only. */
#include <stdio.h>
static int writes_left=-1,close_fails;
void test_apng_failures(int writes,int fail_close) { writes_left=writes; close_fails=fail_close; }
static size_t checked_test_write(const void *data,size_t size,size_t count,FILE *out)
{
    if(writes_left==0) return 0;
    if(writes_left>0) --writes_left;
    return fwrite(data,size,count,out);
}
static int checked_test_close(FILE *out)
{ int result=fclose(out); return close_fails?EOF:result; }
#define fwrite checked_test_write
#define fclose checked_test_close
#include "../../src/core/apng_writer.c"
