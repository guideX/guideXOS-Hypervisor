.syntax unified
.arm
.text
.global _start
_start:
    mov r0, #0x7a
    bic r0, r0, #2
    mov r1, #0xff
    bics r0, r1, #0xff000000
    mov r2, #0x80000000
    mov r3, #1
    bics r2, r2, r3
    bic r2, r2, r2
    cmp r2, #0
    bicne r0, r0, #4
    biceq r0, r0, #4
    mov r7, #0x5a
