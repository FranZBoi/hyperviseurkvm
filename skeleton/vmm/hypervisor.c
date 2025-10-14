#include "stdio.h"
#include "linux/kvm.h"
#include "fcntl.h"
#include "unistd.h"
#include "sys/ioctl.h"
#include "err.h"
#include "stdint.h"
#include <sys/mman.h>
#include <sys/types.h>
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>

#define MACHINE_TYPE 0

typedef enum {
    OP_WRITE_EQUAL,
    OP_READ_INJECT,
    OP_EMUL_END
} op_t;

typedef struct state_t
{
    op_t op;               // Type of expected operation
    uint16_t port;         // PMIO address
    uint64_t value;        // Expected waiting value to write or to read
    uint8_t size;          // Size in bytes
    void (*user_fn)(void); // Optionnal callback function (or NULL)
} state_t;

state_t states[] = {
    { OP_WRITE_EQUAL,  0x3C2, 0x67,   1, NULL },
    { OP_WRITE_EQUAL,  0x3C4, 0xF02,  2, NULL },
    { OP_WRITE_EQUAL,  0x3CE, 0x0506, 2, NULL },
    { OP_READ_INJECT,  0x3DA, 0x80,   1, NULL },
    { OP_WRITE_EQUAL,  0x3C0, 0x20,   1, NULL },
    { OP_WRITE_EQUAL,  0x3C5, 0x0F,   1, NULL },
    { OP_EMUL_END,     0x0000, 0x0000, 0, NULL }
};

int main(int argc, char** argv){

    if(argc<=1){
        err(1, "No memory size allocated");
    }
    u_int ram_size = atoi(argv[1]);

    // Check the KVM version
    int kvmfd = open ( "/dev/kvm" , O_RDWR | O_CLOEXEC );
    if ( kvmfd < 0) err (1 , " Failed opening kvm device : ");

    int version = ioctl ( kvmfd , KVM_GET_API_VERSION , NULL );
    if ( version < 0) err (1 , " KVM_GET_API_VERSION failed: ");
    
    if ( version != KVM_API_VERSION) errx (1 , "Error : KVM_GET_API_VERSION %d, expected %d !", version, KVM_API_VERSION);

    // Open the KVM file descriptor
    int vmfd = ioctl ( kvmfd , KVM_CREATE_VM , MACHINE_TYPE ) ;
    if ( vmfd < 0) err (1 , " Error : KVM_CREATE_VM failed : " ) ;

    // Allocate the ram memory
    uint8_t* mem = mmap ( NULL , ram_size , PROT_READ | PROT_WRITE , MAP_SHARED | MAP_ANONYMOUS , -1 , 0) ;
    if (! mem ) err (1 , "Error : failed allocating guest memory: ");

    struct kvm_userspace_memory_region memreg = {
    .slot = 0,
    .guest_phys_addr = 0,
    // MUST be aligned to a page boundary (4 KB)
    .memory_size = ram_size , // MUST be a multiple of a page size (4 KB)
    .userspace_addr = (uint64_t)mem,
    .flags = 0
    };
    if ( ioctl(vmfd , KVM_SET_USER_MEMORY_REGION , &memreg) < 0) err (1 , " Error : KVM_SET_USER_MEMORY_REGION : ");

    // Creating VCPU
    int vcpufd = ioctl(vmfd, KVM_CREATE_VCPU, 0);
    if (vcpufd < 0)
        err(1, "Error: KVM_CREATE_VCPU");

    int vcpu_mmap_sz = ioctl(kvmfd, KVM_GET_VCPU_MMAP_SIZE, NULL);
    if (vcpu_mmap_sz < 0)
        err(1, "Error: KVM_GET_VCPU_MMAP_SIZE");

    if (vcpu_mmap_sz < sizeof(struct kvm_run))
        err(1, "Error: KVM_GET_VCPU_MMAP_SIZE unexpectedly small");

    struct kvm_run *run = mmap(NULL, vcpu_mmap_sz,
                            PROT_READ | PROT_WRITE,
                            MAP_SHARED, vcpufd, 0);
    if (!run)
        err(1, "Error: Failed to mmap vCPU");

    // initialize vCPU registers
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
    
    // instruction pointer 
    struct kvm_regs regs ;
    memset(&regs, 0, sizeof(regs));
    regs.rip = 0;
    regs.rsp = ram_size;
    regs.rflags = 0x2;
    if (ioctl(vcpufd, KVM_SET_REGS, &regs) < 0)
        err(1 , "Error : KVM_SET_REGS : ");

    bool done = false;
    while (!done) {
        // Runs the vCPU until encountering a VM_EXIT (blocking call)
        if (ioctl(vcpufd, KVM_RUN, NULL) < 0)
            err(1, "Error: KVM_RUN");

        switch (run->exit_reason) {  // See struct kvm_run in "(6) Create a vCPU"
        case KVM_EXIT_IO:
            // Encountered a Port-Mapped I/O (PMIO) VM exit
            // Handle guest I/O here (e.g., reading/writing to emulated devices)
            break;

        case KVM_EXIT_MMIO:
            // Encountered a Memory-Mapped I/O (MMIO) VM exit
            // Handle guest memory access to device-mapped regions here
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
    printf(" userspace_addr = %p\n", (void*)memreg.userspace_addr);


    close(kvmfd);
}