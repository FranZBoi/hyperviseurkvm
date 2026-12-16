#ifndef _IDT_H_
#define _IDT_H_

#include <stdint.h>

void idt_init();
extern volatile uint32_t timer_ticks;

#endif
