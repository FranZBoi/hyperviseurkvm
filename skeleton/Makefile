# Top-level Makefile (skeleton/Makefile)

.PHONY: all guest vmm tools disk insert insert-images run clean disk-clean

RAMSIZE   ?= 16777216

GUEST_DIR := guest
VMM_DIR   := vmm
TOOLS_DIR := $(VMM_DIR)/disk

DISK_IMG  ?= $(VMM_DIR)/disk.img
# Taille en bytes (comme ton create_disk.c le demande)
DISK_SIZE ?= 33554432

CC      ?= gcc
CFLAGS  ?= -O2 -Wall -Wextra

TOOLS := $(TOOLS_DIR)/create_disk $(TOOLS_DIR)/disk_insert

# ----------------------------
# Build everything
all: guest vmm tools

guest:
	$(MAKE) -C $(GUEST_DIR)

vmm:
	$(MAKE) -C $(VMM_DIR)

# ----------------------------
# Build host tools
tools: $(TOOLS)

$(TOOLS_DIR)/create_disk: $(TOOLS_DIR)/create_disk.c
	$(CC) $(CFLAGS) -o $@ $<

$(TOOLS_DIR)/disk_insert: $(TOOLS_DIR)/disk_insert.c
	$(CC) $(CFLAGS) -o $@ $<

# ----------------------------
# Disk image creation
disk: tools
	$(TOOLS_DIR)/create_disk $(DISK_IMG) $(DISK_SIZE)

disk-clean:
	rm -f $(DISK_IMG)

# ----------------------------
# Insert a single file (generic target)
# Usage: make insert FILE=path/to/img.raw OFFSET=1048576
insert: tools
	@test -n "$(FILE)" || (echo "FILE is required. Example: make insert FILE=img.raw OFFSET=0"; exit 2)
	@test -n "$(OFFSET)" || (echo "OFFSET is required. Example: make insert FILE=img.raw OFFSET=0"; exit 2)
	$(TOOLS_DIR)/disk_insert $(DISK_IMG) $(FILE) $(OFFSET)

# Insert multiple files using IMAGE_SPECS="file@offset file@offset ..."
# Example:
# make insert-images IMAGE_SPECS="imgs/a.raw@0 imgs/b.raw@1048576"
insert-images: tools
	@test -n "$(IMAGE_SPECS)" || (echo "IMAGE_SPECS is required (e.g. \"a.raw@0 b.raw@512\")."; exit 2)
	@set -e; \
	for spec in $(IMAGE_SPECS); do \
		f=$${spec%@*}; o=$${spec#*@}; \
		echo "Inserting $$f at offset $$o into $(DISK_IMG)"; \
		$(TOOLS_DIR)/disk_insert $(DISK_IMG) $$f $$o; \
	done

# ----------------------------
# Run
# NOTE: adapte la ligne ci-dessous selon la nouvelle signature de ton hyperviseur (partie 3),
# typiquement en ajoutant $(DISK_IMG) comme argument "image disque".
run: all disk
	./vmm/hypervisor $(RAMSIZE) ./guest/guest.bin $(DISK_IMG) ./vmm/image.data

# ----------------------------
# Clean
clean:
	$(MAKE) -C $(GUEST_DIR) clean
	$(MAKE) -C $(VMM_DIR) clean
	rm -f $(TOOLS)
