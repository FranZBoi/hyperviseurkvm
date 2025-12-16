#include <stdint.h>
#include "idt.h"
#include "x86.h"
#include "pmio.h"
#include "com1.h"
#include "gpu.h"

// Port PMIO pour déclencher l'hypercall (DOIT correspondre à votre VMM)
#define HYPERCALL_PORT 0x500

// Numéros des fonctions (Hypercall IDs)
#define HC_PRINT_ID        1
#define HC_READ_SECTOR_ID  2
#define HC_TIMER_ID        3
#define HC_SPRITE_DEF_ID   4
#define HC_SPRITE_VIS_ID   5
#define HC_SPRITE_POS_ID   6

#define HYPERCALL_BUFSIZE      4096
#define HYPERCALL_RET_OFFSET   (HYPERCALL_BUFSIZE - 8)

#ifndef GUEST_RAM_SIZE
#define GUEST_RAM_SIZE 16777216u  // doit matcher le Makefile (RAMSIZE)
#endif

#define HYPERCALL_BUF_GPA (GUEST_RAM_SIZE - 4096u)

static volatile uint8_t  * const hc_buffer = (volatile uint8_t*)HYPERCALL_BUF_GPA;
static volatile uint64_t * const hc_ret    = (volatile uint64_t*)(HYPERCALL_BUF_GPA + HYPERCALL_RET_OFFSET);


