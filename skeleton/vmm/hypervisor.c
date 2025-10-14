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

#define MACHINE_TYPE 0
#define PORT 0x3F8 // COM1

void serial_io_handler(const struct kvm_run *run);

typedef enum {
    OP_WRITE_EQUAL,
    OP_READ_INJECT,
    OP_EMUL_END
} op_t;

typedef struct state_t {
    op_t op;               // Type of expected operation
    uint16_t port;         // PMIO address
    uint64_t value;        // Expected waiting value to write or to read
    uint8_t size;          // Size in bytes
    void (*user_fn)(void); // Optional callback function (or NULL)
} state_t;

state_t states[] = {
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
int COM1_config_done = 0;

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
                serial_io_handler(run);
                break;

            case KVM_EXIT_MMIO:
                // Memory-Mapped I/O (MMIO)
                printf("On est la \n");
                break;

            case KVM_EXIT_HLT:
                printf("Encountered HLT instruction\n");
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

    printf("Registering memory region:\n");
    printf(" slot = %u\n", memreg.slot);
    printf(" guest_phys_addr = 0x%llx\n", memreg.guest_phys_addr);
    printf(" memory_size = %llu\n", memreg.memory_size);
    printf(" userspace_addr = %p\n", (void *)memreg.userspace_addr);

    close(kvmfd);
    return 0;
}

void serial_io_handler(const struct kvm_run *run) {
    state_t actual_state = states[state];

    if (COM1_config_done) {
        if (run->exit_reason == KVM_EXIT_IO) {
            // Lecture du registre COM1 + 5 (LSR)
            if (run->io.direction == KVM_EXIT_IO_IN && run->io.port == PORT + 5) {
                uint8_t *value = (uint8_t *)run + run->io.data_offset;
                *value = 0x60;
                return;
            }

            // Écriture vers le port COM1
            if (run->io.direction == KVM_EXIT_IO_OUT && run->io.port == PORT) {
                uint8_t *value = (uint8_t *)run + run->io.data_offset;
                for (unsigned int i = 0; i < run->io.count; i++) {
                    printf("%c", value[i]);
                }
            }
        }
    }

    if (actual_state.op == OP_WRITE_EQUAL) {
        if (run->io.direction == KVM_EXIT_IO_OUT) {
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

            printf("PMIO guest write: size=%d port=0x%x value=0x%x\n",
                    run->io.size, run->io.port, value);
            state++;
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

            printf("PMIO guest read: port=0x%x size=%d [value injected by VMM=%lu]\n",
                    run->io.port, run->io.size, actual_state.value);
        }
    } else if (actual_state.op == OP_EMUL_END) {
        COM1_config_done = 1;
    }
    printf("%d\n", state);
    state++;
    return;
}
