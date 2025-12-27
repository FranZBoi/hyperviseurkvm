#ifndef _KEYBOARD_H_
#define _KEYBOARD_H_

#include <stdint.h>

#define GUEST_RAM_SIZE 16777216u

#define KBD_SHM_GPA (GUEST_RAM_SIZE - 8192u)

typedef struct __attribute__((packed)) {
    volatile uint32_t seq;
    volatile uint32_t key;   
} kbd_shm_t;

#define KBD_SHM ((volatile kbd_shm_t*)KBD_SHM_GPA)

#endif