#include <stdio.h>
#include <linux/kvm.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <err.h>
#include <stdint.h>
#include <sys/mman.h>
#include <sys/types.h>
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>
#include "serial_handler.h"
#include "state_machine.h"

void serial_io_handler(const struct kvm_run *run,int *state, bool* COM1_config_done) {
    state_t actual_state = serial_states[*state];

    if (COM1_config_done) {
        if (run->exit_reason == KVM_EXIT_IO) {
            // Lecture du registre COM1 + 5 (LSR)
            if (run->io.direction == KVM_EXIT_IO_IN && run->io.port == COM1_PORT + 5) {
                uint8_t *value = (uint8_t *)run + run->io.data_offset;
                *value = 0x60;
                return;
            }

            // Écriture vers le port COM1
            if (run->io.direction == KVM_EXIT_IO_OUT && run->io.port == COM1_PORT && actual_state.op == OP_EMUL_END) {
                uint8_t *value = (uint8_t *)run + run->io.data_offset;
                for (unsigned int i = 0; i < run->io.count; i++) {
                    printf("%c", value[i]);
                }
                return;
            }
        }
    }

    if (actual_state.op == OP_WRITE_EQUAL) {
        if (run->io.direction == KVM_EXIT_IO_OUT) {
            uint8_t *addr = (uint8_t *)run + run->io.data_offset;
            uint32_t value __attribute__((unused));

            switch (run->io.size) {
                case 1: value = *(uint8_t *)addr; break;
                case 2: value = *(uint16_t *)addr; break;
                case 4: value = *(uint32_t *)addr; break;
                default:
                    fprintf(stderr, "Unsupported size in KVM_EXIT_IO\n");
                    value = 0;
                    break;
            }

            //printf("PMIO guest write: size=%d port=0x%x value=0x%x\n",run->io.size, run->io.port, value);
        }
    } else if (actual_state.op == OP_READ_INJECT) {
        if (run->io.direction == KVM_EXIT_IO_IN) {
            uint8_t *addr = (uint8_t *)run + run->io.data_offset;

            switch (run->io.size) {
                case 1: *addr = actual_state.value; break;
                case 2: *((uint16_t *)addr) = actual_state.value; break;
                case 4: *((uint32_t *)addr) = actual_state.value; break;
                default:
                    fprintf(stderr, "Unsupported size in KVM_EXIT_IO\n");
                    break;
            }

            //printf("PMIO guest read: port=0x%x size=%d [value injected by VMM=%lu]\n",run->io.port, run->io.size, actual_state.value);
        }
    } else if (actual_state.op == OP_EMUL_END) {
        *COM1_config_done = 1;
    }
    (*state)++;
    return;
}