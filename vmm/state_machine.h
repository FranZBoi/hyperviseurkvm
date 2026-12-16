#ifndef STATE_MACHINE_H
#define STATE_MACHINE_H

#include <stdint.h>

typedef enum {
    OP_WRITE,
    OP_WRITE_EQUAL,
    OP_READ_INJECT,
    OP_EMUL_END,
} op_t;

typedef struct state_t {
    op_t op;               // Type of expected operation
    uint16_t port;         // PMIO address
    uint64_t value;        // Expected waiting value to write or to read
    uint8_t size;          // Size in bytes
    void (*user_fn)(void); // Optional callback function (or NULL)
} state_t;

#endif 
