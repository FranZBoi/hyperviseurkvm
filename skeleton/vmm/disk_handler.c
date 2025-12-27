#include "disk_handler.h"
#include <linux/kvm.h>
#include <stdio.h>
#include <sys/types.h>
#include <string.h>
#include <unistd.h>

// MACHINE A ETATS POUR LA LECTURE DU DISQUE IDE
state_t ide_states[] = {
    { OP_WRITE_EQUAL, DISK_CMD_REG, 0x01, 1, NULL }, // Commande de lecture
    { OP_READ_INJECT, DISK_CMD_REG, 0x40, 2, NULL }, // Disk ready
    { OP_WRITE, DISK_DATA_BASE_REG + 2, 0x1, 2, NULL }, // Sector count = 1
    { OP_WRITE, DISK_DATA_BASE_REG+3, 0, 2, NULL }, // LBA bits 0-7 (secteur faible)
    { OP_WRITE, DISK_DATA_BASE_REG+4, 0, 2, NULL }, // LBA bits 8-15
    { OP_WRITE, DISK_DATA_BASE_REG+5, 0, 2, NULL }, // LBA bits 16-23
    { OP_WRITE, DISK_DATA_BASE_REG+6, 0, 2, NULL }, // LBA bits 24-27 + flag LBA
    { OP_WRITE_EQUAL, DISK_CMD_REG, 0x20, 2, NULL }, // Command: read sectors with retry
    { OP_READ_INJECT, DISK_CMD_REG, 0x40, 2, NULL }, // Wait again for drive to be ready
    { OP_READ_INJECT, DISK_DATA_BASE_REG, 0, 2, NULL }, // Sending disk data
    { OP_EMUL_END, 0, 0, 0, NULL }
};

void disk_io_handler(struct kvm_run *run, size_t disk_size, volatile int* disk_state, uint8_t *sector_buffer, int disk_fd){
    state_t actual_state = ide_states[*disk_state];
    static int sector_offset; 
    static uint16_t *sector_data;
    int sector_count __attribute__((unused));
    uint32_t lba_bits = 0;

    if (actual_state.op == OP_WRITE_EQUAL) {
        if (run->io.direction == KVM_EXIT_IO_OUT) {
            uint8_t *addr = (uint8_t *)run + run->io.data_offset;
            uint32_t value;

            switch (run->io.size) {
                case 1: value = *(uint8_t *)addr; break;
                case 2: value = *(uint16_t *)addr; break;
                case 4: value = *(uint32_t *)addr; break;
                default:
                    fprintf(stderr, "Unsupported size\n");
                    value = 0;
                    break;
            }

            if(value == actual_state.value){
                (*disk_state)++;

                if(actual_state.value == 0x20){
                    read_sector(lba_bits, disk_size, sector_buffer, disk_fd);
                    sector_data = (uint16_t*)sector_buffer;
                    sector_offset = 0;
                }
            }
        }
    }
    else if(actual_state.op == OP_WRITE){
        if (run->io.direction == KVM_EXIT_IO_OUT) {
            uint8_t *addr = (uint8_t *)run + run->io.data_offset;
            uint32_t value;

            switch (run->io.size) {
                case 1: value = *(uint8_t *)addr; break;
                case 2: value = *(uint16_t *)addr; break;
                case 4: value = *(uint32_t *)addr; break;
                default: value = 0; break;
            }

            if(actual_state.port == DISK_DATA_BASE_REG + 2){
                sector_count = value;
            }
            else if (actual_state.port == DISK_DATA_BASE_REG + 3) {
                lba_bits = (lba_bits & 0xFFFFFF00) | value;
            } else if (actual_state.port == DISK_DATA_BASE_REG + 4) {
                lba_bits = (lba_bits & 0xFFFF00FF) | (value << 8);
            } else if (actual_state.port == DISK_DATA_BASE_REG + 5) {
                lba_bits = (lba_bits & 0xFF00FFFF) | (value << 16);
            } else if (actual_state.port == DISK_DATA_BASE_REG + 6) {
                lba_bits = (lba_bits & 0xF0FFFFFF) | ((value & 0x0F) << 24);
            }

            (*disk_state)++;
        }
    }
    else if (actual_state.op == OP_READ_INJECT) {
        if (run->io.direction == KVM_EXIT_IO_IN) {
            uint8_t *addr = (uint8_t *)run + run->io.data_offset;

            if(actual_state.port == DISK_DATA_BASE_REG){
                uint16_t val = sector_data[sector_offset];
                
                *((uint16_t *)addr) = val;  
                
                sector_offset++;
                if(sector_offset >= 256){
                    (*disk_state)++;
                }
            }
            else{
                switch (run->io.size) {
                    case 1: *addr = actual_state.value; break;
                    case 2: *((uint16_t *)addr) = actual_state.value; break;
                    case 4: *((uint32_t *)addr) = actual_state.value; break;
                }
                (*disk_state)++;
            }
        }
    }

    // Vérifier si c'est la fin de la lecture. Si oui, remettre la machine a états a 0
    actual_state = ide_states[*disk_state];
    if (actual_state.op == OP_EMUL_END) {
        (*disk_state) = 0;
    }
}

// LECTURE DU DISQUE IDE
void read_sector(int sector, size_t disk_size, uint8_t *sector_buffer, int disk_fd) {
    off_t offset = sector * 512;
    
    if ((size_t)(offset + 512) > disk_size) {
        fprintf(stderr, "Sector %u out of bounds (disk_size=%zu)\n", sector, disk_size);
        memset(sector_buffer, 0, 512);
        return;
    }
    
    ssize_t bytes_read = pread(disk_fd, sector_buffer, 512, offset);
    if (bytes_read != 512) {
        fprintf(stderr, "Failed to read sector %u (read %zd bytes)\n", sector, bytes_read);
        memset(sector_buffer, 0, 512);
    } 
}