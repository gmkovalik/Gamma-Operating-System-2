#define MAIR 0xFF4404
#define TCR_KIND ((16 << 0) | (1 << 8) | (1 << 10) | (3 << 12) | (16 << 16) | (1 << 23))
#define SCTLR_OFF 0x30D00800
#define MMU_ON ((1 << 0) | (1 << 2) | (1 << 12))
#define EL1_MASKED 0x3C5
#define BLOCK_DEVICE 0x60000000000401
#define BLOCK_MEMORY 0x709

    .section .head, "ax"
    .globl kernel_start
kernel_start:
    b start
    .long 0
    .quad 0
    .quad kernel_end - kernel_start
    .quad 0xA
    .quad 0, 0, 0
    .long 0x644D5241
    .long 0

start:
    msr daifset, #15
    mov x20, x0
    mrs x0, CurrentEL
    cmp x0, #8
    b.ne in_el1
    mov x0, #(1 << 31)
    msr hcr_el2, x0
    mov x0, #3
    msr cnthctl_el2, x0
    msr cntvoff_el2, xzr
    mov x0, #0x33FF
    msr cptr_el2, x0
    msr hstr_el2, xzr
    mrs x0, midr_el1
    msr vpidr_el2, x0
    mrs x0, mpidr_el1
    msr vmpidr_el2, x0
    ldr w0, =SCTLR_OFF
    msr sctlr_el1, x0
    mov x0, #EL1_MASKED
    msr spsr_el2, x0
    adr x0, in_el1
    msr elr_el2, x0
    isb
    eret

in_el1:
    ldr w0, =SCTLR_OFF
    msr sctlr_el1, x0
    mov x0, #(3 << 20)
    msr cpacr_el1, x0
    isb
    msr spsel, #1
    adrp x0, stack_top
    add x0, x0, :lo12:stack_top
    mov sp, x0

    adrp x1, first_tables
    add x1, x1, :lo12:first_tables
    add x2, x1, #4096
    orr x3, x2, #3
    str x3, [x1]
    mov x3, #1
