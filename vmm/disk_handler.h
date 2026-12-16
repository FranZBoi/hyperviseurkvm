#ifndef _DISK_HANDLER_H_
#define _DISK_HANDLER_H_

#include <linux/kvm.h> 
#include <stdint.h>         
#include <stdlib.h>         
#include "state_machine.h"

// REGISTRES POUR LE DISQUE IDE
// Status register on the secondary bus (read-only)
#define DISK_STATUS_REG 0x177
// Command register on the secondary bus (write-only)
#define DISK_CMD_REG 0x177
// Base data register on secondary bus (write-only)
#define DISK_DATA_BASE_REG 0x170

void disk_io_handler(struct kvm_run *run, size_t disk_size, volatile int* disk_state, uint8_t *sector_buffer, int disk_fd);
void read_sector(int sector, size_t disk_size, uint8_t *sector_buffer, int disk_fd);

#endif
