#include <stdint.h>
#include "idt.h"
#include "x86.h"

void guest_main() {
    idt_init();  // Initialize interrupt subsystem
    sti();       // Enable hardware interrupts

    // TODO

    halt();
}
