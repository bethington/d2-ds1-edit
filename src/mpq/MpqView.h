/* Stormless MPQ sample code by Tom Amigo (http://www.angelfire.com/sc/mpq/, 2000),
 * as adapted by Paul Siramy for win_ds1edit. See NOTICE at the repository root
 * for attribution and license status. */

#ifndef _MPQVIEW_H_

#define  _MPQVIEW_H_

#include <stdio.h>

int  mod_load_in_mem       (char * moddir, char * filename, void ** buffer, long * buf_len, int output);
int  mpq_load_in_mem       (char * mpqname, char * filename, void ** buffer, long * buf_len, int output);
void mpq_batch_open        (char * mpqname);
/* Open an archive already open as `fp` (taken: closed on failure and by
 * mpq_batch_close()). Returns 0, or -1 when it is not an MPQ this reader can
 * use, leaving glb_mpq closed. `mpqname` only names it in messages. */
int mpq_batch_open_stream(FILE *fp, const char *mpqname);
int  mpq_batch_load_in_mem (char * filename, void ** buffer, long * buf_len, int output);
void mpq_batch_close       (void);

#endif
