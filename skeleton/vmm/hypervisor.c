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

// FRAMEBUFFER
#define FRAMEBUFFER_PHYS_ADDR 0xE0000000

static inline size_t compute_framebuffer_size(uint32_t width, uint32_t height) {
    size_t size = width * height * 3;  // 24 bpp
    // Arrondir au multiple de 4KB supérieur
    size_t page_size = 4096;
    return ((size + page_size - 1) / page_size) * page_size;
}


typedef struct {
    uint32_t width;
    uint32_t height;
    uint32_t refresh_rate; // Hz
} gfx_mode_t;

static const gfx_mode_t SUPPORTED_MODES[] = {
    { 640,  400,  60 },
    { 640,  480,  60 },
    { 800,  600,  60 },
    { 800,  600,  75 },
    { 1024, 768,  60 },
    { 1024, 768,  75 },
    { 1280, 800,  60 },
    { 1600, 1200, 60 },
    { 1920, 1080, 60 },
};

#define NUM_SUPPORTED_MODES (sizeof(SUPPORTED_MODES) / sizeof(SUPPORTED_MODES[0]))

typedef struct {
    struct kvm_run *run;
    int vcpufd;
} thread_input_t;

gfx_mode_t gfx_mode = {};

state_t graphic_states[] = {
    // Machine à états pour la config graphique
    { OP_WRITE_EQUAL,  CMD_REG,        0x00, 1, NULL },         // Activer l'affichage graphique
    { OP_WRITE_EQUAL,  DATA_BASE_REG,  0x00, 2, NULL },         // width
    { OP_WRITE_EQUAL,  DATA_BASE_REG,  0x00, 2, NULL },         // height
    { OP_WRITE_EQUAL,  DATA_BASE_REG,  0x00, 2, NULL },         // refresh rate
    { OP_READ_INJECT,  STATUS_REG,     0x01, 1, NULL },         // Ready
    { OP_EMUL_END,     DATA_BASE_REG,  0x00, 1, NULL },         // Affichage graphique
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
volatile int graphic_state = 0;
bool COM1_config_done = 0;
bool graphic_created = false;

gfx_context_t *ctxt = NULL;

static bool is_mode_supported(uint16_t width, uint16_t height, uint16_t refresh) {
    for (int i = 0; i < NUM_SUPPORTED_MODES; i++) {
        if (SUPPORTED_MODES[i].width == width &&
            SUPPORTED_MODES[i].height == height &&
            SUPPORTED_MODES[i].refresh_rate == refresh) {
            return true;
        }
    }
    return false;
}

void handle_graphic_io(struct kvm_run *run) {
    uint16_t port = run->io.port;
    if (port != CMD_REG && port != DATA_BASE_REG && port != STATUS_REG)
        return;

    state_t actual_state = graphic_states[graphic_state];

    // Lecture de si le guest est READY
    if (run->io.direction == KVM_EXIT_IO_IN) {
        if (actual_state.op == OP_READ_INJECT && port == actual_state.port) {
            // Injecter la valeur attendue (bit READY)
            uint8_t *addr = (uint8_t *)run + run->io.data_offset;
            switch (run->io.size) {
                case 1: *(uint8_t  *)addr = (uint8_t)actual_state.value; break;
                case 2: *(uint16_t *)addr = (uint16_t)actual_state.value; break;
                case 4: *(uint32_t *)addr = (uint32_t)actual_state.value; break;
                default:
                    fprintf(stderr, "Unsupported read size in KVM_EXIT_IO\n");
                    return;
            }
            graphic_state++;  // Passer à l'état suivant
        }
        return;
    }

    // Récupérer la valeur écrite par le guest
    uint8_t *addr = (uint8_t *)run + run->io.data_offset;
    uint32_t value;
    switch (run->io.size) {
        case 1: value = *(uint8_t  *)addr; break;
        case 2: value = *(uint16_t *)addr; break;
        case 4: value = *(uint32_t *)addr; break;
        default:
            fprintf(stderr, "Unsupported size in KVM_EXIT_IO\n");
            return;
    }

    if (graphic_state == 0 && port == CMD_REG && value == 1) {
        printf("Affichage lancé\n");
        graphic_state++; // -> état 1
    } else if (graphic_state == 1 && port == DATA_BASE_REG) {
        gfx_mode.width = value;
        graphic_state++; // -> état 2
    } else if (graphic_state == 2 && port == DATA_BASE_REG) {
        gfx_mode.height = value;
        graphic_state++; // -> état 3
    } else if (graphic_state == 3 && port == DATA_BASE_REG) {
        gfx_mode.refresh_rate = value;

        if (is_mode_supported(gfx_mode.width, gfx_mode.height, gfx_mode.refresh_rate)) {
            printf("Mode graphique validé: %dx%d@%dHz\n", 
                    gfx_mode.width, gfx_mode.height, gfx_mode.refresh_rate);
            graphic_state++;  // -> état 5
        } else {
            fprintf(stderr, "Mode graphique non supporté: %dx%d@%dHz, fallback 640x480@60\n",
                    gfx_mode.width, gfx_mode.height, gfx_mode.refresh_rate);
            // Forcer un mode par défaut
            gfx_mode.width = 640;
            gfx_mode.height = 480;
            gfx_mode.refresh_rate = 60;
            graphic_state++;  // -> état 5
        }
    }
}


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
                    handle_graphic_io(run);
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
    return NULL;
}

