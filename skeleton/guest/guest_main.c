#include <stdint.h>
#include "idt.h"
#include "x86.h"
#include "pmio.h"
#include "com1.h"

void print(char* string){
    for (const char *p = string; *p != '\0'; p++){
        write_serial(*p);   
    }
}

void guest_main() {
    idt_init();  // Initialize interrupt subsystem
    sti();       // Enable hardware interrupts

    init_serial();
    print("facile ce sport\n");

    gpu_init_mode(800, 600, 60);
    gpu_putpixel(10, 20, 0x00FF00FF); // pixel violet

    halt();
}