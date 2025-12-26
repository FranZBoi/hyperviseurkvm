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
#include "graphic_handler.h"
#include <sys/stat.h>

// REGISTRES POUR LE DISQUE IDE
// Status register on the secondary bus (read-only)
#define DISK_STATUS_REG 0x177
// Command register on the secondary bus (write-only)
#define DISK_CMD_REG 0x177
// Base data register on secondary bus (write-only)
#define DISK_DATA_BASE_REG 0x170
// Hypercalls
#define HYPERCALL_PORT 0x500

// Hypercall shared buffer layout
#define HYPERCALL_BUFSIZE      4096
#define HYPERCALL_RET_OFFSET   (HYPERCALL_BUFSIZE - 8)   

bool done = false;

// Paravirtualized disk 
static int pv_diskfd = -1;
static size_t pv_disksize = 0;

// Hypercall IDs 
#define HC_PRINT_ID        1
#define HC_READ_SECTOR_ID  2
#define HC_TIMER_ID        3
#define HC_SPRITE_DEF_ID   4
#define HC_SPRITE_VIS_ID   5
#define HC_SPRITE_POS_ID   6

sprite_t sprites[MAX_SPRITES];

extern gfx_context_t *ctxt;

static uint8_t *pending_pixels[MAX_SPRITES] = {0};
static uint32_t pending_w[MAX_SPRITES] = {0};
static uint32_t pending_h[MAX_SPRITES] = {0};

static void process_pending_sprites(void)
{
    if (!ctxt) return;

    for (int i = 0; i < MAX_SPRITES; i++) {
        if (pending_pixels[i] && sprites[i].active && sprites[i].texture == NULL) {
            SDL_Texture *tex = gfx_sprite_create(ctxt, pending_pixels[i], pending_w[i], pending_h[i]);
            if (tex) {
                sprites[i].texture = tex;
                sprites[i].width = pending_w[i];
                sprites[i].height = pending_h[i];
            }
            free(pending_pixels[i]);
            pending_pixels[i] = NULL;
        }
    }
}

typedef struct {
    uint32_t sector;
    uint64_t buffer_ptr;
} __attribute__((packed)) hc_disk_t;

typedef struct {
    uint32_t usec;
} __attribute__((packed)) hc_timer_t;

typedef struct {
    uint8_t id;
    uint32_t width;
    uint32_t height;
    uint64_t data_ptr;
} __attribute__((packed)) hc_sprite_def_t;

typedef struct {
    uint8_t id;
    uint8_t visible;
} __attribute__((packed)) hc_sprite_vis_t;

typedef struct {
    uint8_t id;
    uint32_t x;
    uint32_t y;
} __attribute__((packed)) hc_sprite_pos_t;

// Variables globales pour l'hypercall buffer de l'affichage
static uint8_t *hypercall_buffer = NULL;
static uint64_t hypercall_buffer_gpa = 0; // Guest Physical Address

typedef struct {
    struct kvm_run *run;
    int vcpufd;
    uint8_t *mem;        
    size_t ram_size;   
} thread_input_t;

// Hypercall buffer pour le clavier
// Keyboard shared page (separate from hypercall page)
static uint8_t  *kbd_page = NULL;
static uint64_t  kbd_page_gpa = 0;

typedef struct __attribute__((packed)) {
    volatile uint32_t seq;   // incremented by VMM
    volatile uint32_t key;   // SDL_Keycode (32-bit)
} kbd_shm_t;

static inline void kbd_publish(SDL_Keycode key)
{
    if (!kbd_page) return;
    kbd_shm_t *k = (kbd_shm_t*)kbd_page;

    // write key first, then seq (so guest sees a consistent pair)
    k->key = (uint32_t)key;
    __sync_synchronize();      // full barrier
    k->seq = k->seq + 1;
    __sync_synchronize();
}


// Affichage graphique
gfx_mode_t gfx_mode = {};
volatile int graphic_state = 0;
bool graphic_created = false;
gfx_context_t *ctxt = NULL;
// Port série
int serial_state = 0;
bool COM1_config_done = 0;
// Disque
volatile int disk_state = 0;
int disk_fd = -1;
size_t disk_size = 0;
int sector_count = 1;
uint32_t lba_bits = 0;
static uint16_t *sector_data; 
static int sector_offset; 

