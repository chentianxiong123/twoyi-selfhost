#include <stdint.h>
#include <stddef.h>
#include <unistd.h>

typedef struct {
    void (**preinit_array)(void);
    void (**init_array)(void);
    void (**fini_array)(void);
} structors_array_t;

extern int main(int argc, char **argv, char **envp);
extern void __libc_init(void *raw_args, void (*onexit)(void),
                        int (*slingshot)(int, char **, char **),
                        const structors_array_t *structors)
    __attribute__((noreturn));

__attribute__((noreturn)) void exit(int status) {
    register long x8 __asm__("x8") = 94; /* AArch64 __NR_exit_group */
    register long x0 __asm__("x0") = status;
    __asm__ volatile("svc #0" : : "r"(x8), "r"(x0) : "memory");
    __builtin_unreachable();
}

__attribute__((section(".preinit_array")))
void (*__PREINIT_ARRAY__)(void) = (void (*)(void))(intptr_t)-1;
__attribute__((section(".init_array")))
void (*__INIT_ARRAY__)(void) = (void (*)(void))(intptr_t)-1;
__attribute__((section(".fini_array")))
void (*__FINI_ARRAY__)(void) = (void (*)(void))(intptr_t)-1;

__attribute__((used)) void _start_main(void *raw_args) {
    structors_array_t array = {
        &__PREINIT_ARRAY__, &__INIT_ARRAY__, &__FINI_ARRAY__
    };
    __libc_init(raw_args, NULL, &main, &array);
}

__asm__(".text; .global _start; .type _start,%function; _start:\n"
        "mov x0,sp; b _start_main;\n"
        ".size _start, .-_start");

#ifndef ANDROID81_CRT_ONLY
int main(int argc, char **argv, char **envp) {
    static const char ok[] = "ANDROID81_BIONIC_CRT_OK\n";
    (void)argc; (void)argv; (void)envp;
    (void)write(STDOUT_FILENO, ok, sizeof(ok) - 1);
    return 0;
}
#endif
