.syntax unified
.arm
.text

/* Vector instructions are fetched through VA 0x00200000 -> PA 0. */
.org 0x08
svc_vector:
    ldr r4, [r1]
    movs pc, lr

/* Abort handler records DFSR and DFAR, then skips the faulting access. */
.org 0x10
abort_vector:
    mrc p15, 0, r8, c5, c0, 0
    mrc p15, 0, r9, c6, c0, 0
    str r8, [r10], #4
    str r9, [r10], #4
    subs pc, lr, #4

/* The production VM and QEMU start at this physical/virtual address. */
.org 0x1000
_start:
    ldr r1, =0x00004000
    ldr r0, =0x00011c02       /* Section: normal NC, S, AP=3, PA=0. */
    str r0, [r1, #0]          /* VA section 0 -> PA section 0. */
    str r0, [r1, #8]          /* VA section 2 -> PA section 0 (vectors). */
    ldr r0, =0x00021812       /* VA section 3 -> PA section 0, AP=2, XN. */
    str r0, [r1, #12]
    ldr r0, =0x00011c22       /* VA section 4 -> PA section 0, domain 1. */
    str r0, [r1, #16]

    mov r0, #0x4000
    mcr p15, 0, r0, c2, c0, 0 /* TTBR0. */
    mov r0, #0x8000
    mcr p15, 0, r0, c2, c0, 1 /* TTBR1 is stored but unselected with N=0. */
    mov r0, #0
    mcr p15, 0, r0, c2, c0, 2 /* TTBCR.N=0. */
    mov r0, #1
    mcr p15, 0, r0, c3, c0, 0 /* Domain 0 Client. */
    ldr r0, =0x00200000
    mcr p15, 0, r0, c12, c0, 0 /* VBAR alias. */

    ldr r1, =0x00310020
    ldr r2, =0x00310024
    ldr r3, =0x00400020
    ldr r5, =0x00500020
    mov r10, #0x6000
    ldr r12, =0x00010020
    ldr r12, [r12]            /* MMU-disabled identity control read. */
    dsb sy
    dmb sy
    mcr p15, 0, r0, c8, c7, 0 /* TLBIALL; no-op in guideXOS. */
    dsb sy
    ldr r0, =0x00c50079       /* Existing fixed SCTLR bits plus M. */
    mcr p15, 0, r0, c1, c0, 0
    isb sy

    mov r7, #0x5a
    svc #0                     /* Fetches handler through a non-identity VA. */
    str r4, [r2]               /* Privileged write to translated PA 0x10024. */

    mov r0, #0x10
    msr cpsr_c, r0             /* Enter User mode. */
    ldr r4, [r1]               /* AP=2 permits User read. */
    str r4, [r2]               /* Permission fault; abort handler recovers. */
    ldr r6, [r3]               /* Domain fault in domain 1. */
    ldr r7, [r5]               /* Unmapped section translation fault. */
    mov r11, #0x66             /* Deterministic completion signature. */
    b .