// MACHINE A ETATS POUR LA LECTURE DU DISQUE IDE
state_t ide_states[] = {
    { OP_WRITE_EQUAL, DISK_CMD_REG, 0x01, 1, NULL }, // Commande de lecture
    { OP_READ_INJECT, DISK_CMD_REG, 0x40, 2, NULL }, // Disk ready
    { OP_WRITE, DISK_DATA_BASE_REG + 2, 0x1, 2, NULL }, // Sector count = 1
    { OP_WRITE, DISK_DATA_BASE_REG+3, NULL, 2, NULL }, // LBA bits 0-7 (secteur faible)
    { OP_WRITE, DISK_DATA_BASE_REG+4, NULL, 2, NULL }, // LBA bits 8-15
    { OP_WRITE, DISK_DATA_BASE_REG+5, NULL, 2, NULL }, // LBA bits 16-23
    { OP_WRITE, DISK_DATA_BASE_REG+6, NULL, 2, NULL }, // LBA bits 24-27 + flag LBA
    { OP_WRITE_EQUAL, DISK_CMD_REG, 0x20, 2, NULL }, // Command: read sectors with retry
    { OP_READ_INJECT, DISK_CMD_REG, 0x40, 2, NULL }, // Wait again for drive to be ready
    { OP_READ_INJECT, DISK_DATA_BASE_REG, NULL, 2, NULL }, // Sending disk data
    { OP_EMUL_END, 0, 0, 0, NULL }
};
// Buffer pour stocket la lecture d'un secteur du disque
static uint8_t sector_buffer[512];

// INTERRUPTIONS 
int vmfd = -1;

// LECTURE DU DISQUE IDE
void read_sector(int sector) {
    off_t offset = sector * 512;
    
    if (offset + 512 > disk_size) {
        fprintf(stderr, "Sector %u out of bounds (disk_size=%zu)\n", sector, disk_size);
        memset(sector_buffer, 0, 512);
        return;
    }
    
    ssize_t bytes_read = pread(disk_fd, sector_buffer, 512, offset);
    if (bytes_read != 512) {
        fprintf(stderr, "Failed to read sector %u (read %zd bytes)\n", sector, bytes_read);
        memset(sector_buffer, 0, 512);
    } 
}

// Convertit une adresse guest en adresse hôte
void* guest_to_host(uint64_t guest_addr, uint8_t *mem, size_t ram_size) {
    if (guest_addr >= ram_size) {
        fprintf(stderr, "ERROR: Guest address 0x%lx out of bounds (RAM: %zu)\n", 
                guest_addr, ram_size);
        return NULL;
    }
    return mem + guest_addr;
}