uint8_t* allocate_framebuffer(int vmfd, size_t size) {
    uint8_t* framebuffer = mmap(NULL, size, PROT_READ | PROT_WRITE, 
                                 MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    if(framebuffer == MAP_FAILED) {
        perror("Failed to allocate framebuffer");
        exit(1);
    }

    struct kvm_userspace_memory_region fb_memreg = {
        .slot = 1,
        .guest_phys_addr = FRAMEBUFFER_PHYS_ADDR,
        .memory_size = size,
        .userspace_addr = (uint64_t)framebuffer,
        .flags = 0,
    };

    if(ioctl(vmfd, KVM_SET_USER_MEMORY_REGION, &fb_memreg) < 0) {
        perror("Failed to set framebuffer region");
        exit(1);
    }
    
    return framebuffer;
}


void update_display_data(uint8_t *fb, gfx_context_t *ctxt) {
    for (int y = 0; y < gfx_mode.height; y++) {
        for (int x = 0; x < gfx_mode.width; x++) {
            int index = (y * gfx_mode.width + x) * 3;
            uint8_t r = fb[index + 0];
            uint8_t g = fb[index + 1];
            uint8_t b = fb[index + 2];
            
            pixel_t color = { .b = b, .g = g, .r = r, .a = 0xFF };
            gfx_background_putpixel(ctxt, x, y, color);
        }
    }
    gfx_background_update(ctxt);
    gfx_present(ctxt);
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
    // Allouer le framebuffer à la taille max supportée
    size_t max_fb_size = compute_framebuffer_size(1920, 1080);
    uint8_t* framebuffer = allocate_framebuffer(vmfd, max_fb_size);

    // Thread for vCPU
    pthread_t vCPU_th;
    thread_input_t args = { .run = run, .vcpufd = vcpufd };
    if (pthread_create(&vCPU_th, NULL, vCPU_thread, &args) != 0)
        err(1, "pthread_create");

    bool done = false;
    while (!done) {
        if (gfx_keypressed() == SDLK_ESCAPE) {
            printf("ESC key pressed: Leaving VM...\n");
            done = true;
        }

        state_t actual_state = graphic_states[graphic_state];

        if(actual_state.op == OP_EMUL_END){ 
            if(!graphic_created){
                // Vérifier que le mode a bien été validé
                if (gfx_mode.width > 0 && gfx_mode.height > 0) {
                    printf("Démarrage de l'affichage %dx%d@%dHz\n",
                           gfx_mode.width, gfx_mode.height, gfx_mode.refresh_rate);
                    ctxt = gfx_create("VM Display", gfx_mode.width, gfx_mode.height);
                    graphic_created = true;
                }
            } else {
                update_display_data(framebuffer, ctxt);
                unsigned int delay_us = 1000000 / gfx_mode.refresh_rate;
                usleep(delay_us);
            }
        }
    }

    pthread_join(vCPU_th, NULL);
    
    if (ctxt) gfx_destroy(ctxt);
    munmap(framebuffer, max_fb_size);
    close(kvmfd);
    return 0;
}