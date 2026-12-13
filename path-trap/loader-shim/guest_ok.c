/* Static PIE guest used to validate loader_shim's ELF/auxv handoff.
 * Raw syscalls only; no libc, no relocations needed by this code.
 */
#include <stdint.h>

static long sc3(long n, long a, long b, long c) {
    register long x8 __asm__("x8") = n;
    register long x0 __asm__("x0") = a;
    register long x1 __asm__("x1") = b;
    register long x2 __asm__("x2") = c;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x1), "r"(x2), "r"(x8) : "memory");
    return x0;
}

void _start(void) {
    static const char msg[] = "GUEST_OK\n";
    sc3(64 /* write */, 1, (long)msg, sizeof(msg) - 1);
    sc3(93 /* exit */, 0, 0, 0);
    for (;;) {}
}
