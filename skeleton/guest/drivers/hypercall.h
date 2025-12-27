#ifndef HYPERCALL_H
#define HYPERCALL_H

#include <stdint.h>

#define HYPERCALL_PORT 0x500

// Hypercall IDs
#define HC_PRINT_ID        1
#define HC_READ_SECTOR_ID  2
#define HC_TIMER_ID        3
#define HC_SPRITE_DEF_ID   4
#define HC_SPRITE_VIS_ID   5
#define HC_SPRITE_POS_ID   6

#define HYPERCALL_BUFSIZE      4096
#define HYPERCALL_RET_OFFSET   (HYPERCALL_BUFSIZE - 8)

#define GUEST_RAM_SIZE 16777216u

#define HYPERCALL_BUF_GPA (GUEST_RAM_SIZE - 4096u)

static volatile uint8_t  * const hc_buffer = (volatile uint8_t*)HYPERCALL_BUF_GPA;
static volatile uint64_t * const hc_ret    = (volatile uint64_t*)(HYPERCALL_BUF_GPA + HYPERCALL_RET_OFFSET);

// Structures des paramètres 
typedef struct {
    uint32_t sector;
    uint64_t buffer_ptr; // Pointeur vers le buffer de destination 
} __attribute__((packed)) hc_disk_t;

typedef struct {
    uint32_t usec;
} __attribute__((packed)) hc_timer_t;

typedef struct {
    uint8_t id;
    uint32_t width;
    uint32_t height;
    uint64_t data_ptr; // Pointeur vers les pixels
} __attribute__((packed)) hc_sprite_def_t;

typedef struct {
    uint8_t id;
    uint8_t visible;
} __attribute__((packed)) hc_sprite_vis_t;

typedef struct {
    uint8_t id;
    uint32_t x;
    uint32_t y;
} __attribute__((packed)) hc_sprite_pos_t;

// Fonction générique pour déclencher l'hypercall
static inline void compiler_barrier(void) { asm volatile("" ::: "memory"); }    

uint64_t hypercall(uint16_t id, void* params, uint32_t size);

#endif 