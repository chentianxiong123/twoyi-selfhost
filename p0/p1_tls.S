.text
.align 2
.global _start
.type _start,%function
_start:
    mrs x1, tpidr_el0
    ldrb w0, [x1]
    mov x8, #93
    svc #0
.section .tdata,"awT",@progbits
.align 3
.byte 90
