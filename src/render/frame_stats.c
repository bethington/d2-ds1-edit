/* See frame_stats.h. */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "render/frame_stats.h"

const double frame_stats_bucket_upper_ms[FRAME_STATS_BUCKETS - 1] = {
   4.0, 8.0, 12.0, 16.7, 25.0, 33.4, 50.0, 100.0
};

int frame_stats_init(FRAME_STATS *s, int cap)
{
   if (s == NULL)
      return 0;
   memset(s, 0, sizeof(*s));
   if (cap <= 0)
      return 0;
   s->ms = (double *) malloc((size_t) cap * sizeof(double));
   if (s->ms == NULL)
      return 0;
   s->cap = cap;
   return 1;
}

void frame_stats_free(FRAME_STATS *s)
{
   if (s == NULL)
      return;
   free(s->ms);
   memset(s, 0, sizeof(*s));
}

void frame_stats_add(FRAME_STATS *s, double ms)
{
   if ((s == NULL) || (s->ms == NULL) || (s->count >= s->cap))
      return;
   s->ms[s->count++] = ms;
}

static int cmp_double(const void *a, const void *b)
{
   double x = *(const double *) a, y = *(const double *) b;
   return (x > y) - (x < y);
}

double frame_stats_percentile(const FRAME_STATS *s, double p)
{
   double *tmp, v;
   long    rank;

   if ((s == NULL) || (s->count <= 0))
      return 0.0;
   tmp = (double *) malloc((size_t) s->count * sizeof(double));
   if (tmp == NULL)
      return 0.0;
   memcpy(tmp, s->ms, (size_t) s->count * sizeof(double));
   qsort(tmp, (size_t) s->count, sizeof(double), cmp_double);
   /* p/100*n can land a hair above an integer (7/100*100 is
      7.000000000000001) and ceil() would then pick the next rank; the
      epsilon is far below the 1/n step between ranks for any realistic
      sample count. */
   rank = (long) ceil(p / 100.0 * (double) s->count - 1e-9);
   if (rank < 1)
      rank = 1;
   if (rank > s->count)
      rank = s->count;
   v = tmp[rank - 1];
   free(tmp);
   return v;
}

void frame_stats_histogram(const FRAME_STATS *s, int counts[FRAME_STATS_BUCKETS])
{
   int i, b;

   memset(counts, 0, sizeof(int) * FRAME_STATS_BUCKETS);
   if (s == NULL)
      return;
   for (i = 0; i < s->count; i++)
   {
      b = 0;
      while ((b < FRAME_STATS_BUCKETS - 1) && (s->ms[i] >= frame_stats_bucket_upper_ms[b]))
         b++;
      counts[b]++;
   }
}

int frame_stats_format(const FRAME_STATS *frame, const FRAME_STATS *compose,
                       const FRAME_STATS *present, char *out, size_t cap)
{
   int    c[FRAME_STATS_BUCKETS], n;
   double med;

   if ((frame == NULL) || (out == NULL) || (cap == 0))
      return 0;
   med = frame_stats_percentile(frame, 50.0);
   frame_stats_histogram(frame, c);
   n = snprintf(out, cap,
                "selftest: frametimes n=%d frame_median_ms=%.3f frame_p95_ms=%.3f "
                "compose_median_ms=%.3f present_median_ms=%.3f fps_median=%.1f\n"
                "selftest: histogram_ms lt4=%d lt8=%d lt12=%d lt16_7=%d lt25=%d "
                "lt33_4=%d lt50=%d lt100=%d ge100=%d\n",
                frame->count, med, frame_stats_percentile(frame, 95.0),
                frame_stats_percentile(compose, 50.0), frame_stats_percentile(present, 50.0),
                (med > 0.0) ? 1000.0 / med : 0.0,
                c[0], c[1], c[2], c[3], c[4], c[5], c[6], c[7], c[8]);
   return (n > 0) && ((size_t) n < cap);
}
