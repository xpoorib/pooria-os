/* Minimal time/clock for klibk: monotonic uptime (see time.h note). */
#include <time.h>
#include "kplatform.h"

time_t time(time_t *t) {
  time_t now = (time_t)(kplat_uptime_ms() / 1000u);
  if (t) *t = now;
  return now;
}

clock_t clock(void) { return (clock_t)kplat_uptime_ms(); }
