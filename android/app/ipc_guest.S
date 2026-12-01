// SPDX-License-Identifier: GPL-3.0-or-later
// Loaded at its real ELF address. No Horizon service or SVC is emulated.
.text
.global test_main
.type test_main, %function
test_main:
    stp x29, x30, [sp, #-16]!
    mov x29, sp
    mov x20, x0
    mov w1, #17
    str w1, [x0]
    mov w1, #2
    str w1, [x0, #4]
    movz w1, #0x6573
    movk w1, #0x3a74, lsl #16
    str w1, [x0, #8]
    movz w1, #0x7973
    movk w1, #0x0073, lsl #16
    str w1, [x0, #12]
    mov x1, #4
    adrp x16, bridge_slot
    ldr x16, [x16, :lo12:bridge_slot]
    blr x16
    cbnz x0, fail
    cmp x1, #17
    b.ne fail
    movz x4, #0x6573
    movk x4, #0x3a74, lsl #16
    movk x4, #0x7973, lsl #32
    movk x4, #0x0073, lsl #48
    cmp x2, x4
    b.ne fail
    mrs x9, tpidr_el0
    ldr w10, [x9, #16]
    ldr w11, [x9, #20]
    add w10, w10, w11
    add w10, w10, #2
    str w10, [x20, #24]
    cmp w10, #42
    b.ne fail
    mov x0, #0x600d
    b done
fail:
    mov x0, #0xbad
done:
    ldp x29, x30, [sp], #16
    ret
.size test_main, .-test_main

.data
.balign 8
.global bridge_slot
.type bridge_slot, %object
bridge_slot:
    .xword 0
.size bridge_slot, 8

.section .tdata,"awT",%progbits
.balign 16
    .word 40
.section .tbss,"awT",%nobits
    .zero 12
