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

#define MACHINE_TYPE 0
#define PORT 0x3F8 // COM1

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
};

state_t serial_states[] = {
    { OP_WRITE_EQUAL,  PORT + 1, 0x00, 1, NULL }, // Disable all interrupts
    { OP_WRITE_EQUAL,  PORT + 3, 0x80, 1, NULL }, // Enable DLAB (set baud rate divisor)
    { OP_WRITE_EQUAL,  PORT + 0, 0x03, 1, NULL }, // Divisor low byte (38400 baud)
    { OP_WRITE_EQUAL,  PORT + 1, 0x00, 1, NULL }, // Divisor high byte
    { OP_WRITE_EQUAL,  PORT + 3, 0x03, 1, NULL }, // 8 bits, no parity, one stop bit
    { OP_WRITE_EQUAL,  PORT + 2, 0xC7, 1, NULL }, // Enable FIFO, clear, 14-byte threshold
    { OP_WRITE_EQUAL,  PORT + 4, 0x0B, 1, NULL }, // IRQs enabled, RTS/DSR set
    { OP_WRITE_EQUAL,  PORT + 4, 0x1E, 1, NULL }, // Loopback mode
    { OP_WRITE_EQUAL,  PORT + 0, 0xAE, 1, NULL }, // Send test byte
    { OP_READ_INJECT,  PORT + 0, 0xAE, 1, NULL }, // Expect same byte back (loopback test)
    { OP_WRITE_EQUAL,  PORT + 4, 0x0F, 1, NULL }, // Exit loopback, enable normal operation
    { OP_EMUL_END,     0, 0, 0, NULL }            // End of emulation
};

int state = 0;
bool COM1_config_done = 0;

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

    bool done = false;
    while (!done) {
        // Runs the vCPU until encountering a VM_EXIT (blocking call)
        if (ioctl(vcpufd, KVM_RUN, NULL) < 0)
            err(1, "Error: KVM_RUN");

        switch (run->exit_reason) { // See struct kvm_run in "(6) Create a vCPU"
            case KVM_EXIT_IO:
                // Port-Mapped I/O (PMIO)
                serial_io_handler(run, serial_states, &state, &COM1_config_done);
                break;

            case KVM_EXIT_MMIO:
                // Memory-Mapped I/O (MMIO)
                break;

            case KVM_EXIT_HLT:
                munmap(mem, ram_size);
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

    close(kvmfd);
    return 0;
}