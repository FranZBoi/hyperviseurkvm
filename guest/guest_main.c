#include <stdint.h>
#include "idt.h"
#include "x86.h"
#include "pmio.h"
#include "drivers/serial.h"
#include "drivers/disk.h"
#include "drivers/gpu.h"
#include "drivers/hypercall.h"
#include "draw_utils.h"

#define IMAGE_SIZE_X 365
#define IMAGE_SIZE_Y 175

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
    idt_init();
    sti();
    init_serial();
    print("Demarrage Guest Paravirtualise\n");

    // Initialisation GPU
    gpu_init_mode(1920, 1080, 60);

    draw_image_paravirt(IMAGE_SIZE_X, IMAGE_SIZE_Y);

    demo_bouncing_images_4x(IMAGE_SIZE_X, IMAGE_SIZE_Y);

    halt();
}