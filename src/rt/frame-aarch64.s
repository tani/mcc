.text
.global mcc_capture_frame
.hidden mcc_capture_frame
.type mcc_capture_frame, %function
mcc_capture_frame:
    stp x19, x20, [x0, #152]
    stp x21, x22, [x0, #168]
    stp x23, x24, [x0, #184]
    stp x25, x26, [x0, #200]
    stp x27, x28, [x0, #216]
    ldp x9, x10, [x29]
    add x11, x29, #16
    stp x9, x10, [x0, #232]
    stp x11, x10, [x0, #248]
    str d8, [x0, #576]
    str d9, [x0, #584]
    str d10, [x0, #592]
    str d11, [x0, #600]
    str d12, [x0, #608]
    str d13, [x0, #616]
    str d14, [x0, #624]
    str d15, [x0, #632]
    ret
.size mcc_capture_frame, .-mcc_capture_frame

.global mcc_install_frame
.hidden mcc_install_frame
.type mcc_install_frame, %function
mcc_install_frame:
    ldp x19, x20, [x0, #152]
    ldp x21, x22, [x0, #168]
    ldp x23, x24, [x0, #184]
    ldp x25, x26, [x0, #200]
    ldp x27, x28, [x0, #216]
    ldp x29, x30, [x0, #232]
    ldr d8, [x0, #576]
    ldr d9, [x0, #584]
    ldr d10, [x0, #592]
    ldr d11, [x0, #600]
    ldr d12, [x0, #608]
    ldr d13, [x0, #616]
    ldr d14, [x0, #624]
    ldr d15, [x0, #632]
    ldp x10, x16, [x0, #248]
    ldp x0, x1, [x0]
    mov sp, x10
    br x16
.size mcc_install_frame, .-mcc_install_frame

# UnwindContext is 680 bytes on AArch64.  Allocate 688 and keep the
# original LR at offset 680 because unwinding mutates the context.
.global _Unwind_Backtrace
.type _Unwind_Backtrace, %function
_Unwind_Backtrace:
    mov x11, x0
    mov x12, x1
    sub sp, sp, #688
    mov x4, sp
    movz x5, #85
    movz x6, #0
.Lmcc_backtrace_zero:
    str x6, [x4], #8
    subs x5, x5, #1
    b.ne .Lmcc_backtrace_zero
    mov x9, sp
    stp x19, x20, [x9, #152]
    stp x21, x22, [x9, #168]
    stp x23, x24, [x9, #184]
    stp x25, x26, [x9, #200]
    stp x27, x28, [x9, #216]
    stp x29, x30, [x9, #232]
    add x10, sp, #688
    str x10, [x9, #248]
    str x30, [x9, #256]
    str x30, [x9, #680]
    str d8, [x9, #576]
    str d9, [x9, #584]
    str d10, [x9, #592]
    str d11, [x9, #600]
    str d12, [x9, #608]
    str d13, [x9, #616]
    str d14, [x9, #624]
    str d15, [x9, #632]
    mov x0, sp
    mov x1, x11
    mov x2, x12
    bl mcc_unwind_backtrace_worker
    ldr x30, [sp, #680]
    add sp, sp, #688
    ret
.size _Unwind_Backtrace, .-_Unwind_Backtrace

.global _Unwind_ForcedUnwind
.type _Unwind_ForcedUnwind, %function
_Unwind_ForcedUnwind:
    mov x11, x0
    mov x12, x1
    mov x13, x2
    sub sp, sp, #688
    mov x4, sp
    movz x5, #85
    movz x6, #0
.Lmcc_forced_zero:
    str x6, [x4], #8
    subs x5, x5, #1
    b.ne .Lmcc_forced_zero
    mov x9, sp
    stp x19, x20, [x9, #152]
    stp x21, x22, [x9, #168]
    stp x23, x24, [x9, #184]
    stp x25, x26, [x9, #200]
    stp x27, x28, [x9, #216]
    stp x29, x30, [x9, #232]
    add x10, sp, #688
    str x10, [x9, #248]
    str x30, [x9, #256]
    str x30, [x9, #680]
    str d8, [x9, #576]
    str d9, [x9, #584]
    str d10, [x9, #592]
    str d11, [x9, #600]
    str d12, [x9, #608]
    str d13, [x9, #616]
    str d14, [x9, #624]
    str d15, [x9, #632]
    mov x0, sp
    mov x1, x11
    mov x2, x12
    mov x3, x13
    bl mcc_unwind_forced_unwind_worker
    ldr x30, [sp, #680]
    add sp, sp, #688
    ret
.size _Unwind_ForcedUnwind, .-_Unwind_ForcedUnwind

.global _Unwind_Resume
.type _Unwind_Resume, %function
_Unwind_Resume:
    mov x11, x0
    sub sp, sp, #688
    mov x4, sp
    movz x5, #85
    movz x6, #0
.Lmcc_resume_zero:
    str x6, [x4], #8
    subs x5, x5, #1
    b.ne .Lmcc_resume_zero
    mov x9, sp
    stp x19, x20, [x9, #152]
    stp x21, x22, [x9, #168]
    stp x23, x24, [x9, #184]
    stp x25, x26, [x9, #200]
    stp x27, x28, [x9, #216]
    stp x29, x30, [x9, #232]
    add x10, sp, #688
    str x10, [x9, #248]
    str x30, [x9, #256]
    str x30, [x9, #680]
    str d8, [x9, #576]
    str d9, [x9, #584]
    str d10, [x9, #592]
    str d11, [x9, #600]
    str d12, [x9, #608]
    str d13, [x9, #616]
    str d14, [x9, #624]
    str d15, [x9, #632]
    mov x0, sp
    mov x1, x11
    bl mcc_unwind_resume_worker
    bl abort
.size _Unwind_Resume, .-_Unwind_Resume

.global mcc_strip_pac
.hidden mcc_strip_pac
.type mcc_strip_pac, %function
mcc_strip_pac:
    mov x9, x30
    mov x30, x0
    .word 0xd50320ff // xpaclri
    mov x0, x30
    mov x30, x9
    ret
.size mcc_strip_pac, .-mcc_strip_pac
