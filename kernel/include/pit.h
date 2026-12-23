/* 8254 PIT channel 0 at 100 Hz + CMOS RTC reads. */
#ifndef POORIA_PIT_H
#define POORIA_PIT_H

#include <stdint.h>
#include "kplatform.h"

void pit_init(void);
uint32_t pit_ticks(void);        /* IRQ0 count */
uint32_t pit_uptime_ms(void);    /* monotonic ms since boot */
/* CMOS RTC (UTC, as reported by the machine firmware). */
void rtc_read(struct kplat_date *out);

#endif
