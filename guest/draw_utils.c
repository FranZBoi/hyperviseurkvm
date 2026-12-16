#include "draw_utils.h"
#include "drivers/hypercall.h"
#include "idt.h"
#include "drivers/gpu.h"
#include "drivers/serial.h"
#include "drivers/disk.h"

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

void draw_image_paravirt(int width, int height)
{
    static uint8_t sector_buffer[512] __attribute__((aligned(512)));
    uint8_t *data = sector_buffer;

    print("Chargement image (Hypercall)...\n");

    int current_sector = 0;
    int buffer_index = 512; 

    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {

            uint8_t rgb[3];

            for (int k = 0; k < 3; k++) {
                if (buffer_index >= 512) {
                    read_sector_paravirt(current_sector, sector_buffer);
                    current_sector++;
                    buffer_index = 0;
                }
                rgb[k] = data[buffer_index++];
            }

            //rgb[0]=R, rgb[1]=G, rgb[2]=B
            uint32_t color = ((uint32_t)rgb[0] << 16) | ((uint32_t)rgb[1] << 8) | (uint32_t)rgb[2];
            gpu_putpixel(x, y, color);
        }
    }
}

void draw_image_from_disk(int width, int height) {
    uint16_t sector_buffer[256]; 
    uint8_t *data = (uint8_t*)sector_buffer;
    
    print("Chargement image RAW (RGB 24-bit)...\n");
    
    int current_sector = 0;
    int buffer_index = 512; 
    
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            uint8_t rgb[3]; 
            
            for (int k = 0; k < 3; k++) {
                
                if (buffer_index >= 512) {
                    activate_disk();
                    read_sector(current_sector, sector_buffer);
                    current_sector++;
                    buffer_index = 0;
                    
                    if (current_sector % 1000 == 0) print("."); 
                }
                
                rgb[k] = data[buffer_index++];
            }
            
            uint32_t color = (rgb[0] << 16) | (rgb[1] << 8) | rgb[2];
            
            gpu_putpixel(x, y, color);
        }
    }
    print("\nImage chargee avec succes !\n");
}

void setup_sprite(uint8_t id, uint32_t w, uint32_t h, void* pixels)
{
    hc_sprite_def_t params = {
        .id = id,
        .width = w,
        .height = h,
        .data_ptr = (uint64_t)(uintptr_t)pixels
    };
    (void)hypercall(HC_SPRITE_DEF_ID, &params, sizeof(params));
}

void move_sprite(uint8_t id, uint32_t x, uint32_t y) {
    hc_sprite_pos_t params = { .id = id, .x = x, .y = y };
    hypercall(HC_SPRITE_POS_ID, &params, sizeof(params));
}

void show_sprite(uint8_t id, uint8_t visible)
{
    hc_sprite_vis_t params = { .id = id, .visible = visible };
    (void)hypercall(HC_SPRITE_VIS_ID, &params, sizeof(params));
}

void demo_bouncing_sprite(void)
{
    // Constantes compile-time (pas de VLA)
    enum { SPR_COUNT = 8 };
    enum { SPR_W = 10, SPR_H = 10 };

    const uint32_t screen_w = 1920;
    const uint32_t screen_h = 1080;

    static pixel_t spr_pixels[SPR_COUNT][SPR_W * SPR_H];

    static const pixel_t colors[SPR_COUNT] = {
        { .b = 0,   .g = 0,   .r = 255, .a = 255 }, // rouge
        { .b = 0,   .g = 255, .r = 0,   .a = 255 }, // vert
        { .b = 255, .g = 0,   .r = 0,   .a = 255 }, // bleu
        { .b = 0,   .g = 255, .r = 255, .a = 255 }, // jaune (R+G)
        { .b = 255, .g = 255, .r = 0,   .a = 255 }, // cyan (G+B)
        { .b = 255, .g = 0,   .r = 255, .a = 255 }, // magenta (R+B)
        { .b = 255, .g = 255, .r = 255, .a = 255 }, // blanc
        { .b = 0,   .g = 128, .r = 255, .a = 255 }, // orange
    };

    // Etat (positions/vitesses) pour 8 sprites
    int32_t x[SPR_COUNT]  = { 0,  300,  600,  900, 1200, 1500,  200, 1600 };
    int32_t y[SPR_COUNT]  = { 0,  200,  400,  600,  800,  100,  900,  500 };
    int32_t vx[SPR_COUNT] = { 2,   3,   -2,   4,   -3,    5,   -4,    2 };
    int32_t vy[SPR_COUNT] = { 3,  -2,    4,  -3,    2,   -4,    5,   -5 };

    const int32_t max_x = (int32_t)screen_w - (int32_t)SPR_W;
    const int32_t max_y = (int32_t)screen_h - (int32_t)SPR_H;

    // Définir + afficher les 8 sprites
    for (uint32_t id = 0; id < SPR_COUNT; id++) {
        for (int i = 0; i < (SPR_W * SPR_H); i++) {
            spr_pixels[id][i] = colors[id];
        }

        setup_sprite((uint8_t)id, SPR_W, SPR_H, (uint32_t*)spr_pixels[id]);
        move_sprite((uint8_t)id, (uint32_t)x[id], (uint32_t)y[id]);
        show_sprite((uint8_t)id, 1);
    }

    // Animation
    while (1) {
        for (uint32_t id = 0; id < SPR_COUNT; id++) {
            x[id] += vx[id];
            y[id] += vy[id];

            if (x[id] <= 0)     { x[id] = 0;     vx[id] = -vx[id]; }
            if (x[id] >= max_x) { x[id] = max_x; vx[id] = -vx[id]; }
            if (y[id] <= 0)     { y[id] = 0;     vy[id] = -vy[id]; }
            if (y[id] >= max_y) { y[id] = max_y; vy[id] = -vy[id]; }

            move_sprite((uint8_t)id, (uint32_t)x[id], (uint32_t)y[id]);
        }

        hc_timer_t t = { .usec = 16666 }; // ~60 fps
        (void)hypercall(HC_TIMER_ID, &t, sizeof(t));
    }
}

