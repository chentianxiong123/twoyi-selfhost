.section .rodata
marker:
    .ascii "STATIC_BEFORE_OPENAT\n"
path:
    .asciz "/system/bin/true"
.text
.global _start
.type _start, %function
_start:
    // The control launcher routes stdout to the report across kernel exec.
    mov x0, #1
    adr x1, marker
    mov x2, #(path - marker)
    mov x8, #64
    svc #0
    mov x0, #-100
    adr x1, path
    mov x2, #0
    mov x3, #0
    mov x8, #56
    svc #0
    mov x0, #43
    mov x8, #94
    svc #0
1:
    b 1b
.size _start, .-_start
