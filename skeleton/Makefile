# TODO
# Top-level Makefile

.PHONY: all guest vmm run clean

# Build everything
all: guest vmm

# Build guest binary
guest:
	$(MAKE) -C guest

# Build hypervisor
vmm:
	$(MAKE) -C vmm

# Run the hypervisor, loading guest.bin
run: all
	./vmm/hypervisor 16777216 ./guest/guest.bin ./vmm/disk.img

# Clean everything
clean:
	$(MAKE) -C guest clean
	$(MAKE) -C vmm clean
