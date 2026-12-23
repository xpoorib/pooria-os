/* 8254 PIT channel 0 (100 Hz tick) and CMOS RTC reader. */
#include "pit.h"
#include "io.h"
#include "log.h"

#define PIT_CH0 0x40
#define PIT_CMD 0x43
#define PIT_FREQ_HZ 1193182u
#define TICK_HZ 100u
#define TICK_MS (1000u / TICK_HZ)

static volatile uint32_t tick_count;

void pit_init(void) {
  uint32_t divisor = PIT_FREQ_HZ / TICK_HZ; /* 11931 -> 100.0 Hz */
  outb(PIT_CMD, 0x36); /* ch0, lobyte/hibyte, square wave */
  outb(PIT_CH0, (uint8_t)(divisor & 0xFF));
  outb(PIT_CH0, (uint8_t)((divisor >> 8) & 0xFF));
}

uint32_t pit_ticks(void) { return tick_count; }
uint32_t pit_uptime_ms(void) { return tick_count * TICK_MS; }

/* Called from IRQ0 dispatch (idt.c). */
void pit_tick_isr(void) { tick_count++; }

/* ---- CMOS RTC ---------------------------------------------------------- */

#define CMOS_ADDR 0x70
#define CMOS_DATA 0x71
#define RTC_SEC 0x00
#define RTC_MIN 0x02
#define RTC_HOUR 0x04
#define RTC_WDAY 0x06
#define RTC_DAY 0x07
#define RTC_MONTH 0x08
#define RTC_YEAR 0x09
#define RTC_REG_B 0x0B
#define RTC_CENTURY 0x32

static uint8_t cmos_read(uint8_t reg) {
  outb(CMOS_ADDR, reg);
  io_wait();
  return inb(CMOS_DATA);
}

static int bcd_or_bin(uint8_t v, int dm) {
  if (dm) {
    return (v >= 0x60 ? 60 : v >= 0x50 ? 50 : v >= 0x40 ? 40 :
            v >= 0x30 ? 30 : v >= 0x20 ? 20 : v >= 0x10 ? 10 : 0) +
           (v & 0x0F);
  }
  return v;
}

void rtc_read(struct kplat_date *out) {
  /* Wait for the update-in-progress flag (Reg A bit 7) to clear;
   * the loop is bounded so a broken RTC cannot hang boot. */
  for (int i = 0; i < 100000; i++) {
    if ((cmos_read(0x0A) & 0x80) == 0) break;
  }
  uint8_t regb = cmos_read(RTC_REG_B);
  int dm = (regb & 0x04) != 0;      /* 1 = binary, 0 = BCD */
  int h24 = (regb & 0x02) != 0;     /* 1 = 24-hour */
  uint8_t sec = cmos_read(RTC_SEC);
  uint8_t min = cmos_read(RTC_MIN);
  uint8_t hour = cmos_read(RTC_HOUR);
  uint8_t wday = cmos_read(RTC_WDAY);
  uint8_t day = cmos_read(RTC_DAY);
  uint8_t month = cmos_read(RTC_MONTH);
  uint8_t year = cmos_read(RTC_YEAR);
  uint8_t cent = cmos_read(RTC_CENTURY);
  out->second = bcd_or_bin(sec, dm);
  out->minute = bcd_or_bin(min, dm);
  int h = bcd_or_bin(hour & 0x7F, dm);
  if (!h24) {
    int pm = (hour & 0x80) != 0;
    if (pm && h < 12) h += 12;
    if (!pm && h == 12) h = 0;
  }
  out->hour = h;
  out->weekday = bcd_or_bin(wday, dm) % 7;
  out->day = bcd_or_bin(day, dm);
  out->month = bcd_or_bin(month, dm);
  int yy = bcd_or_bin(year, dm);
  int cc = bcd_or_bin(cent, dm);
  if (cc >= 19 && cc <= 99) out->year = cc * 100 + yy;
  else out->year = (yy >= 69 ? 1900 : 2000) + yy;
}
