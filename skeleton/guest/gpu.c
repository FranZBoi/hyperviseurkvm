#include "gpu.h"
#include "pmio.h"

// Variables globales (structure de config)
gpu_mode_t gpu_mode = {640, 480, 60};

// Initialisation du mode graphique avec stockage dans la struct
void gpu_init_mode(uint32_t width, uint32_t height, uint32_t refresh_hz) {
    // Mise à jour config locale
    gpu_mode.width = width;
    gpu_mode.height = height;
    gpu_mode.refresh_hz = refresh_hz;

    // 1. Commander l'init
    outb(GPU_CMD_REG, GPU_CMD_GRAPHIC_INIT);

    // 2. Envoyer les paramètres
    outd(GPU_DATA_REG, width);
    outd(GPU_DATA_REG, height);
    outd(GPU_DATA_REG, refresh_hz);

    // 3. Attendre le GPU
    while (!(inb(GPU_STATUS_REG) & GPU_STATUS_READY)) { }
}

void gpu_putpixel(uint32_t x, uint32_t y, uint32_t rgb) {
    volatile uint32_t *fb = (volatile uint32_t *)GPU_FB_ADDR;
    uint32_t offset = y * gpu_mode.width + x;
    fb[offset] = rgb;
}
