bits 64
section .text
global amd64_phase5_native
; Win64 RCX points to lhs, rhs, initial flags, operation, width, result, flags.
; All arithmetic below executes directly on the host CPU.
amd64_phase5_native:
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

%macro nativeop 5
.%1_%2:
    push r8
    popfq
%if %2 >= 8 && %2 <= 11
    %3 %4
%else
    %3 %4, %5
%endif
    pushfq
    pop r9
    mov [rcx+40], rax
    mov [rcx+48], r9
    ret
%endmacro
%macro allops 3
.%1:
%assign n 0
%rep 12
    cmp r10, n
    je .%1_%+n
%assign n n+1
%endrep
    jmp .%1_12
    nativeop %1,0,add,%2,%3
    nativeop %1,1,or,%2,%3
    nativeop %1,2,adc,%2,%3
    nativeop %1,3,sbb,%2,%3
    nativeop %1,4,and,%2,%3
    nativeop %1,5,sub,%2,%3
    nativeop %1,6,xor,%2,%3
    nativeop %1,7,cmp,%2,%3
    nativeop %1,8,inc,%2,%3
    nativeop %1,9,dec,%2,%3
    nativeop %1,10,neg,%2,%3
    nativeop %1,11,not,%2,%3
    nativeop %1,12,test,%2,%3
%endmacro
    allops byte,al,dl
    allops word,ax,dx
    allops dword,eax,edx
    allops qword,rax,rdx
