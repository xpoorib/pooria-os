/* 8259 PIC (remapped slave/master to vectors 32..47). */
#ifndef POORIA_PIC_H
#define POORIA_PIC_H

void pic_init(void);
void pic_send_eoi(int irq);
void pic_set_mask(int irq, int masked);

#endif
