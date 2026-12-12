.text
.align 2
.global _start
.type _start, %function
_start:
    mov x9, sp
    ldr x10, [x9]
    add x9, x9, #8
1:
    cbz x10, 2f
    add x9, x9, #8
    sub x10, x10, #1
    b 1b
2:
    add x9, x9, #8
3:
    ldr x10, [x9], #8
    cbnz x10, 3b
4:
    ldr x10, [x9]
    cbz x10, 6f
    cmp x10, #9
    b.ne 5f
    ldr x11, [x9, #8]
    br x11
5:
    add x9, x9, #16
    b 4b
6:
    mov x0, #127
    mov x8, #93
    svc #0
7:
    b 7b
.size _start, .-_start
