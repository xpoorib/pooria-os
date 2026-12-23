/* System console.
 *
 * Output is mirrored to the VGA text buffer (80x25 at 0xB8000, for a
 * human at the emulated display) and to COM1 (the machine-readable
 * log the emulator tests assert on).  Input from the PS/2 keyboard
 * and the serial port shares one ring queue with simple echo.
 *
 * The console is not re-entrant: an IRQ echoing a keystroke while the
 * foreground prints can interleave at character granularity.  That is
 * acceptable for an interactive typing echo and documented here.
 */
#include "console.h"
#include "serial.h"
#include "io.h"
#include <stdint.h>

#define VGA_BASE ((volatile uint16_t *)0xB8000)
#define VGA_COLS 80
#define VGA_ROWS 25
#define VGA_ATTR 0x07 /* light grey on black */

static int vga_row, vga_col;

static void vga_update_cursor(void) {
  uint16_t pos = (uint16_t)(vga_row * VGA_COLS + vga_col);
  outb(0x3D4, 0x0F);
  outb(0x3D5, (uint8_t)(pos & 0xFF));
  outb(0x3D4, 0x0E);
  outb(0x3D5, (uint8_t)((pos >> 8) & 0xFF));
}

static void vga_clear(void) {
  for (int i = 0; i < VGA_COLS * VGA_ROWS; i++)
    VGA_BASE[i] = (uint16_t)((VGA_ATTR << 8) | ' ');
  vga_row = 0;
  vga_col = 0;
  vga_update_cursor();
}

static void vga_scroll(void) {
  for (int r = 1; r < VGA_ROWS; r++)
    for (int c = 0; c < VGA_COLS; c++)
      VGA_BASE[(r - 1) * VGA_COLS + c] = VGA_BASE[r * VGA_COLS + c];
  for (int c = 0; c < VGA_COLS; c++)
    VGA_BASE[(VGA_ROWS - 1) * VGA_COLS + c] = (uint16_t)((VGA_ATTR << 8) | ' ');
}

static void vga_putc(char c) {
  if (c == '\n') {
    vga_col = 0;
    vga_row++;
  } else if (c == '\r') {
    vga_col = 0;
  } else if (c == '\b') {
    if (vga_col > 0) vga_col--;
  } else if (c == '\t') {
    vga_col = (vga_col + 8) & ~7;
  } else if (c >= 0x20 && c < 0x7f) {
    VGA_BASE[vga_row * VGA_COLS + vga_col] =
        (uint16_t)((VGA_ATTR << 8) | (uint8_t)c);
    vga_col++;
  } else {
    /* non-ASCII bytes are passed through on serial; VGA shows '?' */
    VGA_BASE[vga_row * VGA_COLS + vga_col] =
        (uint16_t)((VGA_ATTR << 8) | '?');
    vga_col++;
  }
  if (vga_col >= VGA_COLS) { vga_col = 0; vga_row++; }
  if (vga_row >= VGA_ROWS) { vga_scroll(); vga_row = VGA_ROWS - 1; }
  vga_update_cursor();
}

/* ---- input queue ------------------------------------------------------- */

#define INPUT_RING 512
static char input_ring[INPUT_RING];
static volatile int input_head, input_tail; /* head=write, tail=read */

void console_input_push(char c) {
  int next = (input_head + 1) % INPUT_RING;
  if (next == input_tail) return; /* drop on overflow, never block IRQ */
  input_ring[input_head] = c;
  input_head = next;
  /* echo (except control bytes other than \b / \r / \n) */
  if (c == '\b') {
    console_putc('\b');
    console_putc(' ');
    console_putc('\b');
  } else if (c == '\r' || c == '\n') {
    /* the line reader consumes \n; echo a newline for Enter/\r\n ends;
     * a lone \r from a terminal is echoed then treated as line end by
     * the reader (it strips a trailing \r). */
    console_putc('\n');
  } else if (c >= 0x20 && c < 0x7f) {
    console_putc(c);
  }
}

int console_input_getc_nonblock(void) {
  if (input_head == input_tail) return -1;
  char c = input_ring[input_tail];
  input_tail = (input_tail + 1) % INPUT_RING;
  return (unsigned char)c;
}

void console_init(void) {
  vga_clear();
}

void console_putc(char c) {
  vga_putc(c);
  serial_putc(c);
}

void console_write(const char *s, size_t n) {
  for (size_t i = 0; i < n; i++) console_putc(s[i]);
}

void console_write_str(const char *s) {
  while (*s) console_putc(*s++);
}
