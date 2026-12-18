bits 64
section .text
global amd64_phase4_native
; RCX points to { lhs, rhs, carry, operation, width, result, flags } (uint64_t).
amd64_phase4_native:
    mov rax, [rcx]
    mov rdx, [rcx+8]
    mov r8, [rcx+16]
    mov r10, [rcx+24]
    mov r11, [rcx+32]
    cmp r11, 8
    je .byte
    cmp r11, 16
    je .word
    cmp r11, 32
    je .dword
    jmp .qword
%macro dispatch 1
    cmp r10, 0
    je .%1_0
    cmp r10, 1
    je .%1_1
    cmp r10, 2
    je .%1_2
    cmp r10, 3
    je .%1_3
    cmp r10, 4
    je .%1_4
    cmp r10, 5
    je .%1_5
    cmp r10, 6
    je .%1_6
    jmp .%1_7
%endmacro
; Explicit expansion keeps the native oracle independent of emulator helpers.
%macro allops 3
.%1:
    dispatch %1
    nativeop %1,0,add,%2,%3
    nativeop %1,1,or,%2,%3
    nativeop %1,2,adc,%2,%3
    nativeop %1,3,sbb,%2,%3
    nativeop %1,4,and,%2,%3
    nativeop %1,5,sub,%2,%3
    nativeop %1,6,xor,%2,%3
    nativeop %1,7,cmp,%2,%3
%endmacro
%macro nativeop 5
.%1_%2:
    bt r8, 0
    %3 %4, %5
    pushfq
    pop r9
    mov [rcx+40], rax
    mov [rcx+48], r9
    ret
%endmacro
    allops byte,al,dl
    allops word,ax,dx
    allops dword,eax,edx
    allops qword,rax,rdx
