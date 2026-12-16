#ifndef GRAPHIC_HANDLER_H
#define GRAPHIC_HANDLER_H

#include "state_machine.h"
#include <stdio.h>
#include <stdbool.h>
#include <linux/kvm.h>
#include "gfx.h"

// Status register on the primary bus (read-only)
#define GRAPHIC_STATUS_REG 0xA
// Command register on the primary bus (write-only)
#define GRAPHIC_CMD_REG 0xA
// Base data register on primary bus (write-only)
#define GRAPHIC_DATA_BASE_REG 0xB 
// Framebuffer register
#define FRAMEBUFFER_PHYS_ADDR 0xE0000000

#define MAX_SPRITES 256

typedef struct {
    SDL_Texture *texture; // La texture SDL créée à partir des pixels du guest
    uint32_t width;
    uint32_t height;
    uint32_t x;
    uint32_t y;
    bool visible;
    bool active; // Pour savoir si ce slot est utilisé
} sprite_t;

static const state_t graphic_states[] = {
    // Machine à états pour la config graphique
    { OP_WRITE_EQUAL,  GRAPHIC_CMD_REG,        0x00, 1, NULL },         // Activer l'affichage graphique
    { OP_WRITE_EQUAL,  GRAPHIC_DATA_BASE_REG,  0x00, 2, NULL },         // width
    { OP_WRITE_EQUAL,  GRAPHIC_DATA_BASE_REG,  0x00, 2, NULL },         // height
    { OP_WRITE_EQUAL,  GRAPHIC_DATA_BASE_REG,  0x00, 2, NULL },         // refresh rate
    { OP_READ_INJECT,  GRAPHIC_STATUS_REG,     0x01, 1, NULL },         // Ready
    { OP_EMUL_END,     GRAPHIC_DATA_BASE_REG,  0x00, 1, NULL },         // Affichage graphique
};

typedef struct {
    uint32_t width;
    uint32_t height;
    uint32_t refresh_rate; // Hz
} gfx_mode_t;

static const gfx_mode_t SUPPORTED_MODES[] = {
    { 640,  400,  60 },
    { 640,  480,  60 },
    { 800,  600,  60 },
    { 800,  600,  75 },
    { 1024, 768,  60 },
    { 1024, 768,  75 },
    { 1280, 800,  60 },
    { 1600, 1200, 60 },
    { 1920, 1080, 60 },
};

#define NUM_SUPPORTED_MODES (sizeof(SUPPORTED_MODES) / sizeof(SUPPORTED_MODES[0]))

bool is_mode_supported(uint16_t width, uint16_t height, uint16_t refresh);
void graphic_io_handler(struct kvm_run *run, volatile int* graphic_state, gfx_mode_t* gfx_mode);
size_t compute_framebuffer_size(uint32_t width, uint32_t height);
uint8_t* allocate_framebuffer(int vmfd, size_t size);
void update_display_data(uint8_t *fb, gfx_context_t *ctxt, gfx_mode_t gfx_mode, sprite_t* sprites);

#endif 