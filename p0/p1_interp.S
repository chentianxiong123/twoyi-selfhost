.text
.align 2
.global _start
.type _start,%function
_start:
    // Prove this interpreter's own R_AARCH64_RELATIVE was applied.
    adrp x2, reloc_slot
    add x2, x2, :lo12:reloc_slot
    ldr x1, [x2]
    adrp x3, target
    add x3, x3, :lo12:target
    cmp x1, x3
    b.ne bad
    // Locate AT_ENTRY in the initial stack and transfer to the main ELF.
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
    cbz x10, bad
    cmp x10, #9
    b.eq 5f
    add x9, x9, #16
    b 4b
5:
    ldr x11, [x9, #8]
    br x11
bad:
    mov x0, #77
    mov x8, #93
    svc #0
6:
    b 6b
.data
.align 3
reloc_slot:
    .quad target
.hidden target
.type target,%object
target:
    .quad 0