void load_rgb24_image_to_pixels_paravirt(uint32_t width, uint32_t height, pixel_t *out)
{
    static uint8_t sector_buffer[512] __attribute__((aligned(512)));

    uint32_t current_sector = 0;
    uint32_t buffer_index = 512; 

    for (uint32_t y = 0; y < height; y++) {
        for (uint32_t x = 0; x < width; x++) {

            uint8_t rgb[3];

            for (int k = 0; k < 3; k++) {
                if (buffer_index >= 512) {
                    read_sector_paravirt(current_sector, sector_buffer);
                    current_sector++;
                    buffer_index = 0;
                }
                rgb[k] = sector_buffer[buffer_index++];
            }

            // disque: rgb[0]=R, rgb[1]=G, rgb[2]=B
            // sprite: pixel_t {r,g,b,a}
            uint32_t idx = y * width + x;
            out[idx].r = rgb[2];
            out[idx].g = rgb[1];
            out[idx].b = rgb[0];
            out[idx].a = 255;
        }
    }
}

void demo_bouncing_images_4x(int IMG_W, int IMG_H)
{
    enum { SPR_COUNT = 4 };

    const uint32_t screen_w = 1920;
    const uint32_t screen_h = 1080;

    pixel_t img_pixels[IMG_W * IMG_H];

    load_rgb24_image_to_pixels_paravirt(IMG_W, IMG_H, img_pixels);

    int32_t x[SPR_COUNT]  = { 0, (int32_t)(screen_w - IMG_W), 0, (int32_t)(screen_w - IMG_W) };
    int32_t y[SPR_COUNT]  = { 0, 0, (int32_t)(screen_h - IMG_H), (int32_t)(screen_h - IMG_H) };
    int32_t vx[SPR_COUNT] = { 2, -3,  4, -2 };
    int32_t vy[SPR_COUNT] = { 3,  2, -3, -4 };

    const int32_t max_x = (int32_t)screen_w - (int32_t)IMG_W;
    const int32_t max_y = (int32_t)screen_h - (int32_t)IMG_H;

    uint32_t last_tick = timer_ticks;

    for (uint32_t id = 0; id < SPR_COUNT; id++) {
        setup_sprite((uint8_t)id, IMG_W, IMG_H, (uint32_t*)img_pixels);
        move_sprite((uint8_t)id, (uint32_t)x[id], (uint32_t)y[id]);
        show_sprite((uint8_t)id, 1);
    }

    while (1) {
        for (uint32_t id = 0; id < SPR_COUNT; id++) {
            x[id] += vx[id];
            y[id] += vy[id];

            if (x[id] <= 0)     { x[id] = 0;     vx[id] = -vx[id]; }
            if (x[id] >= max_x) { x[id] = max_x; vx[id] = -vx[id]; }
            if (y[id] <= 0)     { y[id] = 0;     vy[id] = -vy[id]; }
            if (y[id] >= max_y) { y[id] = max_y; vy[id] = -vy[id]; }

            move_sprite((uint8_t)id, (uint32_t)x[id], (uint32_t)y[id]);
        }

        while (timer_ticks == last_tick) {
            continue;
        }
        last_tick = timer_ticks;
    }
}