void hypercall_handler(uint16_t hc_id, uint8_t *mem, size_t ram_size)
{
    if (!hypercall_buffer) {
        fprintf(stderr, "ERROR: Hypercall buffer not initialized\n");
        return;
    }

    uint64_t *hc_ret = (uint64_t *)(hypercall_buffer + HYPERCALL_RET_OFFSET);
    *hc_ret = (uint64_t)-1;

    switch (hc_id) {

        case HC_READ_SECTOR_ID: {
            hc_disk_t *params = (hc_disk_t *)hypercall_buffer;
            uint32_t sector = params->sector;
            uint64_t buffer_gpa = params->buffer_ptr;

            void *buffer_hva = guest_to_host(buffer_gpa, mem, ram_size);
            if (!buffer_hva) { *hc_ret = (uint64_t)-2; return; }

            if (pv_diskfd < 0) { *hc_ret = (uint64_t)-3; return; }

            off_t offset = (off_t)sector * 512;
            if ((size_t)(offset + 512) > pv_disksize) {
                memset(buffer_hva, 0, 512);
                *hc_ret = (uint64_t)-4;
                return;
            }

            ssize_t bytes_read = pread(pv_diskfd, buffer_hva, 512, offset);
            if (bytes_read != 512) { *hc_ret = (uint64_t)-5; return; }

            *hc_ret = 0;
            break;
        }

        case HC_TIMER_ID: {
            hc_timer_t *params = (hc_timer_t *)hypercall_buffer;
            usleep(params->usec);
            *hc_ret = 0;
            break;
        }

        case HC_SPRITE_DEF_ID: {
            hc_sprite_def_t *params = (hc_sprite_def_t *)hypercall_buffer;
            uint8_t  id = params->id;
            uint32_t w  = params->width;
            uint32_t h  = params->height;
            uint64_t data_gpa = params->data_ptr;

            if (id >= MAX_SPRITES) { *hc_ret = (uint64_t)-20; return; }
            if (w == 0 || h == 0)  { *hc_ret = (uint64_t)-21; return; }

            void *data_hva = guest_to_host(data_gpa, mem, ram_size);
            if (!data_hva) { *hc_ret = (uint64_t)-22; return; }

            // reset previous content
            if (sprites[id].active && sprites[id].texture) {
                gfx_sprite_destroy(sprites[id].texture);
                sprites[id].texture = NULL;
            }
            if (pending_pixels[id]) {
                free(pending_pixels[id]);
                pending_pixels[id] = NULL;
            }

            // copy pixels from guest into host buffer 
            size_t nbytes = (size_t)w * (size_t)h * 4u;
            pending_pixels[id] = (uint8_t*)malloc(nbytes);
            if (!pending_pixels[id]) { *hc_ret = (uint64_t)-23; return; }

            memcpy(pending_pixels[id], data_hva, nbytes);
            pending_w[id] = w;
            pending_h[id] = h;

            sprites[id].active = true;
            sprites[id].visible = false;
            sprites[id].x = 0;
            sprites[id].y = 0;

            if (ctxt) {
                SDL_Texture *tex = gfx_sprite_create(ctxt, pending_pixels[id], w, h);
                if (tex) {
                    sprites[id].texture = tex;
                    sprites[id].width = w;
                    sprites[id].height = h;
                    free(pending_pixels[id]);
                    pending_pixels[id] = NULL;
                } else {
                    *hc_ret = (uint64_t)-24;
                    return;
                }
            }

            *hc_ret = 0;
            break;
        }

        case HC_SPRITE_VIS_ID: {
            hc_sprite_vis_t *params = (hc_sprite_vis_t *)hypercall_buffer;
            if (params->id >= MAX_SPRITES || !sprites[params->id].active) { *hc_ret = (uint64_t)-30; return; }
            sprites[params->id].visible = (params->visible != 0);
            *hc_ret = 0;
            break;
        }

        case HC_SPRITE_POS_ID: {
            hc_sprite_pos_t *params = (hc_sprite_pos_t *)hypercall_buffer;
            if (params->id >= MAX_SPRITES || !sprites[params->id].active) { *hc_ret = (uint64_t)-40; return; }
            sprites[params->id].x = params->x;
            sprites[params->id].y = params->y;
            *hc_ret = 0;
            break;
        }

        default:
            *hc_ret = (uint64_t)-100;
            break;
    }
}



