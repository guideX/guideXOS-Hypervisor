/* Stop at high-vector entry. The test maps the high vector for continuation. */
.syntax unified
.arm
.text
.global _start
_start:
    mrc p15, 0, r4, c0, c0, 0
    mov r0, #0x2000
    mcr p15, 0, r0, c12, c0, 0
    mrc p15, 0, r1, c1, c0, 0
    orr r1, r1, #0x2000
    mcr p15, 0, r1, c1, c0, 0
    isb sy
    svc #4
    mov r7, #0x5a
