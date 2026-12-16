#include "gpu.h"
#include "../pmio.h"
#include "disk.h"
#include "serial.h"

// Variables globales (structure de config)
gpu_mode_t gpu_mode = {640, 480, 60}; // Par défaut

// Initialisation du mode graphique avec stockage dans la struct
void gpu_init_mode(uint16_t width, uint16_t height, uint16_t refresh_hz) {
    // Mise à jour config locale
    gpu_mode.width = width;
    gpu_mode.height = height;
    gpu_mode.refresh_hz = refresh_hz;

    // 1. Commander l'init
    outb(GPU_CMD_REG, GPU_CMD_GRAPHIC_INIT);

    // 2. Envoyer les paramètres
    outw(GPU_DATA_REG, width);
    outw(GPU_DATA_REG, height);
    outw(GPU_DATA_REG, refresh_hz);

    // 3. Attendre le GPU
    while (!(inb(GPU_STATUS_REG) & GPU_STATUS_READY)) { }
}

void gpu_putpixel(uint32_t x, uint32_t y, uint32_t rgb) {
    volatile uint8_t *fb = (volatile uint8_t *)GPU_FB_ADDR;
    uint32_t offset = (y * gpu_mode.width + x) * 3;
    fb[offset + 0] = (rgb >> 16) & 0xFF;  // R
    fb[offset + 1] = (rgb >> 8)  & 0xFF;  // G
    fb[offset + 2] = (rgb) & 0xFF;        // B
}

uint32_t gpu_getpixel(uint32_t x, uint32_t y) {
    volatile uint8_t *fb = (volatile uint8_t *)GPU_FB_ADDR;
    uint32_t offset = (y * gpu_mode.width + x) * 3;
    uint8_t r = fb[offset + 0];
    uint8_t g = fb[offset + 1];
    uint8_t b = fb[offset + 2];
    return (r << 16) | (g << 8) | b;
}