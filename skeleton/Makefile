# Top-level Makefile

.PHONY: all guest vmm run clean
RAMSIZE := 16777216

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
	./vmm/hypervisor $(RAMSIZE) ./guest/guest.bin ./vmm/image.data ./vmm/image.data

# Clean everything
clean:
	$(MAKE) -C guest clean
	$(MAKE) -C vmm clean
