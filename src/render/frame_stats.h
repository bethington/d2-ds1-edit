/* Frame-time samples and the --selftest report lines (parsed by
 * scripts/equivalence/benchmarks.py). No Allegro dependency. */

#ifndef DS1EDIT_RENDER_FRAME_STATS_H
#define DS1EDIT_RENDER_FRAME_STATS_H

#include <stddef.h>

#define FRAME_STATS_BUCKETS 9

extern const double frame_stats_bucket_upper_ms[FRAME_STATS_BUCKETS - 1];

typedef struct FRAME_STATS
{
   double *ms;
   int     count, cap;
} FRAME_STATS;

int    frame_stats_init(FRAME_STATS *s, int cap);
void   frame_stats_free(FRAME_STATS *s);
void   frame_stats_add(FRAME_STATS *s, double ms);
double frame_stats_percentile(const FRAME_STATS *s, double p);
void   frame_stats_histogram(const FRAME_STATS *s, int counts[FRAME_STATS_BUCKETS]);
int    frame_stats_format(const FRAME_STATS *frame, const FRAME_STATS *compose,
                          const FRAME_STATS *present, char *out, size_t cap);

#endif
