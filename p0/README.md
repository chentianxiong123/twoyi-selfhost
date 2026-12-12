# P0/P1 ARM64 ELF handoff experiment

This local research prototype maps AArch64 ELF PT_LOAD segments, builds an
initial stack, and enters the executable or its PT_INTERP. It runs under
qemu-aarch64 on Linux; it is not an Android container.

## Responsibility boundary

The default (`abi=interpreter-owned`) maps the executable and interpreter and
hands control to the interpreter. The real interpreter performs its own
relocation, loads dependencies, relocates the executable, and initializes TLS.
The runner must not pre-relocate a real linker or substitute its own toy TCB.

`P0_FIXTURE_ABI=1` enables the older handcrafted fixture ABI: relative RELA/RELR
relocations and a minimal PT_TLS image placed directly at TPIDR_EL0. This mode
exists only to keep those narrow mapping fixtures reproducible. It is neither
Bionic nor the ABI used by the real-linker tests.

P0_ROOT opens the main ELF and its absolute PT_INTERP through guest_root.c.
That resolver walks from a pinned root directory fd, clamps parent traversal,
and resolves absolute and relative symlinks within the guest tree. It currently
supports non-creating opens only. It does not intercept guest syscalls or
translate the linker's later openat calls; it is an initial-executable path
resolver, not a complete fakechroot view or security boundary.

## Reproduce

    make
    make check

`make check` includes seven handcrafted fixtures and three real-interpreter
tests. `make check-real` runs just the latter. Defaults are:

    REAL_INTERP=/usr/aarch64-linux-gnu/lib/ld-linux-aarch64.so.1
    REAL_LIBDIR=/usr/aarch64-linux-gnu/lib

The real libc test uses that host fixture library path as its RUNPATH. This
deliberately avoids claiming any guest runtime path translation. Toolchain:
qemu-aarch64 10.0.13, aarch64-linux-gnu-gcc 14.2.0, GNU Make 4.4.1.

## Android 13 linker slice (Debian/QEMU diagnostic)

The Debian fixture also runs the real Android 13 system/bin/true and false
from the unpacked guest tree. The command used a generated host overlay whose
system/lib64 absolute APEX symlinks resolve to Debian absolute files:

    python3 make_android13_host_overlay.py GUEST13 OVERLAY
    P0_ROOT=GUEST13 qemu-aarch64 -L OVERLAY ./p0_runner /system/bin/true

The observed exits were 0 and 1 for true and false. This proves a slice of
runner -> Android 13 linker64 -> Bionic dependencies. The overlay is a
diagnostic host artifact, not the product path layer: QEMU user mode still
does not translate arbitrary guest absolute syscalls. A phone implementation
must provide runtime path/exec handling in its own process before this becomes
an Android guest result.

## Evidence levels

- [verified locally] Static ELF and handcrafted PT_INTERP entry: exit 42/43.
- [verified locally, native Linux] Guest-root resolver: absolute/relative paths,
  relative and absolute symlinks, parent traversal, escaping symlink rejection,
  and trailing slash directory behavior.
- [verified locally, fixture ABI] Relative RELA, packed RELR, a toy PT_TLS byte,
  a PIE interpreter, and opening main/interpreter relative to P0_ROOT.
- [verified locally, real glibc interpreter] RELA and RELR executables both exit
  42 without runner relocation or TLS preparation.
- [verified locally, real glibc interpreter/libc] A normal dynamic PIE runs its
  constructor, malloc/free, pthread_create/join, independent initialized
  thread-local values, and independent errno; it prints PASS and exits 0.
- [verified source contract] The initial stack provides argc/argv, empty envp,
  AT_PHDR/PHENT/PHNUM, AT_BASE, AT_ENTRY, AT_PAGESZ, AT_RANDOM, AT_EXECFN,
  and AT_SECURE inherited from the runner (a missing entry is an error).
- [verified on Debian/QEMU, real Bionic binaries] Android 13 toybox true/false
  exit 0/1 after the single AT_SECURE fix; same-compiler unpatched controls
  crash at 0x135. Android 8.1 toybox true/false and shell builtins also run via
  this runner. Both use explicit diagnostic QEMU path prefixes, not a complete
  self-owned path adapter. The 8.1 shell reads /system/build.prop and prints
  the expected version. External program startup currently fails before execve.

## Limits

P0_ROOT resolves main/interpreter paths with a rootfd resolver. Guest syscalls
are not translated. `/proc`,
runtime library paths, identity and exec still expose the host/QEMU context.
This is not a security boundary.

The stack has one argv, no environment, fixed test AT_RANDOM bytes, hardcoded
4096-byte AT_PAGESZ and incomplete auxv. ELF validation is minimal, ET_EXEC uses
MAP_FIXED, and loading temporarily uses RWX pages before segment mprotect.
These choices have not been validated for an Android App and are not release
implementation guidance.

[not verified] Bionic thread/TLS isolation, Android UID/SELinux/targetSDK
execution rules, guest open/exec path handling, virtual identity and process
lifecycle, Binder, graphics, init, framework or startup speed. Linux glibc
thread success does not establish any of those Android properties.
