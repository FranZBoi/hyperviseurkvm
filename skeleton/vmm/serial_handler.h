#ifndef SERIAL_HANDLER_H
#define SERIAL_HANDLER_H

#include "state_machine.h"

#define COM1_PORT 0x3F8  // Adresse I/O de COM1

void serial_io_handler(const struct kvm_run *run, state_t* states,int *state, bool *COM1_config_done);

#endif 
