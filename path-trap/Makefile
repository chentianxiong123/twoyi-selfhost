CC ?= cc
AARCH64_CC ?= aarch64-linux-gnu-gcc
CFLAGS ?= -O2 -g -Wall -Wextra -Werror -std=c11

.PHONY: all check check-qemu clean
all: path_trap

path_trap: path_trap.c ../p0/guest_root.c ../p0/guest_root.h
	$(CC) $(CFLAGS) -o $@ path_trap.c ../p0/guest_root.c

path_trap.aarch64: path_trap.c ../p0/guest_root.c ../p0/guest_root.h
	$(AARCH64_CC) $(CFLAGS) -o $@ path_trap.c ../p0/guest_root.c

check: path_trap
	./run-check.sh

check-qemu: path_trap.aarch64
	./run-qemu-check.sh

clean:
	rm -f path_trap path_trap.aarch64