// Structures des paramètres (PACKED pour compatibilité binaire)
typedef struct {
    uint32_t sector;
    uint64_t buffer_ptr; // Pointeur vers le buffer de destination (Guest Physical Address)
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

uint64_t hypercall(uint16_t id, void* params, uint32_t size)
{
    if (params && size > 0) {
        uint8_t* p = (uint8_t*)params;
        for (uint32_t i = 0; i < size; i++) {
            hc_buffer[i] = p[i];
        }
    }

    compiler_barrier();
    outw(HYPERCALL_PORT, id);
    compiler_barrier();

    return *hc_ret; // 0 = OK, !=0 = erreur
}


typedef struct {
    uint8_t val;
    uint64_t ptr;  // a pointer
} __attribute__((packed)) params_t;

void print(char* string){
    for (const char *p = string; *p != '\0'; p++){
        write_serial(*p);   
    }
}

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

// Status register on the secondary bus (read-only)
#define DISK_STATUS_REG 0x177
// Command register on the secondary bus (write-only)
#define DISK_CMD_REG 0x177
// Base data register on secondary bus (write-only)
#define DISK_DATA_BASE_REG 0x170
#define SECTOR_SIZE 512

void read_sector(int n, void *buffer) {
    // Wait for the drive to be ready (BSY=0, RDY=1)
    while ((inb(DISK_STATUS_REG) & 0xC0) != 0x40);
    
    // Prepare disk for read at specified sector using 28-bit LBA addressing
    outb(DISK_DATA_BASE_REG + 2, 1);             // Sector count = 1
    outb(DISK_DATA_BASE_REG + 3, n & 0xFF);      // LBA bits 0-7
    outb(DISK_DATA_BASE_REG + 4, (n >> 8) & 0xFF);   // LBA bits 8-15
    outb(DISK_DATA_BASE_REG + 5, (n >> 16) & 0xFF);  // LBA bits 16-23
    outb(DISK_DATA_BASE_REG + 6, ((n >> 24) & 0x0F) | 0xE0); // LBA bits 24-27 + LBA mode

    outb(DISK_CMD_REG, 0x20); // Command: read sectors with retry

    // Wait again for drive to be ready
    while ((inb(DISK_STATUS_REG) & 0xC0) != 0x40)
        ;

    // Read sector data, 16 bits at a time
    uint16_t *buf = (uint16_t *)buffer;
    for (int i = 0; i < SECTOR_SIZE / 2; i++) {
        *buf = inw(DISK_DATA_BASE_REG);
        buf++;
    }
}

void activate_disk(){
    outb(DISK_CMD_REG, 1); 
}

void reset_disk(){
    outb(DISK_CMD_REG, 1);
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

// PARAVIRTUALISATION
void read_sector_paravirt(uint32_t sector, void* buffer)
{
    hc_disk_t params;
    params.sector = sector;
    params.buffer_ptr = (uint64_t)(uintptr_t)buffer;

    uint64_t ret = hypercall(HC_READ_SECTOR_ID, &params, sizeof(params));
    if (ret != 0) {
        print("HC_READ_SECTOR failed\n");
    }
}


// Version optimisée de draw_image_from_disk
void draw_image_paravirt(int width, int height)
{
    static uint8_t sector_buffer[512] __attribute__((aligned(512)));
    uint8_t *data = sector_buffer;

    print("Chargement image (Hypercall)...\n");

    int current_sector = 0;
    int buffer_index = 512; // force first read

    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {

            // Lire 3 octets (R,G,B) en gérant le passage de secteur
            uint8_t rgb[3];

            for (int k = 0; k < 3; k++) {
                if (buffer_index >= 512) {
                    read_sector_paravirt(current_sector, sector_buffer);
                    current_sector++;
                    buffer_index = 0;
                }
                rgb[k] = data[buffer_index++];
            }

            // Même convention que draw_image_from_disk(): rgb[0]=R, rgb[1]=G, rgb[2]=B
            uint32_t color = ((uint32_t)rgb[0] << 16) | ((uint32_t)rgb[1] << 8) | (uint32_t)rgb[2];
            gpu_putpixel(x, y, color);
        }
    }
}



void setup_sprite(uint8_t id, uint32_t w, uint32_t h, uint32_t* pixels)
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

void guest_main_old() {
    idt_init();  // Initialize interrupt subsystem
    sti();       // Enable hardware interrupts

    init_serial();
    print("facile ce sport\n");

    
    uint16_t buffer[256];

    gpu_init_mode(1920, 1080, 60);
    activate_disk();
    draw_image_from_disk(500, 500);

    uint32_t color = gpu_getpixel(10, 20);
    halt();
}

typedef struct __attribute__((packed)) {
    uint8_t b, g, r, a;   // IMPORTANT: même layout que pixel_t côté VMM (b,g,r,a)
} pixel_t;

void demo_bouncing_sprite(void)
{
    // Constantes compile-time (pas de VLA)
    enum { SPR_COUNT = 8 };
    enum { SPR_W = 10, SPR_H = 10 };

    const uint32_t screen_w = 1920;
    const uint32_t screen_h = 1080;

    // Pixels RGBA (b,g,r,a) comme pixel_t côté VMM
    static pixel_t spr_pixels[SPR_COUNT][SPR_W * SPR_H];

    // 8 couleurs différentes (b,g,r,a)
    static const pixel_t colors[SPR_COUNT] = {
        { .b = 0,   .g = 0,   .r = 255, .a = 255 }, // rouge
        { .b = 0,   .g = 255, .r = 0,   .a = 255 }, // vert
        { .b = 255, .g = 0,   .r = 0,   .a = 255 }, // bleu
        { .b = 0,   .g = 255, .r = 255, .a = 255 }, // jaune (R+G)
        { .b = 255, .g = 255, .r = 0,   .a = 255 }, // cyan (G+B)
        { .b = 255, .g = 0,   .r = 255, .a = 255 }, // magenta (R+B)
        { .b = 255, .g = 255, .r = 255, .a = 255 }, // blanc
        { .b = 0,   .g = 128, .r = 255, .a = 255 }, // orange-ish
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

static void load_rgb24_image_to_pixels_paravirt(uint32_t width, uint32_t height, pixel_t *out)
{
    static uint8_t sector_buffer[512] __attribute__((aligned(512)));

    uint32_t current_sector = 0;
    uint32_t buffer_index = 512; // force first read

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

void demo_bouncing_images_4x(void)
{
    enum { IMG_W = 500, IMG_H = 500 };
    enum { SPR_COUNT = 4 };

    const uint32_t screen_w = 1920;
    const uint32_t screen_h = 1080;

    // Une seule copie de l'image en RAM guest (1MB environ)
    static pixel_t img_pixels[IMG_W * IMG_H];

    // Charger l'image depuis le disque PV (même source que draw_image_paravirt)
    load_rgb24_image_to_pixels_paravirt(IMG_W, IMG_H, img_pixels);

    // 4 sprites différents, mais même data_ptr (le VMM copiera dans sa texture)
    int32_t x[SPR_COUNT]  = { 0, (int32_t)(screen_w - IMG_W), 0, (int32_t)(screen_w - IMG_W) };
    int32_t y[SPR_COUNT]  = { 0, 0, (int32_t)(screen_h - IMG_H), (int32_t)(screen_h - IMG_H) };
    int32_t vx[SPR_COUNT] = { 2, -3,  4, -2 };
    int32_t vy[SPR_COUNT] = { 3,  2, -3, -4 };

    const int32_t max_x = (int32_t)screen_w - (int32_t)IMG_W;
    const int32_t max_y = (int32_t)screen_h - (int32_t)IMG_H;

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

        hc_timer_t t = { .usec = 16666 };
        (void)hypercall(HC_TIMER_ID, &t, sizeof(t));
    }
}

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

    // Initialisation GPU (inchangé pour l'instant sauf si vous paravirtualisez aussi le GPU)
    gpu_init_mode(1920, 1080, 60);

    // --- TEST DISQUE PARAVIRTUALISÉ ---
    // Plus besoin de activate_disk() ou de polling BSY
    draw_image_paravirt(500, 500);
    //draw_image_from_disk(500, 500);

    demo_bouncing_images_4x();

    //demo_bouncing_sprite();

    /*
    // --- TEST SPRITES (Exemple) ---
    // Création d'un sprite carré rouge de 32x32
    static uint32_t sprite_data[32*32];
    for(int i=0; i<32*32; i++) sprite_data[i] = 0xFF0000;
    
    setup_sprite(0, 32, 32, sprite_data);
    move_sprite(0, 100, 100);
    show_sprite(0, 1); // Rendre visible
    */

    halt();
}