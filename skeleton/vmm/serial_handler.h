#ifndef SERIAL_HANDLER_H
#define SERIAL_HANDLER_H

#include "state_machine.h"
#include <linux/kvm.h>

#define COM1_PORT 0x3F8  // Adresse I/O de COM1

// MACHINE A ETATS POUR LE PORT SERIE 
static const state_t serial_states[] = {
    { OP_WRITE_EQUAL,  COM1_PORT + 1, 0x00, 1, NULL },  // Disable all interrupts
    { OP_WRITE_EQUAL,  COM1_PORT + 3, 0x80, 1, NULL },  // Enable DLAB (set baud rate divisor)
    { OP_WRITE_EQUAL,  COM1_PORT + 0, 0x03, 1, NULL },  // Divisor low byte (38400 baud)
    { OP_WRITE_EQUAL,  COM1_PORT + 1, 0x00, 1, NULL },  // Divisor high byte
    { OP_WRITE_EQUAL,  COM1_PORT + 3, 0x03, 1, NULL },  // 8 bits, no parity, one stop bit
    { OP_WRITE_EQUAL,  COM1_PORT + 2, 0xC7, 1, NULL },  // Enable FIFO, clear, 14-byte threshold
    { OP_WRITE_EQUAL,  COM1_PORT + 4, 0x0B, 1, NULL },  // IRQs enabled, RTS/DSR set
    { OP_WRITE_EQUAL,  COM1_PORT + 4, 0x1E, 1, NULL },  // Loopback mode
    { OP_WRITE_EQUAL,  COM1_PORT + 0, 0xAE, 1, NULL },  // Send test byte
    { OP_READ_INJECT,  COM1_PORT + 0, 0xAE, 1, NULL },  // Expect same byte back (loopback test)
    { OP_WRITE_EQUAL,  COM1_PORT + 4, 0x0F, 1, NULL },  // Exit loopback, enable normal operation
    { OP_EMUL_END,     0, 0, 0, NULL }                  // End of emulation
};

void serial_io_handler(const struct kvm_run *run,int *state, bool *COM1_config_done);

#endif 