void disk_io_handler(struct kvm_run *run, size_t disk_size, volatile int* disk_state){
    state_t actual_state = ide_states[*disk_state];
    
    //printf("[DISK DEBUG] État: %d, Port: 0x%x, Direction: %s\n", *disk_state, run->io.port,run->io.direction == KVM_EXIT_IO_OUT ? "OUT" : "IN");
    
    if (actual_state.op == OP_WRITE_EQUAL) {
        if (run->io.direction == KVM_EXIT_IO_OUT) {
            uint8_t *addr = (uint8_t *)run + run->io.data_offset;
            uint32_t value;

            switch (run->io.size) {
                case 1: value = *(uint8_t *)addr; break;
                case 2: value = *(uint16_t *)addr; break;
                case 4: value = *(uint32_t *)addr; break;
                default:
                    fprintf(stderr, "Unsupported size\n");
                    value = 0;
                    break;
            }

            if(value == actual_state.value){
                (*disk_state)++;

                if(actual_state.value == 0x20){
                    read_sector(lba_bits);
                    sector_data = (uint16_t*)sector_buffer;
                    sector_offset = 0;
                }
            }
        }
    }
    else if(actual_state.op == OP_WRITE){
        if (run->io.direction == KVM_EXIT_IO_OUT) {
            uint8_t *addr = (uint8_t *)run + run->io.data_offset;
            uint32_t value;

            switch (run->io.size) {
                case 1: value = *(uint8_t *)addr; break;
                case 2: value = *(uint16_t *)addr; break;
                case 4: value = *(uint32_t *)addr; break;
                default: value = 0; break;
            }

            if(actual_state.port == DISK_DATA_BASE_REG + 2){
                sector_count = value;
            }
            else if (actual_state.port == DISK_DATA_BASE_REG + 3) {
                lba_bits = (lba_bits & 0xFFFFFF00) | value;
            } else if (actual_state.port == DISK_DATA_BASE_REG + 4) {
                lba_bits = (lba_bits & 0xFFFF00FF) | (value << 8);
            } else if (actual_state.port == DISK_DATA_BASE_REG + 5) {
                lba_bits = (lba_bits & 0xFF00FFFF) | (value << 16);
            } else if (actual_state.port == DISK_DATA_BASE_REG + 6) {
                lba_bits = (lba_bits & 0xF0FFFFFF) | ((value & 0x0F) << 24);
            }

            (*disk_state)++;
        }
    }
    else if (actual_state.op == OP_READ_INJECT) {
        if (run->io.direction == KVM_EXIT_IO_IN) {
            uint8_t *addr = (uint8_t *)run + run->io.data_offset;

            if(actual_state.port == DISK_DATA_BASE_REG){
                uint16_t val = sector_data[sector_offset];
                
                *((uint16_t *)addr) = val;  
                
                sector_offset++;
                if(sector_offset >= 256){
                    (*disk_state)++;
                }
            }
            else{
                switch (run->io.size) {
                    case 1: *addr = actual_state.value; break;
                    case 2: *((uint16_t *)addr) = actual_state.value; break;
                    case 4: *((uint32_t *)addr) = actual_state.value; break;
                }
                (*disk_state)++;
            }
        }
    }

    // Vérifier si c'est la fin de la lecture. Si oui, remettre la machine a états a 0
    actual_state = ide_states[*disk_state];
    if (actual_state.op == OP_EMUL_END) {
        (*disk_state) = 0;
    }
}


