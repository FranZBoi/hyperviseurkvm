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

#define MACHINE_TYPE 0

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
    .userspace_addr = (uint64_t) memreg,
    .flags = 0
    };
    if ( ioctl(vmfd , KVM_SET_USER_MEMORY_REGION , &mem) < 0) err (1 , " Error : KVM_SET_USER_MEMORY_REGION : ");

    close(kvmfd);
}