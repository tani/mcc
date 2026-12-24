.text
.p2align 4
.global __mcc_get_fpcr
.hidden __mcc_get_fpcr
.type __mcc_get_fpcr, @function
__mcc_get_fpcr:
    .byte 0x0f, 0xae, 0x5c, 0x24, 0xf8 # stmxcsr -8(%rsp)
    movl -8(%rsp), %eax
    ret
.size __mcc_get_fpcr, .-__mcc_get_fpcr

.global mcc_raise_fp
.hidden mcc_raise_fp
.type mcc_raise_fp, @function
mcc_raise_fp:
    movl %edi, %eax
    andl $1, %eax
    andl $30, %edi
    shll $1, %edi
    orl %edi, %eax
    .byte 0x0f, 0xae, 0x5c, 0x24, 0xf8 # stmxcsr -8(%rsp)
    orl %eax, -8(%rsp)
    .byte 0x0f, 0xae, 0x54, 0x24, 0xf8 # ldmxcsr -8(%rsp)
    ret
.size mcc_raise_fp, .-mcc_raise_fp

# The 28-byte x87 environment is followed by the saved MXCSR word.
.global __mcc_fenv_hold
.hidden __mcc_fenv_hold
.type __mcc_fenv_hold, @function
__mcc_fenv_hold:
    .byte 0xd9, 0x37                 # fnstenv (%rdi)
    movzwl (%rdi), %eax
    orl $63, %eax
    movl %eax, -8(%rsp)
    fldcw -8(%rsp)                   # explicitly mask x87 traps
    .byte 0xdb, 0xe2                 # fnclex
    stmxcsr 28(%rdi)
    movl 28(%rdi), %eax
    andl $-64, %eax
    orl $8064, %eax                  # mask all SSE exceptions
    movl %eax, -8(%rsp)
    ldmxcsr -8(%rsp)
    ret
.size __mcc_fenv_hold, .-__mcc_fenv_hold

.global __mcc_fenv_finish
.hidden __mcc_fenv_finish
.type __mcc_fenv_finish, @function
__mcc_fenv_finish:
    testl %esi, %esi
    jz .Lfenv_restore
    .byte 0xdf, 0xe0                 # fnstsw %ax
    andl $63, %eax
    orl %eax, 4(%rdi)
    stmxcsr -8(%rsp)
    movl -8(%rsp), %eax
    andl $63, %eax
    orl %eax, 28(%rdi)
.Lfenv_restore:
    .byte 0xd9, 0x27                 # fldenv (%rdi)
    ldmxcsr 28(%rdi)
    ret
.size __mcc_fenv_finish, .-__mcc_fenv_finish
