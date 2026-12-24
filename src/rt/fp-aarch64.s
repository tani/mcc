.text
.p2align 2
.global __mcc_get_fpcr
.hidden __mcc_get_fpcr
.type __mcc_get_fpcr, %function
__mcc_get_fpcr:
    .word 0xd53b4400 // mrs x0, fpcr
    ret
.size __mcc_get_fpcr, .-__mcc_get_fpcr

.global mcc_raise_fp
.hidden mcc_raise_fp
.type mcc_raise_fp, %function
mcc_raise_fp:
    .word 0xd53b4421 // mrs x1, fpsr
    orr w0, w0, w1
    .word 0xd51b4420 // msr fpsr, x0
    ret
.size mcc_raise_fp, .-mcc_raise_fp

// Save status and control, mask traps and clear accrued exceptions.
.global __mcc_fenv_hold
.hidden __mcc_fenv_hold
.type __mcc_fenv_hold, %function
__mcc_fenv_hold:
    mrs x1, fpsr
    mrs x2, fpcr
    str x1, [x0]
    str x2, [x0, #8]
    mov x3, #0x9f00
    .word 0x8a230043 // bic x3, x2, x3
    msr fpcr, x3
    msr fpsr, xzr
    ret
.size __mcc_fenv_hold, .-__mcc_fenv_hold

// Merge exceptions only from a successful compare-exchange attempt.
.global __mcc_fenv_finish
.hidden __mcc_fenv_finish
.type __mcc_fenv_finish, %function
__mcc_fenv_finish:
    ldr x2, [x0]
    cbz w1, .Lfenv_restore
    mrs x3, fpsr
    orr x2, x2, x3
.Lfenv_restore:
    ldr x3, [x0, #8]
    msr fpsr, x2
    msr fpcr, x3
    ret
.size __mcc_fenv_finish, .-__mcc_fenv_finish
