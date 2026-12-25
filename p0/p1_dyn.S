.text
.global _start
.type _start,%function
_start:
    adrp x2, reloc_slot
    add x2, x2, :lo12:reloc_slot
    ldr x1, [x2]
    adrp x3, target
    add x3, x3, :lo12:target
    cmp x1, x3
    cset w0, eq
    mov w1, #43
    mov w2, #42
    cmp w0, #1
    csel w0, w2, w1, eq
    mov x8, #93
    svc #0
.data
.align 3
.global reloc_slot
reloc_slot:
    .quad target
.hidden target
.type target,%object
target:
    .quad 0
