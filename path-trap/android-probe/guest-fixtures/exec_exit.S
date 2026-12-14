.text
.global _start
.type _start, %function
_start:
    mov x0, #42
    mov x8, #94
    svc #0
1:
    b 1b
.size _start, .-_start
