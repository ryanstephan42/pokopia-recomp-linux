// SPDX-License-Identifier: GPL-3.0-or-later
// Construct the independent tipc_request fixture, call the synthetic bridge, and
// check the decoded service name in guest code. No Horizon service is emulated.
.text
.global test_main
.type test_main, %function
test_main:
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
    svc #0x7f
    cbnz x0, fail
    cmp x1, #17
    b.ne fail
    movz x4, #0x6573
    movk x4, #0x3a74, lsl #16
    movk x4, #0x7973, lsl #32
    movk x4, #0x0073, lsl #48
    cmp x2, x4
    b.ne fail
    mov x0, #0x600d
    ret
fail:
    mov x0, #0xbad
    ret
.size test_main, .-test_main
