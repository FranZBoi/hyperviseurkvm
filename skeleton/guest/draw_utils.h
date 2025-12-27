#ifndef _DRAW_UTILS_H_
#define _DRAW_UTILS_H_

#include <stdint.h>

typedef struct __attribute__((packed)) {
    uint8_t b, g, r, a;   
} pixel_t;

// Prototypes des fonctions de dessin
void draw_diagonal_gradient(uint32_t width, uint32_t height);
void draw_image_paravirt(int width, int height);
void draw_image_from_disk(int width, int height);

void demo_bouncing_images_4x(int IMG_W, int IMG_H);
static void load_rgb24_image_to_pixels_paravirt(uint32_t width, uint32_t height, pixel_t *out);
void demo_bouncing_sprite(void);
void show_sprite(uint8_t id, uint8_t visible);
void move_sprite(uint8_t id, uint32_t x, uint32_t y);
void setup_sprite(uint8_t id, uint32_t w, uint32_t h, void* pixels);

#endif
