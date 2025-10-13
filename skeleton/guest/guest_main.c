#include <stdint.h>
#include "idt.h"
#include "x86.h"
#include "pmio.h"

void guest_main() {
    idt_init();  // Initialize interrupt subsystem
    sti();       // Enable hardware interrupts

    const char *s = "Si ça se print je te suce\n";
    for (const char *p = s; *p != '\0'; p++){
        outb(0x3f8, *p);
    }

    halt();
}
