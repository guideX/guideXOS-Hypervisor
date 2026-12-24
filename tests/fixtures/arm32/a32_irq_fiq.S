.syntax unified
.arm
.cpu cortex-a15
.text
.global arm32_irq_fiq_fixture
arm32_irq_fiq_fixture:
    msr     cpsr_c, r0
    mov     r1, #1
    mov     r2, #2
    mov     r3, #3
    nop
    nop
irq_vector:
    mov     r7, #0x17
fiq_vector:
    mov     r8, #0xf1
saved_status_observation:
    mrs     r9, spsr
exception_return:
    subs    pc, lr, #4
continuation:
    add     r10, r10, #1
    .org    0x100
mask_transition_fixture:
    msrne   cpsr_c, r4
    msr     cpsr_c, r4
    mrs     r5, cpsr