1:  str xzr, [x1, x3, lsl #3]
    add x3, x3, #1
    cmp x3, #512
    b.ne 1b
    ldr x4, =BLOCK_DEVICE
    mov x3, #0
2:  orr x5, x4, x3, lsl #30
    str x5, [x2, x3, lsl #3]
    add x3, x3, #1
    cmp x3, #512
    b.ne 2b
    adrp x6, kernel_start
    lsr x6, x6, #30
    ldr x4, =BLOCK_MEMORY
    orr x5, x4, x6, lsl #30
    str x5, [x2, x6, lsl #3]
    adrp x7, kernel_end
    lsr x7, x7, #30
    orr x5, x4, x7, lsl #30
    str x5, [x2, x7, lsl #3]
    dsb sy
    mov x3, x1
    add x4, x1, #8192
3:  dc ivac, x3
    add x3, x3, #16
    cmp x3, x4
    b.lo 3b

    ldr x0, =MAIR
    msr mair_el1, x0
    ldr x0, =TCR_KIND
    mrs x3, id_aa64mmfr0_el1
    and x3, x3, #15
    cmp x3, #5
    mov x4, #5
    csel x3, x3, x4, lo
    orr x0, x0, x3, lsl #32
    msr tcr_el1, x0
    mov x0, x1
    bl cpu_map_use

    adrp x0, bss_start
    add x0, x0, :lo12:bss_start
    adrp x1, bss_end
    add x1, x1, :lo12:bss_end
4:  cmp x0, x1
    b.hs 5f
    str xzr, [x0], #8
    b 4b

5:  adrp x0, kernel_start
    add x0, x0, :lo12:kernel_start
    adrp x1, moves_start
    add x1, x1, :lo12:moves_start
    adrp x2, moves_end
    add x2, x2, :lo12:moves_end
6:  cmp x1, x2
    b.hs 7f
    ldp x3, x4, [x1], #16
    ldr x5, [x1], #8
    cmp w4, #1027
    b.ne 6b
    add x5, x5, x0
    str x5, [x0, x3]
    b 6b

7:  adrp x0, vectors
    add x0, x0, :lo12:vectors
    msr vbar_el1, x0
    isb
    mov x0, x20
    mov x29, xzr
    mov x30, xzr
    bl arm_main
8:  wfi
    b 8b
    .ltorg

    .text
    .globl cpu_map_use
cpu_map_use:
    mrs x1, sctlr_el1
    ldr x2, =MMU_ON
    bic x3, x1, #1
    dsb sy
    msr sctlr_el1, x3
    isb
    tlbi vmalle1
    ic iallu
    dsb sy
    isb
    msr ttbr0_el1, x0
    isb
    orr x1, x1, x2
    msr sctlr_el1, x1
    isb
    ret
    .ltorg

.macro VECTOR to
    .balign 128
    b \to
.endm
    .balign 2048
vectors:
    VECTOR kernel_fault
    VECTOR kernel_fault
    VECTOR kernel_fault
    VECTOR kernel_fault
    VECTOR kernel_fault
    VECTOR kernel_irq
    VECTOR kernel_fault
    VECTOR kernel_fault
    VECTOR user_stop
    VECTOR user_irq
    VECTOR user_irq
    VECTOR user_stop
    VECTOR user_stop
    VECTOR user_stop
    VECTOR user_stop
    VECTOR user_stop

    .globl probe_read
probe_read:
    adrp x3, probe_back
    adrp x2, probe_failed
    add x2, x2, :lo12:probe_failed
    str x2, [x3, :lo12:probe_back]
    dsb sy
    ldr w4, [x0]
    dsb sy
    isb
    str xzr, [x3, :lo12:probe_back]
    str w4, [x1]
    mov w0, #1
    ret
probe_failed:
    adrp x3, probe_back
    str xzr, [x3, :lo12:probe_back]
    mov w0, #0
    ret

kernel_fault:
    adrp x3, probe_back
    ldr x3, [x3, :lo12:probe_back]
    cbz x3, 1f
    msr elr_el1, x3
    eret
1:  mrs x0, esr_el1
    mrs x1, elr_el1
    mrs x2, far_el1
    adrp x3, fault_stack_top
    add x3, x3, :lo12:fault_stack_top
    mov sp, x3
    bl cpu_fault

kernel_irq:
    sub sp, sp, #160
    stp x0, x1, [sp]
    stp x2, x3, [sp, #16]
    stp x4, x5, [sp, #32]
    stp x6, x7, [sp, #48]
    stp x8, x9, [sp, #64]
    stp x10, x11, [sp, #80]
    stp x12, x13, [sp, #96]
    stp x14, x15, [sp, #112]
    stp x16, x17, [sp, #128]
    stp x18, x30, [sp, #144]
    bl cpu_interrupt
    ldp x0, x1, [sp]
    ldp x2, x3, [sp, #16]
    ldp x4, x5, [sp, #32]
    ldp x6, x7, [sp, #48]
    ldp x8, x9, [sp, #64]
    ldp x10, x11, [sp, #80]
    ldp x12, x13, [sp, #96]
    ldp x14, x15, [sp, #112]
    ldp x16, x17, [sp, #128]
    ldp x18, x30, [sp, #144]
    add sp, sp, #160
    eret

user_irq:
    str x1, [sp, #8]
    mov x1, #1
    b user_out
user_stop:
    str x1, [sp, #8]
    mov x1, #0
user_out:
    str x0, [sp]
    stp x2, x3, [sp, #16]
    stp x4, x5, [sp, #32]
    stp x6, x7, [sp, #48]
    stp x8, x9, [sp, #64]
    stp x10, x11, [sp, #80]
    stp x12, x13, [sp, #96]
    stp x14, x15, [sp, #112]
    stp x16, x17, [sp, #128]
    stp x18, x19, [sp, #144]
    stp x20, x21, [sp, #160]
    stp x22, x23, [sp, #176]
    stp x24, x25, [sp, #192]
    stp x26, x27, [sp, #208]
    stp x28, x29, [sp, #224]
    mrs x2, sp_el0
    mrs x3, elr_el1
    mrs x4, spsr_el1
    mrs x5, esr_el1
    mrs x6, far_el1
    stp x30, x2, [sp, #240]
    stp x3, x4, [sp, #256]
    stp x5, x6, [sp, #272]
    mov x0, x1
    adrp x2, user_return
    ldr x2, [x2, :lo12:user_return]
    mov sp, x2
    ldp x19, x20, [sp]
    ldp x21, x22, [sp, #16]
    ldp x23, x24, [sp, #32]
    ldp x25, x26, [sp, #48]
    ldp x27, x28, [sp, #64]
    ldp x29, x30, [sp, #80]
    add sp, sp, #96
    ret

    .globl user_enter
user_enter:
    sub sp, sp, #96
    stp x19, x20, [sp]
    stp x21, x22, [sp, #16]
    stp x23, x24, [sp, #32]
    stp x25, x26, [sp, #48]
    stp x27, x28, [sp, #64]
    stp x29, x30, [sp, #80]
    adrp x2, user_return
    mov x3, sp
    str x3, [x2, :lo12:user_return]
    adrp x2, user_frame
    add x2, x2, :lo12:user_frame
    mov sp, x2
    dsb ish
    msr ttbr0_el1, x0
    isb
    tlbi vmalle1
    dsb ish
    isb
    ldp x30, x2, [sp, #240]
    ldp x3, x4, [sp, #256]
    msr sp_el0, x2
    msr elr_el1, x3
    msr spsr_el1, x4
    ldp x0, x1, [sp]
    ldp x2, x3, [sp, #16]
    ldp x4, x5, [sp, #32]
    ldp x6, x7, [sp, #48]
    ldp x8, x9, [sp, #64]
    ldp x10, x11, [sp, #80]
    ldp x12, x13, [sp, #96]
    ldp x14, x15, [sp, #112]
    ldp x16, x17, [sp, #128]
    ldp x18, x19, [sp, #144]
    ldp x20, x21, [sp, #160]
    ldp x22, x23, [sp, #176]
    ldp x24, x25, [sp, #192]
    ldp x26, x27, [sp, #208]
    ldp x28, x29, [sp, #224]
    eret

    .globl math_save, math_load
math_save:
    stp q0, q1, [x0]
    stp q2, q3, [x0, #32]
    stp q4, q5, [x0, #64]
    stp q6, q7, [x0, #96]
    stp q8, q9, [x0, #128]
    stp q10, q11, [x0, #160]
    stp q12, q13, [x0, #192]
    stp q14, q15, [x0, #224]
    stp q16, q17, [x0, #256]
    stp q18, q19, [x0, #288]
    stp q20, q21, [x0, #320]
    stp q22, q23, [x0, #352]
    stp q24, q25, [x0, #384]
    stp q26, q27, [x0, #416]
    stp q28, q29, [x0, #448]
    stp q30, q31, [x0, #480]
    mrs x1, fpcr
    mrs x2, fpsr
    str x1, [x0, #512]
    str x2, [x0, #520]
    ret
math_load:
    ldp q0, q1, [x0]
    ldp q2, q3, [x0, #32]
    ldp q4, q5, [x0, #64]
    ldp q6, q7, [x0, #96]
    ldp q8, q9, [x0, #128]
    ldp q10, q11, [x0, #160]
    ldp q12, q13, [x0, #192]
    ldp q14, q15, [x0, #224]
    ldp q16, q17, [x0, #256]
    ldp q18, q19, [x0, #288]
    ldp q20, q21, [x0, #320]
    ldp q22, q23, [x0, #352]
    ldp q24, q25, [x0, #384]
    ldp q26, q27, [x0, #416]
    ldp q28, q29, [x0, #448]
    ldp q30, q31, [x0, #480]
    ldr x1, [x0, #512]
    ldr x2, [x0, #520]
    msr fpcr, x1
    msr fpsr, x2
    ret

    .globl memset, memcpy, memmove
memset:
    mov x3, x0
    and x1, x1, #255
    mov x4, #0x0101010101010101
    mul x1, x1, x4
1:  subs x2, x2, #16
    b.lo 2f
    stp x1, x1, [x3], #16
    b 1b
2:  adds x2, x2, #16
    b.eq 4f
3:  strb w1, [x3], #1
    subs x2, x2, #1
    b.ne 3b
4:  ret

memmove:
    cmp x0, x1
    b.ls memcpy
    add x3, x1, x2
    cmp x0, x3
    b.hs memcpy
    add x4, x0, x2
1:  subs x2, x2, #16
    b.lo 2f
    ldp x5, x6, [x3, #-16]!
    stp x5, x6, [x4, #-16]!
    b 1b
2:  adds x2, x2, #16
    b.eq 4f
3:  ldrb w5, [x3, #-1]!
    strb w5, [x4, #-1]!
    subs x2, x2, #1
    b.ne 3b
4:  ret

memcpy:
    mov x3, x0
1:  subs x2, x2, #32
    b.lo 2f
    ldp x4, x5, [x1], #32
    ldp x6, x7, [x1, #-16]
    stp x4, x5, [x3], #32
    stp x6, x7, [x3, #-16]
    b 1b
2:  add x2, x2, #32
    cmp x2, #8
    b.lo 3f
    ldr x4, [x1], #8
    str x4, [x3], #8
    sub x2, x2, #40
    b 2b
3:  cbz x2, 5f
4:  ldrb w4, [x1], #1
    strb w4, [x3], #1
    subs x2, x2, #1
    b.ne 4b
5:  ret

    .bss
    .balign 16
    .space 16384
fault_stack_top:
    .globl user_frame
user_frame:
    .space 304
user_return:
    .space 8

    .section .early, "aw", @nobits
    .balign 4096
first_tables:
    .space 8192
    .space 65536
stack_top:
