#include "hypercall.h"
#include "serial.h"

uint64_t hypercall(uint16_t id, void* params, uint32_t size)
{
    if (params && size > 0) {
        uint8_t* p = (uint8_t*)params;
        for (uint32_t i = 0; i < size; i++) {
            hc_buffer[i] = p[i];
        }
    }

    compiler_barrier();
    outw(HYPERCALL_PORT, id);
    compiler_barrier();

    return *hc_ret; // 0 = OK, !=0 = erreur
}
