// SPDX-License-Identifier: GPL-3.0-or-later
// Assembled into a handcrafted NSO; memory bootstrap uses production guest_svc dispatch.
.macro region_info type, offset
    mov x1, #\type
    mov x2, #0
    mov x3, #0
    svc #0x29
    cbnz x0, fail
    str x1, [x20, #\offset]
.endm

.macro region_bounds offset, size
    ldp x9, x10, [x20, #\offset]
    cbz x9, fail
    mov x11, #\size
    cmp x10, x11
    b.ne fail
    adds x10, x9, x10
    b.cs fail
    ldr x11, [x20, #96]
    cmp x10, x11
    b.hi fail
.endm

.macro disjoint a, b
    ldp x9, x10, [x20, #\a]
    ldp x11, x12, [x20, #\b]
    add x10, x9, x10
    cmp x10, x11
    b.ls .Ldisjoint\@
    add x12, x11, x12
    cmp x12, x9
    b.hi fail
.Ldisjoint\@:
.endm

.section .text.boot,"ax",%progbits
.global _start
.type _start, %function
_start:
    b test_main
.size _start, .-_start
    .word 0 // build-generated MOD0 offset

.text
.global test_main
.type test_main, %function
test_main:
    sub sp, sp, #80
    stp x29, x30, [sp, #64]
    add x29, sp, #64
    mov x19, #1
    cbnz x0, fail
    cbz x1, fail
    mov x21, x1
    mov x1, #3
    svc #1
    mov w9, #0xca01
    cmp x0, x9
    b.ne fail
    cmp x1, #3
    b.ne fail
    mov x1, #0x400000
    svc #1
    cbnz x0, fail
    mov x20, x1
    mov x1, #0x200000
    svc #1
    cbnz x0, fail
    cmp x1, x20
    b.ne fail
    mov x1, #0x400000000
    svc #1
    mov w9, #0xd001
    cmp x0, x9
    b.ne fail
    mov x9, #0x400000000
    cmp x1, x9
    b.ne fail

    mov x19, #2
    region_info 4, 32
    region_info 5, 40
    region_info 2, 48
    region_info 3, 56
    region_info 14, 64
    region_info 15, 72
    region_info 29, 80
    region_info 30, 88
    region_info 36, 96
    ldr x9, [x20, #32]
    cmp x9, x20
    b.ne fail
    mov x9, #0x7800000000
    cmp x20, x9
    b.eq fail
    ldr x9, [x20, #96]
    mov x10, #0x8000000000
    cmp x9, x10
    b.ne fail
    region_bounds 32, 0x300000000
    region_bounds 48, 0x200000000
    region_bounds 64, 0x100000000
    region_bounds 80, 0x100000000
    disjoint 32, 48
    disjoint 32, 64
    disjoint 32, 80
    disjoint 48, 64
    disjoint 48, 80
    disjoint 64, 80

    mov x19, #3
    mov x0, sp
    mov x1, #0x55
    mov x2, x20
    svc #6
    cbnz x0, fail
    cbnz x1, fail
    ldp x9, x10, [sp]
    cmp x9, x20
    b.ne fail
    cmp x10, #0x200000
    b.ne fail
    ldr x9, [sp, #16]
    cmp x9, #5
    b.ne fail
    ldr x9, [sp, #24]
    cmp x9, #3
    b.ne fail
    ldr x9, [sp, #32]
    cbnz x9, fail
    mov x0, sp
    add x2, x20, #0x200000
    svc #6
    cbnz x0, fail
    cbnz x1, fail
    ldp x9, x10, [sp]
    cmp x9, x2
    b.ne fail
    cbz x10, fail
    adds x10, x9, x10
    b.cs fail
    mov x11, #0x8000000000
    cmp x10, x11
    b.hi fail
    ldr x9, [sp, #16]
    cbnz x9, fail
    ldr x9, [sp, #24]
    cbnz x9, fail
    mov x0, sp
    mov x2, sp
    svc #6
    cbnz x0, fail
    cbnz x1, fail
    ldp x9, x10, [sp]
    add x11, sp, #80
    sub x11, x11, #0x10000
    cmp x9, x11
    b.ne fail
    cmp x10, #0x10000
    b.ne fail
    ldr w9, [sp, #16]
    cmp w9, #0xb
    b.ne fail
    ldr w9, [sp, #24]
    cmp w9, #3
    b.ne fail

    mov x19, #4
    mov x0, #0
    mov x1, #0x55
    mov x2, x20
    svc #6
    mov w9, #0xcc01
    cmp x0, x9
    b.ne fail
    cmp x1, #0x55
    b.ne fail
    adrp x0, test_main
    svc #6
    mov w9, #0xcc01
    cmp x0, x9
    b.ne fail
    mov x0, sp
    mov x2, #0x8000000000
    svc #6
    cbnz x0, fail
    cbnz x1, fail
    ldp x9, x10, [sp]
    cmp x9, x2
    b.ne fail
    neg x11, x2
    cmp x10, x11
    b.ne fail
    ldr x9, [sp, #16]
    cmp x9, #0x10
    b.ne fail
    ldr x9, [sp, #24]
    cbnz x9, fail
    ldr x9, [sp, #32]
    cbnz x9, fail
    mov x1, #29
    mov x2, #0
    mov x3, #1
    svc #0x29
    mov w9, #0xe801
    cmp x0, x9
    b.ne fail
    cbnz x1, fail
    mov x1, #16
    mov x3, #0
    svc #0x29
    mov w9, #0x4201
    cmp x0, x9
    b.ne fail
    cbnz x1, fail
    mov x1, #0x55
    svc #0x2c
    mov w9, #0x4201
    cmp x0, x9
    b.ne fail
    cmp x1, #0x55
    b.ne fail

    mov x19, #5
    mov x0, x20
    mov x3, #0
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
    cbnz w10, fail
    cbnz w11, fail
    mov w10, #40
    str w10, [x9, #16]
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
    ldp x29, x30, [sp, #64]
    add sp, sp, #80
    ret
.size test_main, .-test_main

// No SVC or host call: suspension must come from generated checkpoints.
.global lifecycle_spin
.type lifecycle_spin, %function
lifecycle_spin:
    adr x2, .Lspin
.Lspin:
    ldr x10, [x0]
    add x10, x10, #1
    str x10, [x0]
    ldar w9, [x1]
    cbnz w9, .Lspin_done
    br x2
.Lspin_done:
    ret
.size lifecycle_spin, .-lifecycle_spin

.data
.balign 8
.global bridge_slot
.type bridge_slot, %object
bridge_slot:
    .xword 0
.size bridge_slot, 8

.bss
.global synthetic_bss_start, synthetic_bss_end
synthetic_bss_start:
    .zero 16
synthetic_bss_end:
