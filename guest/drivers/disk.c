#include "disk.h"
#include "serial.h"
#include "hypercall.h"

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
    while ((inb(DISK_STATUS_REG) & 0xC0) != 0x40);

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