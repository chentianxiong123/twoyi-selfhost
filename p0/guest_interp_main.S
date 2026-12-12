.text
.align 2
.global _start
.type _start, %function
_start:
    mov x0, #43
    mov x8, #93
    svc #0
1:
    b 1b
.size _start, .-_start
