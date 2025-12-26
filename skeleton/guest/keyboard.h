#ifndef _KEYBOARD_H_
#define _KEYBOARD_H_

#include <stdint.h>

// Dans ton projet, la RAM guest est 16 MiB (cf. GUEST_RAM_SIZE dans guest_main.c). [file:1]
#define GUEST_RAM_SIZE 16777216u

// Page clavier: une page avant le buffer hypercall (qui est à GUEST_RAM_SIZE - 4096). [file:1]
#define KBD_SHM_GPA (GUEST_RAM_SIZE - 8192u)

typedef struct __attribute__((packed)) {
    volatile uint32_t seq;
    volatile uint32_t key;   // SDL_Keycode 32-bit publié par le VMM
} kbd_shm_t;

#define KBD_SHM ((volatile kbd_shm_t*)KBD_SHM_GPA)

#endif