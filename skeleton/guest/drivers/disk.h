#ifndef _DISK_H_
#define _DISK_H_

#include <stdint.h>

// Status register on the secondary bus (read-only)
#define DISK_STATUS_REG 0x177
// Command register on the secondary bus (write-only)
#define DISK_CMD_REG 0x177
// Base data register on secondary bus (write-only)
#define DISK_DATA_BASE_REG 0x170
#define SECTOR_SIZE 512

// Disk
void read_sector(int n, void *buffer);
void activate_disk();
void reset_disk();

// Paravirt disk
void read_sector_paravirt(uint32_t sector, void* buffer);

#endif
