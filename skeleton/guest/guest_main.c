#include <stdint.h>
#include "idt.h"
#include "x86.h"
#include "pmio.h"
#include "com1.h"
#include "gpu.h"

void print(char* string){
    for (const char *p = string; *p != '\0'; p++){
        write_serial(*p);   
    }
}

void draw_diagonal_gradient(uint32_t width, uint32_t height) {
    uint32_t max_d = (width - 1) + (height - 1);
    if (max_d == 0) return;
    const uint8_t key[7][3] = {
        {0x8B, 0x00, 0xFF}, // violet
        {0x00, 0x00, 0xFF}, // bleu
        {0x00, 0xFF, 0xFF}, // cyan
        {0x00, 0xFF, 0x00}, // vert
        {0xFF, 0xFF, 0x00}, // jaune
        {0xFF, 0x7F, 0x00}, // orange
        {0xFF, 0x00, 0x00}  // rouge
    };
    uint32_t seg_len = max_d / 6;
    if (seg_len == 0) seg_len = 1;
    for (uint32_t y = 0; y < height; y++) {
        for (uint32_t x = 0; x < width; x++) {
            uint32_t d = x + y;
            if (d > max_d) d = max_d;
            uint32_t seg = d / seg_len;
            if (seg > 5) seg = 5;
            uint32_t off   = d - seg * seg_len;
            uint32_t ratio = (off * 255u) / seg_len;
            uint8_t r0 = key[seg][0], g0 = key[seg][1], b0 = key[seg][2];
            uint8_t r1 = key[seg+1][0], g1 = key[seg+1][1], b1 = key[seg+1][2];
            uint8_t r = (uint8_t)((((uint32_t)(255 - ratio) * r0) + ((uint32_t)ratio * r1)) / 255u);
            uint8_t g = (uint8_t)((((uint32_t)(255 - ratio) * g0) + ((uint32_t)ratio * g1)) / 255u);
            uint8_t b = (uint8_t)((((uint32_t)(255 - ratio) * b0) + ((uint32_t)ratio * b1)) / 255u);
            uint32_t rgb = (r << 16) | (g << 8) | b;
            gpu_putpixel(x, y, rgb);
        }
    }
}

/* FORMATS SUPPORTÉS:

640, 400, 60
640, 480, 60
800, 600, 60
800, 600, 75
1024, 768, 60
1024, 768, 75
1280, 800, 60
1600, 1200, 60
1920, 1080, 60
*/

void guest_main() {
    idt_init();  // Initialize interrupt subsystem
    sti();       // Enable hardware interrupts

    init_serial();
    print("facile ce sport\n");

    gpu_init_mode(1280, 800, 60);
    draw_diagonal_gradient(1280, 800);

    uint32_t color = gpu_getpixel(10, 20);
    halt();
}