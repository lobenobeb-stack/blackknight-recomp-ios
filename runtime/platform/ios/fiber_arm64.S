// AAPCS64 fiber switch. Frame layout (176 bytes, 16-byte aligned):
//   0:x19 8:x20 16:x21 24:x22 32:x23 40:x24 48:x25 56:x26 64:x27 72:x28
//   80:fp 88:lr 96:d8 104:d9 112:d10 120:d11 128:d12 136:d13 144:d14
//   152:d15 160:fpcr 168:fpsr
// extern "C" void bkr_fiber_switch(void** from_sp, void* to_sp);
#if defined(__aarch64__)
.text
.globl _bkr_fiber_switch
.globl bkr_fiber_switch
.p2align 2
_bkr_fiber_switch:
bkr_fiber_switch:
    sub sp, sp, #176
    stp x19, x20, [sp, #0]
    stp x21, x22, [sp, #16]
    stp x23, x24, [sp, #32]
    stp x25, x26, [sp, #48]
    stp x27, x28, [sp, #64]
    stp x29, x30, [sp, #80]
    stp d8, d9, [sp, #96]
    stp d10, d11, [sp, #112]
    stp d12, d13, [sp, #128]
    stp d14, d15, [sp, #144]
    mrs x2, fpcr
    mrs x3, fpsr
    stp x2, x3, [sp, #160]
    mov x2, sp
    str x2, [x0]          // *from_sp = sp
    mov sp, x1            // sp = to_sp
    ldp x2, x3, [sp, #160]
    msr fpcr, x2
    msr fpsr, x3
    ldp d14, d15, [sp, #144]
    ldp d12, d13, [sp, #128]
    ldp d10, d11, [sp, #112]
    ldp d8, d9, [sp, #96]
    ldp x29, x30, [sp, #80]
    ldp x27, x28, [sp, #64]
    ldp x25, x26, [sp, #48]
    ldp x23, x24, [sp, #32]
    ldp x21, x22, [sp, #16]
    ldp x19, x20, [sp, #0]
    add sp, sp, #176
    ret

// Entry trampoline: x19 = entry fn, x20 = arg (set by FiberInit frame).
.globl _bkr_fiber_trampoline
.globl bkr_fiber_trampoline
.p2align 2
_bkr_fiber_trampoline:
bkr_fiber_trampoline:
    mov x0, x20
    blr x19
1:  brk #0xBEEF           // entry returned without switching back: trap
    b 1b
#endif
