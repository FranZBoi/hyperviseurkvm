#include "graphic_handler.h"
#include "stdbool.h"
#include <linux/kvm.h>
#include <err.h>
#include <stdlib.h>
#include <stdio.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include "gfx.h"

bool is_mode_supported(uint16_t width, uint16_t height, uint16_t refresh) {
    for (uint64_t i = 0; i < NUM_SUPPORTED_MODES; i++) {
        if (SUPPORTED_MODES[i].width == width &&
            SUPPORTED_MODES[i].height == height &&
            SUPPORTED_MODES[i].refresh_rate == refresh) {
            return true;
        }
    }
    return false;
}

void graphic_io_handler(struct kvm_run *run, volatile int* graphic_state, gfx_mode_t* gfx_mode) {
    uint16_t port = run->io.port;

    state_t actual_state = graphic_states[(*graphic_state)];

    // Lecture de si le guest est READY
    if (run->io.direction == KVM_EXIT_IO_IN) {
        if (actual_state.op == OP_READ_INJECT && port == actual_state.port) {
            // Injecter la valeur attendue (bit READY)
            uint8_t *addr = (uint8_t *)run + run->io.data_offset;
            switch (run->io.size) {
                case 1: *(uint8_t  *)addr = (uint8_t)actual_state.value; break;
                case 2: *(uint16_t *)addr = (uint16_t)actual_state.value; break;
                case 4: *(uint32_t *)addr = (uint32_t)actual_state.value; break;
                default:
                    fprintf(stderr, "Unsupported read size in KVM_EXIT_IO\n");
                    return;
            }
            (*graphic_state)++;  // Passer à l'état suivant
        }
        return;
    }

    // Récupérer la valeur écrite par le guest
    uint8_t *addr = (uint8_t *)run + run->io.data_offset;
    uint32_t value;
    switch (run->io.size) {
        case 1: value = *(uint8_t  *)addr; break;
        case 2: value = *(uint16_t *)addr; break;
        case 4: value = *(uint32_t *)addr; break;
        default:
            fprintf(stderr, "Unsupported size in KVM_EXIT_IO\n");
            return;
    }

    if ((*graphic_state) == 0 && port == GRAPHIC_CMD_REG && value == 1) {
        printf("Affichage lancé\n");
        (*graphic_state)++; // -> état 1
    } else if ((*graphic_state) == 1 && port == GRAPHIC_DATA_BASE_REG) {
        (*gfx_mode).width = value;
        (*graphic_state)++; // -> état 2
    } else if ((*graphic_state) == 2 && port == GRAPHIC_DATA_BASE_REG) {
        (*gfx_mode).height = value;
        (*graphic_state)++; // -> état 3
    } else if ((*graphic_state) == 3 && port == GRAPHIC_DATA_BASE_REG) {
        (*gfx_mode).refresh_rate = value;

        if (is_mode_supported((*gfx_mode).width, (*gfx_mode).height, (*gfx_mode).refresh_rate)) {
            printf("Mode graphique validé: %dx%d@%dHz\n", 
                    (*gfx_mode).width, (*gfx_mode).height, (*gfx_mode).refresh_rate);
            (*graphic_state)++;  // -> état 5
        } else {
            fprintf(stderr, "Mode graphique non supporté: %dx%d@%dHz, fallback 640x480@60\n",
                    (*gfx_mode).width, (*gfx_mode).height, (*gfx_mode).refresh_rate);
            // Forcer un mode par défaut
            (*gfx_mode).width = 640;
            (*gfx_mode).height = 480;
            (*gfx_mode).refresh_rate = 60;
            (*graphic_state)++;  // -> état 5
        }
    }
}

size_t compute_framebuffer_size(uint32_t width, uint32_t height) {
    size_t size = width * height * 3;  // 24 bpp
    // Arrondir au multiple de 4KB supérieur
    size_t page_size = 4096;
    return ((size + page_size - 1) / page_size) * page_size;
}

uint8_t* allocate_framebuffer(int vmfd, size_t size) {
    uint8_t* framebuffer = mmap(NULL, size, PROT_READ | PROT_WRITE, 
                                 MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    if(framebuffer == MAP_FAILED) {
        perror("Failed to allocate framebuffer");
        exit(1);
    }

    struct kvm_userspace_memory_region fb_memreg = {
        .slot = 1,
        .guest_phys_addr = FRAMEBUFFER_PHYS_ADDR,
        .memory_size = size,
        .userspace_addr = (uint64_t)framebuffer,
        .flags = 0,
    };

    if(ioctl(vmfd, KVM_SET_USER_MEMORY_REGION, &fb_memreg) < 0) {
        perror("Failed to set framebuffer region");
        exit(1);
    }
    
    return framebuffer;
}

void update_display_data(uint8_t *fb, gfx_context_t *ctxt, gfx_mode_t gfx_mode, sprite_t* sprites) {
    for (uint32_t y = 0; y < gfx_mode.height; y++) {
        for (uint32_t x = 0; x < gfx_mode.width; x++) {
            int index = (y * gfx_mode.width + x) * 3;
            uint8_t r = fb[index + 0];
            uint8_t g = fb[index + 1];
            uint8_t b = fb[index + 2];
            
            pixel_t color = { .b = b, .g = g, .r = r, .a = 0xFF };
            gfx_background_putpixel(ctxt, x, y, color);
        }
    }
    gfx_background_update(ctxt);

    for (int i = 0; i < MAX_SPRITES; i++) {
        if (sprites[i].active && sprites[i].visible && sprites[i].texture) {
            gfx_sprite_render(ctxt, sprites[i].texture, 
                            sprites[i].x, sprites[i].y, 
                            sprites[i].width, sprites[i].height);
        }
    }

    gfx_present(ctxt);
}