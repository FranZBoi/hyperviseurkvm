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
#include <pthread.h>
#include "serial_handler.h"
#include "state_machine.h"
#include "gfx.h"

#define MACHINE_TYPE 0

// Status register on the primary bus (read-only)
#define STATUS_REG 0x1F7
// Command register on the primary bus (write-only)
#define CMD_REG 0x1F7
// Base data register on primary bus (write-only)
#define DATA_BASE_REG 0x1F0

typedef struct {
    struct kvm_run *run;
    int vcpufd;
} thread_input_t;
    
typedef enum {
    SERIAL_CONFIG,
    GRAPHIC_CONFIG,
    NO_CONFIG
} config_t;

typedef struct {
    config_t config;
} current_config_t;

state_t graphic_states[] = {
    // Machine à états pour la config graphique
    { OP_WRITE_EQUAL,  CMD_REG, 0x00, 1, NULL },        // Activer l'affichage graphique
    { OP_EMUL_END,  DATA_BASE_REG, NULL, 2, NULL },     // Affichage graphique
};

state_t serial_states[] = {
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

int serial_state = 0;
int graphic_state = 0;
bool COM1_config_done = 0;
    
void *vCPU_thread(void *arg) {
    thread_input_t *args = (thread_input_t *)arg;
    struct kvm_run *run = args->run;
    int vcpufd = args->vcpufd;
    bool done = false;
    
    while(!done){
        // Runs the vCPU until encountering a VM_EXIT (blocking call)
        if (ioctl(vcpufd, KVM_RUN, NULL) < 0)
            err(1, "Error: KVM_RUN");
        
        state_t actual_state = graphic_states[graphic_state];
        switch (run->exit_reason) { // See struct kvm_run in "(6) Create a vCPU"
            case KVM_EXIT_IO:
                // Port-Mapped I/O (PMIO)
                if(run->io.port >= COM1_PORT && run->io.port <= COM1_PORT+5){
                    // Serial port 
                    serial_io_handler(run, serial_states, &serial_state, &COM1_config_done);
                }
                
                if(run->io.port == DATA_BASE_REG || run->io.port == STATUS_REG || run->io.port == CMD_REG){
                    // Affichage graphique

                    // Vérifier si c'est pour initialiser l'affichage
                    if(actual_state.op == OP_WRITE_EQUAL && run->io.port == CMD_REG){
                        uint8_t *addr = (uint8_t *)run + run->io.data_offset;
                        uint32_t value;

                        switch (run->io.size) {
                            case 1: value = *(uint8_t *)addr; break;
                            case 2: value = *(uint16_t *)addr; break;
                            case 4: value = *(uint32_t *)addr; break;
                            default:
                                fprintf(stderr, "Unsupported size in KVM_EXIT_IO\n");
                                value = 0;
                                break;
                        }

                        if(value == 0){
                            // Lancer l'affichage
                            graphic_state++;
                        }
                    }
                }
                
                break;

            case KVM_EXIT_MMIO:
                // Memory-Mapped I/O (MMIO)
                break;

            case KVM_EXIT_HLT:
                //munmap(mem, ram_size);
                done = true;
                break;

            case KVM_EXIT_SHUTDOWN:
            case KVM_EXIT_FAIL_ENTRY:
            case KVM_EXIT_INTERNAL_ERROR:
            default:
                fprintf(stderr, "KVM error or unexpected exit: %d\n", run->exit_reason);
                done = true;
                break;
        }
    }
}

int main(int argc, char **argv) {
    if (argc <= 1) {
        err(1, "No memory size allocated");
    }

    u_int ram_size = atoi(argv[1]);
    char *guest_path = argv[2];

    // Check the KVM version
    int kvmfd = open("/dev/kvm", O_RDWR | O_CLOEXEC);
    if (kvmfd < 0)
        err(1, "Failed opening kvm device");

    int version = ioctl(kvmfd, KVM_GET_API_VERSION, NULL);
    if (version < 0)
        err(1, "KVM_GET_API_VERSION failed");

    if (version != KVM_API_VERSION)
        errx(1, "Error: KVM_GET_API_VERSION %d, expected %d!", version, KVM_API_VERSION);

    // Open the KVM file descriptor
    int vmfd = ioctl(kvmfd, KVM_CREATE_VM, MACHINE_TYPE);
    if (vmfd < 0)
        err(1, "Error: KVM_CREATE_VM failed");

    // Allocate the RAM memory
    uint8_t *mem = mmap(NULL, ram_size, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    if (mem == MAP_FAILED)
        err(1, "Error: failed allocating guest memory");

    struct kvm_userspace_memory_region memreg = {
        .slot = 0,
        .guest_phys_addr = 0,
        .memory_size = ram_size,
        .userspace_addr = (uint64_t)mem,
        .flags = 0
    };

    if (ioctl(vmfd, KVM_SET_USER_MEMORY_REGION, &memreg) < 0)
        err(1, "Error: KVM_SET_USER_MEMORY_REGION");

    // Creating VCPU
    int vcpufd = ioctl(vmfd, KVM_CREATE_VCPU, 0);
    if (vcpufd < 0)
        err(1, "Error: KVM_CREATE_VCPU");

    int vcpu_mmap_sz = ioctl(kvmfd, KVM_GET_VCPU_MMAP_SIZE, NULL);
    if (vcpu_mmap_sz < 0)
        err(1, "Error: KVM_GET_VCPU_MMAP_SIZE");

    if (vcpu_mmap_sz < sizeof(struct kvm_run))
        err(1, "Error: KVM_GET_VCPU_MMAP_SIZE unexpectedly small");

    struct kvm_run *run = mmap(NULL, vcpu_mmap_sz, PROT_READ | PROT_WRITE, MAP_SHARED, vcpufd, 0);
    if (run == MAP_FAILED)
        err(1, "Error: Failed to mmap vCPU");

    // Initialize vCPU registers
    struct kvm_sregs sregs;
    if (ioctl(vcpufd, KVM_GET_SREGS, &sregs) < 0)
        err(1, "Error: KVM_GET_SREGS");

    sregs.cs.base = 0;
    sregs.cs.selector = 0;
    sregs.ds.base = 0;
    sregs.ds.selector = 0;
    sregs.es.base = 0;
    sregs.es.selector = 0;
    sregs.ss.base = 0;
    sregs.ss.selector = 0;

    if (ioctl(vcpufd, KVM_SET_SREGS, &sregs) < 0)
        err(1, "Error: KVM_SET_SREGS");

    // Instruction pointer
    struct kvm_regs regs;
    memset(&regs, 0, sizeof(regs));
    regs.rip = 0;
    regs.rsp = ram_size;
    regs.rflags = 0x2;

    if (ioctl(vcpufd, KVM_SET_REGS, &regs) < 0)
        err(1, "Error: KVM_SET_REGS");

    // Load guest binary
    int fd = open(guest_path, O_RDONLY);
    if (fd < 0)
        err(1, "Failed to open guest.bin");

    read(fd, mem, ram_size);
    close(fd);

    // Thread for vCPU
    pthread_t vCPU_th;
    thread_input_t args = { .run = run, .vcpufd = vcpufd };
    if (pthread_create(&vCPU_th, NULL, vCPU_thread, &args) != 0)
        err(1, "pthread_create");

    bool done = false;
    while (!done) {
        state_t actual_state = graphic_states[graphic_state];
        // Affichage graphique
        if(actual_state.op == OP_EMUL_END){ 
            // Boucle de l'affichage graphique
            if (run->mmio.is_write) {  // See struct kvm_run in "(6) Create a vCPU"
                int bytes_written = run->mmio.len;
                uint32_t value;

                switch (bytes_written) {
                    case 1:  // Retrieve the 8-bit value written by the guest
                        value = *((uint8_t *) run->mmio.data);
                        break;

                    case 2:  // Retrieve the 16-bit value written by the guest
                        value = *((uint16_t *) run->mmio.data);
                        break;

                    case 4:  // Retrieve the 32-bit value written by the guest
                        value = *((uint32_t *) run->mmio.data);
                        break;

                    default:
                        fprintf(stderr, "Unsupported size in KVM_EXIT_MMIO\n");
                        value = 0;
                }

                printf("MMIO guest write: addr=0x%llx value=0x%x len=%d\n",
                    run->mmio.phys_addr,
                    value,
                    bytes_written);
            }
        }
    }

    pthread_join(vCPU_th, NULL);

    close(kvmfd);
    return 0;
}