void *vCPU_thread(void *arg) {
    thread_input_t *args = (thread_input_t *)arg;
    struct kvm_run *run = args->run;
    int vcpufd = args->vcpufd;
    uint8_t *mem = args->mem;         
    size_t ram_size = args->ram_size; 
    
    while(!done){
        // Runs the vCPU until encountering a VM_EXIT (blocking call)
        if (ioctl(vcpufd, KVM_RUN, NULL) < 0)
            err(1, "Error: KVM_RUN");
        
        switch (run->exit_reason) { // See struct kvm_run in "(6) Create a vCPU"
            case KVM_EXIT_IO:
                if (run->io.port == HYPERCALL_PORT && run->io.direction == KVM_EXIT_IO_OUT) {
                    uint8_t *data = (uint8_t *)run + run->io.data_offset;
                    uint16_t hc_id;
                    
                    if (run->io.size == 2) {
                        hc_id = *(uint16_t *)data;
                    } else if (run->io.size == 1) {
                        hc_id = *(uint8_t *)data;
                    } else {
                        fprintf(stderr, "ERROR: Invalid hypercall size: %u\n", run->io.size);
                        break;
                    }
                    
                    hypercall_handler(hc_id, mem, ram_size);
                    break;
                }
                // Port-Mapped I/O (PMIO)
                if(run->io.port >= COM1_PORT && run->io.port <= COM1_PORT+5){
                    // Serial port 
                    serial_io_handler(run, &serial_state, &COM1_config_done);
                }
                if(run->io.port == GRAPHIC_DATA_BASE_REG || run->io.port == GRAPHIC_STATUS_REG || run->io.port == GRAPHIC_CMD_REG){
                    // Affichage graphique
                    graphic_io_handler(run, &graphic_state, &gfx_mode);
                }
                if(run->io.port >= DISK_DATA_BASE_REG && run->io.port <= DISK_STATUS_REG){
                    disk_io_handler(run, disk_size, &disk_state);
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

void inject_irq(int irq_number) {
    if (vmfd < 0) return;

    struct kvm_irq_level irq_level;
    irq_level.irq = irq_number;
    
    // Niveau 1 (Actif)
    irq_level.level = 1;
    if (ioctl(vmfd, KVM_IRQ_LINE, &irq_level) < 0)
        perror("KVM_IRQ_LINE high");
        
    // Niveau 0 (Inactif)
    irq_level.level = 0;
    if (ioctl(vmfd, KVM_IRQ_LINE, &irq_level) < 0)
        perror("KVM_IRQ_LINE low");
}

void *timer_thread(void *arg) {
    while (!done) {
        usleep(33333); // 30fps 
        inject_irq(0);  
    }
    return NULL;
}


int main(int argc, char **argv)
{
    if (argc != 5) {
        err(1, "Usage: %s <ram_size> <guest_path> <ide_disk_image> <pv_disk_image>", argv[0]);
    }

    u_int ram_size = atoi(argv[1]);
    char *guest_path = argv[2];
    char *ide_disk_path = argv[3];
    char *pv_disk_path  = argv[4];

    // Check the KVM version
    int kvmfd = open("/dev/kvm", O_RDWR | O_CLOEXEC);
    if (kvmfd < 0)
        err(1, "Failed opening kvm device");

    int version = ioctl(kvmfd, KVM_GET_API_VERSION, NULL);
    if (version < 0)
        err(1, "KVM_GET_API_VERSION failed");

    if (version != KVM_API_VERSION)
        errx(1, "Error: KVM_GET_API_VERSION %d, expected %d!", version, KVM_API_VERSION);

    // Create VM
    vmfd = ioctl(kvmfd, KVM_CREATE_VM, 0);
    if (vmfd < 0)
        err(1, "Error: KVM_CREATE_VM failed");

    // Allocate RAM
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

    // Interrupt
    if (ioctl(vmfd, KVM_CREATE_IRQCHIP, NULL) < 0)
        err(1, "Error: KVM_CREATE_IRQCHIP failed");

    struct kvm_irqchip irqchip = {
        .chip_id = 0, // PIC1 (Master)
    };

    // 1. Lire la config actuelle
    if (ioctl(vmfd, KVM_GET_IRQCHIP, &irqchip) < 0)
        err(1, "Error: KVM_GET_IRQCHIP");

    // 2. Activer Auto-EOI
    irqchip.chip.pic.auto_eoi = 1;

    // 3. Appliquer la config
    if (ioctl(vmfd, KVM_SET_IRQCHIP, &irqchip) < 0)
        err(1, "Error: KVM_SET_IRQCHIP");

    // Create VCPU
    int vcpufd = ioctl(vmfd, KVM_CREATE_VCPU, 0);
    if (vcpufd < 0)
        err(1, "Error: KVM_CREATE_VCPU");

    int vcpu_mmap_sz = ioctl(kvmfd, KVM_GET_VCPU_MMAP_SIZE, NULL);
    if (vcpu_mmap_sz < 0)
        err(1, "Error: KVM_GET_VCPU_MMAP_SIZE");

    if (vcpu_mmap_sz < (int)sizeof(struct kvm_run))
        err(1, "Error: KVM_GET_VCPU_MMAP_SIZE unexpectedly small");

    struct kvm_run *run = mmap(NULL, vcpu_mmap_sz, PROT_READ | PROT_WRITE, MAP_SHARED, vcpufd, 0);
    if (run == MAP_FAILED)
        err(1, "Error: Failed to mmap vCPU");

    // Init SREGS
    struct kvm_sregs sregs;
    if (ioctl(vcpufd, KVM_GET_SREGS, &sregs) < 0)
        err(1, "Error: KVM_GET_SREGS");

    sregs.cs.base = 0; sregs.cs.selector = 0;
    sregs.ds.base = 0; sregs.ds.selector = 0;
    sregs.es.base = 0; sregs.es.selector = 0;
    sregs.ss.base = 0; sregs.ss.selector = 0;

    if (ioctl(vcpufd, KVM_SET_SREGS, &sregs) < 0)
        err(1, "Error: KVM_SET_SREGS");

    // Init REGS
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

    // Map hypercall buffer at end of guest RAM for display
    hypercall_buffer_gpa = ram_size - 4096;
    hypercall_buffer = mem + hypercall_buffer_gpa;
    memset(hypercall_buffer, 0, 4096);
    printf("Hypervisor: Hypercall buffer mapped at GPA 0x%lx (HVA=%p)\n", hypercall_buffer_gpa, hypercall_buffer);

    // Hypercall buffer for keyboard
    kbd_page_gpa = ram_size - 8192;
    kbd_page = mem + kbd_page_gpa;
    memset(kbd_page, 0, 4096);
    printf("Keyboard SHM mapped at GPA 0x%lx HVA %p\n", kbd_page_gpa, kbd_page);

    // Allocate framebuffer
    size_t max_fb_size = compute_framebuffer_size(1920, 1080);
    uint8_t* framebuffer = allocate_framebuffer(vmfd, max_fb_size);

    // Open IDE disk (emulated)
    disk_fd = open(ide_disk_path, O_RDWR);
    if (disk_fd < 0)
        err(1, "Failed to open IDE disk image: %s", ide_disk_path);

    struct stat st;
    if (fstat(disk_fd, &st) < 0)
        err(1, "Failed to stat IDE disk image");
    disk_size = st.st_size;

    // Open PV disk (paravirtualized)
    pv_diskfd = open(pv_disk_path, O_RDONLY);
    if (pv_diskfd < 0)
        err(1, "Failed to open PV disk image: %s", pv_disk_path);

    struct stat stpv;
    if (fstat(pv_diskfd, &stpv) < 0)
        err(1, "Failed to stat PV disk image");
    pv_disksize = stpv.st_size;

    // Thread for vCPU
    pthread_t vCPU_th;
    thread_input_t args = {
        .run = run,
        .vcpufd = vcpufd,
        .mem = mem,
        .ram_size = ram_size
    };
    if (pthread_create(&vCPU_th, NULL, vCPU_thread, &args) != 0)
        err(1, "pthread_create");
    
    // Thread pour les interruptions timer
    pthread_t timer_th;
    bool timer_done = false; 
    if (pthread_create(&timer_th, NULL, timer_thread, &timer_done) != 0) {
        err(1, "pthread_create timer");
    }

    // Display loop
    while (!done) {
        SDL_Keycode key = gfx_keypressed();

        if (key == SDLK_ESCAPE) {
            printf("ESC key pressed: Leaving VM...\n");
            done = true;
            timer_done = true;
        } else if (key != 0) {
            kbd_publish(key);
            inject_irq(1);
        }


        state_t actual_state = graphic_states[graphic_state];
        if (actual_state.op == OP_EMUL_END) {
            if (!graphic_created) {
                if (gfx_mode.width > 0 && gfx_mode.height > 0) {
                    printf("Démarrage de l'affichage %dx%d@%dHz\n",
                           gfx_mode.width, gfx_mode.height, gfx_mode.refresh_rate);
                    ctxt = gfx_create("VM Display", gfx_mode.width, gfx_mode.height);
                    process_pending_sprites();
                    graphic_created = true;
                }
            } else {
                process_pending_sprites();
                update_display_data(framebuffer, ctxt, gfx_mode, sprites);
                unsigned int delay_us = 1000000 / gfx_mode.refresh_rate;
                usleep(delay_us);
            }
        }
    }

    pthread_join(vCPU_th, NULL);
    pthread_join(timer_th, NULL);

    if (ctxt) gfx_destroy(ctxt);
    munmap(framebuffer, max_fb_size);
    close(pv_diskfd);
    close(disk_fd);
    close(kvmfd);
    return 0;
}
