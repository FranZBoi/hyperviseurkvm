#ifndef _GPU_H_
#define _GPU_H_

#include <stdint.h>
#include <stdbool.h>

// Définition des registres PMIO
#define GPU_CMD_REG 0x1F7       // Commande (écriture)
#define GPU_STATUS_REG 0x1F7    // Statut (lecture)
#define GPU_DATA_REG 0x1F0      // Données (paramètre mode/résolution/fréquence)

// Framebuffer MMIO
#define GPU_FB_ADDR 0xE0000000
#define GPU_FB_SIZE (WIDTH * HEIGHT * 3) // 16 bits par pixel

// Codes commande pour GPU_CMD_REG
#define GPU_CMD_GRAPHIC_INIT 1          // Initialiser mode graphique

// Bits du statut GPU_STATUS_REG (lecture)
#define GPU_STATUS_READY 0x01           // GPU prêt (ready)

// Structure de configuration graphique
typedef struct {
    uint32_t width;
    uint32_t height;
    uint32_t refresh_hz;
} gpu_mode_t;

// Prototype des fonctions driver
void gpu_init_mode(uint16_t width, uint16_t height, uint16_t refresh_hz);
void gpu_putpixel(uint32_t x, uint32_t y, uint32_t rgb);
uint32_t gpu_getpixel(uint32_t x, uint32_t y);

#endif
