CC = aarch64-linux-gnu-gcc
HOSTCC ?= cc
AS = aarch64-linux-gnu-as
LD = aarch64-linux-gnu-ld
QEMU ?= qemu-aarch64
REAL_INTERP ?= /usr/aarch64-linux-gnu/lib/ld-linux-aarch64.so.1
REAL_LIBDIR ?= /usr/aarch64-linux-gnu/lib
CFLAGS := -O2 -Wall -Wextra -Werror -static
LDFLAGS := -static
.PHONY: all clean check check-fixtures check-real check-root
all: p0_runner guest_exit guest_interp_main interp interp_guest p1_dyn p1_relr p1_tls p1_interp root_fixture p1_real guest_root_test
p0_runner: p0_runner.o enter.o guest_root.o
	$(CC) $(LDFLAGS) -o $@ $^
p0_runner.o: p0_runner.c
	$(CC) $(CFLAGS) -c -o $@ $<
guest_root.o: guest_root.c guest_root.h
	$(CC) $(CFLAGS) -c -o $@ guest_root.c

guest_root_test: guest_root_test.c guest_root.c guest_root.h
	$(HOSTCC) -O2 -Wall -Wextra -Werror -std=c11 -o $@ guest_root_test.c guest_root.c
enter.o: enter.S
	$(AS) -o $@ $<
guest_exit: guest_exit.o
	$(LD) -static -e _start -Ttext=0x40000000 -o $@ $<
guest_exit.o: guest_exit.S
	$(AS) -o $@ $<

interp: interp.o
	$(LD) -static -e _start -Ttext=0x50000000 -o $@ $<

interp.o: interp.S
	$(AS) -o $@ $<

guest_interp_main: guest_interp_main.o
	$(LD) -static -e _start -Ttext=0x40000000 -o $@ $<

guest_interp_main.o: guest_interp_main.S
	$(AS) -o $@ $<

interp_guest: guest_interp_main make_interp_fixture.py
	python3 make_interp_fixture.py guest_interp_main interp_guest

p1_dyn: p1_dyn.o
	$(LD) -pie -nostdlib -e _start -Ttext-segment=0 -o $@ $<

p1_dyn.o: p1_dyn.S
	$(AS) -o $@ $<

p1_relr: p1_dyn.o
	$(LD) -pie -z pack-relative-relocs -nostdlib -e _start -Ttext-segment=0 -o $@ $<

p1_tls: p1_tls.o
	$(LD) -pie -nostdlib -e _start -Ttext-segment=0 -o $@ $<

p1_tls.o: p1_tls.S
	$(AS) -o $@ $<

p1_interp: p1_interp.o
	$(LD) -pie --no-dynamic-linker -nostdlib -e _start -Ttext-segment=0 -o $@ $<

p1_interp.o: p1_interp.S
	$(AS) -o $@ $<

root_fixture: p1_interp p1_dyn make_root_fixture.py
	python3 make_root_fixture.py root_fixture p1_interp p1_dyn

p1_real: p1_real.c
	$(CC) -O2 -Wall -Wextra -Werror -fPIE -pie -pthread -Wl,-rpath,$(REAL_LIBDIR) -o $@ $<

check: check-fixtures check-real

check-fixtures: p0_runner guest_exit guest_interp_main interp interp_guest p1_dyn p1_relr p1_tls p1_interp root_fixture guest_root_test
	./guest_root_test
	set +e; $(QEMU) ./p0_runner ./guest_exit; rc=$$?; set -e; test $$rc -eq 42
	set +e; P0_INTERP=./interp $(QEMU) ./p0_runner ./interp_guest; rc=$$?; set -e; test $$rc -eq 43
	set +e; P0_FIXTURE_ABI=1 P0_INTERP=./interp $(QEMU) ./p0_runner ./p1_dyn; rc=$$?; set -e; test $$rc -eq 42
	set +e; P0_FIXTURE_ABI=1 P0_INTERP=./interp $(QEMU) ./p0_runner ./p1_tls; rc=$$?; set -e; test $$rc -eq 90
	set +e; P0_FIXTURE_ABI=1 P0_INTERP=./p1_interp $(QEMU) ./p0_runner ./p1_dyn; rc=$$?; set -e; test $$rc -eq 42
	set +e; P0_FIXTURE_ABI=1 P0_INTERP=./p1_interp $(QEMU) ./p0_runner ./p1_relr; rc=$$?; set -e; test $$rc -eq 42
	set +e; P0_FIXTURE_ABI=1 P0_ROOT=./root_fixture $(QEMU) ./p0_runner /bin/p1_dyn; rc=$$?; set -e; test $$rc -eq 42

check-root: guest_root_test
	./guest_root_test

check-real: p0_runner p1_dyn p1_relr p1_real
	set +e; env -u P0_FIXTURE_ABI -u P0_ROOT P0_INTERP=$(REAL_INTERP) $(QEMU) ./p0_runner ./p1_dyn; rc=$$?; set -e; test $$rc -eq 42
	set +e; env -u P0_FIXTURE_ABI -u P0_ROOT P0_INTERP=$(REAL_INTERP) $(QEMU) ./p0_runner ./p1_relr; rc=$$?; set -e; test $$rc -eq 42
	env -u P0_FIXTURE_ABI -u P0_ROOT P0_INTERP=$(REAL_INTERP) $(QEMU) ./p0_runner ./p1_real
clean:
	rm -f p0_runner guest_exit guest_interp_main interp interp_guest p1_dyn p1_relr p1_tls p1_interp p1_real guest_root_test *.o
	rm -rf root_fixture
