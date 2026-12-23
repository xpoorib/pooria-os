/* PS/2 keyboard: set-1 scancodes -> ASCII into the console queue.
 * Shift handling only (no Caps Lock / extended keys in v0; arrow and
 * function keys are dropped). */
#include "keyboard.h"
#include "io.h"
#include "console.h"

#define KBD_DATA 0x60
#define KBD_STATUS 0x64

static int shift_down;

static const char scancode_map[128] = {
  0, 27, '1','2','3','4','5','6','7','8','9','0','-','=', '\b', '\t',
  'q','w','e','r','t','y','u','i','o','p','[',']', '\n', 0, 'a','s',
  'd','f','g','h','j','k','l',';','\'','`', 0, '\\','z','x','c','v',
  'b','n','m',',','.','/', 0, '*', 0, ' ',
  0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
  0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
  0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
  0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0
};
static const char scancode_map_shift[128] = {
  0, 27, '!','@','#','$','%','^','&','*','(',')','_','+', '\b', '\t',
  'Q','W','E','R','T','Y','U','I','O','P','{','}', '\n', 0, 'A','S',
  'D','F','G','H','J','K','L',':','"','~', 0, '|','Z','X','C','V',
  'B','N','M','<','>','?', 0, '*', 0, ' ',
  0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
  0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
  0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
  0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0
};

void keyboard_init(void) {
  shift_down = 0;
  /* PS/2 controller already probed by firmware/QEMU; nothing to set
   * up for polling scancode delivery beyond unmasking IRQ1. */
  (void)inb(KBD_STATUS);
}

void keyboard_irq(void) {
  while (inb(KBD_STATUS) & 0x01) {
    uint8_t sc = inb(KBD_DATA);
    if (sc == 0xE0 || sc == 0xE1) continue; /* extended prefix: drop */
    if (sc == 0x2A || sc == 0x36) { shift_down = 1; continue; }
    if (sc == 0xAA || sc == 0xB6) { shift_down = 0; continue; }
    if (sc & 0x80) continue; /* key release */
    if (sc >= 128) continue;
    char c = shift_down ? scancode_map_shift[sc] : scancode_map[sc];
    if (c == 0) continue;
    if (sc == 0x1C) c = '\n'; /* Enter */
    console_input_push(c);
  }
}
