/* Minimal freestanding <time.h> subset ("klibk").
 * Time values in POORIA OS are ticks since boot, not wall-clock epoch;
 * see docs/FREESTANDING_AUDIT.md. */
#ifndef KLIBK_TIME_H
#define KLIBK_TIME_H

#include <stddef.h>
#include <stdint.h>

typedef int64_t time_t;
typedef int64_t clock_t;

#define CLOCKS_PER_SEC 1000

time_t time(time_t *t);
clock_t clock(void);

#endif
