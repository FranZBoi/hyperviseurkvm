#ifndef _HYPERCALL_H
#define _HYPERCALL_H

#include "stdint.h"
#include "graphic_handler.h"

#define HYPERCALL_PORT 0x500

// Hypercall IDs 
#define HC_PRINT_ID        1
#define HC_READ_SECTOR_ID  2
#define HC_TIMER_ID        3
#define HC_SPRITE_DEF_ID   4
#define HC_SPRITE_VIS_ID   5
#define HC_SPRITE_POS_ID   6

// Hypercall shared buffer layout
#define HYPERCALL_BUFSIZE      4096
#define HYPERCALL_RET_OFFSET   (HYPERCALL_BUFSIZE - 8)   

typedef struct {
    uint32_t sector;
    uint64_t buffer_ptr;
} __attribute__((packed)) hc_disk_t;

typedef struct {
    uint32_t usec;
} __attribute__((packed)) hc_timer_t;

typedef struct {
    uint8_t id;
    uint32_t width;
    uint32_t height;
    uint64_t data_ptr;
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

void hypercall_handler(uint16_t hc_id, uint8_t *mem, size_t ram_size);

#endif 