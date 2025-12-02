#include <stdint.h>
#include "idt.h"
#include "x86.h"
#include "pmio.h"
#include "com1.h"
#include "gpu.h"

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

// Status register on the secondary bus (read-only)
#define DISK_STATUS_REG 0x177
// Command register on the secondary bus (write-only)
#define DISK_CMD_REG 0x177
// Base data register on secondary bus (write-only)
#define DISK_DATA_BASE_REG 0x170
#define SECTOR_SIZE 512

void read_sector(int n, void *buffer) {
    activate_disk();
    // Wait for the drive to be ready (BSY=0, RDY=1)
    print("[GUEST] lecture du secteur\n");
    while ((inb(DISK_STATUS_REG) & 0xC0) != 0x40);
    
    
    // Prepare disk for read at specified sector using 28-bit LBA addressing
    print("[GUEST] nombre de secteurs\n");
    outb(DISK_DATA_BASE_REG + 2, 1);             // Sector count = 1
    print("[GUEST] lba bits\n");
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
    print("lecture du disque depuis le guest terminée\n");
}

void activate_disk(){
    outb(DISK_CMD_REG, 1); 
}

void draw_image_from_disk(int width, int height) {
    uint16_t sector_buffer[256]; // Buffer de 512 octets
    uint8_t *data = (uint8_t*)sector_buffer;
    
    print("Chargement image RAW (RGB 24-bit)...\n");
    
    int current_sector = 0;
    int buffer_index = 512; // On commence à 512 pour forcer la lecture immédiate
    
    // Parcours de chaque pixel de l'image
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            uint8_t rgb[3]; // Stockera R, G, B
            
            // Pour chaque composante (Rouge, Vert, Bleu)
            for (int k = 0; k < 3; k++) {
                
                // Si on a atteint la fin du buffer, on charge le secteur suivant
                if (buffer_index >= 512) {
                    read_sector(current_sector, sector_buffer);
                    current_sector++;
                    buffer_index = 0;
                    
                    // Petit point de chargement tous les 1000 secteurs
                    if (current_sector % 1000 == 0) print("."); 
                }
                
                // Lire l'octet courant
                rgb[k] = data[buffer_index++];
            }
            
            // Reconstruire la couleur 32 bits (0x00RRGGBB) pour le GPU
            // GIMP exporte en ordre R, G, B
            uint32_t color = (rgb[0] << 16) | (rgb[1] << 8) | rgb[2];
            
            gpu_putpixel(x, y, color);
        }
    }
    print("\nImage chargee avec succes !\n");
}


void guest_main() {
    idt_init();  // Initialize interrupt subsystem
    sti();       // Enable hardware interrupts

    init_serial();
    print("facile ce sport\n");

    
    uint16_t buffer[256];

    //read_sector(1, buffer);  

    //gpu_init_mode(1280, 800, 60);
    //draw_diagonal_gradient(1280, 800);
    gpu_init_mode(1920, 1080, 60);
    draw_image_from_disk(500, 500);

    uint32_t color = gpu_getpixel(10, 20);
    halt();
}