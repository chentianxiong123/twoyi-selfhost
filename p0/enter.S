.text
.align 2
.global p0_enter
.type p0_enter, %function
p0_enter:
    mov sp, x0
    cbz x2, 1f
    msr tpidr_el0, x2
1:
    mov x0, #0
    br x1
.size p0_enter, .-p0_enter
