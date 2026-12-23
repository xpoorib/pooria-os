/* PS/2 keyboard (set 1 scancodes -> console input queue). */
#ifndef POORIA_KEYBOARD_H
#define POORIA_KEYBOARD_H

void keyboard_init(void);
void keyboard_irq(void); /* called from IRQ1 dispatch */

#endif
