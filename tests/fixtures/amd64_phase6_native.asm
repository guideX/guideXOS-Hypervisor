bits 64
section .text
global amd64_phase6_native
; Win64 RCX -> value, count, flags, operation, width, memory-mode, result, flags, scratch.
amd64_phase6_native:
    mov r11, rcx
    mov rax, [r11]
    mov [r11+64], rax
    mov r8, [r11+16]
    mov r10, [r11+24]
    mov r9, [r11+32]
    mov rcx, [r11+8]
    cmp qword [r11+40], 2
    je phase6_immediate
    cmp r9, 8
    je .width8
    cmp r9, 16
    je .width16
    cmp r9, 32
    je .width32
    cmp r9, 64
    je .width64
    ret
.width8:
    cmp r10, 0
    je .rol8
    cmp r10, 1
    je .ror8
    cmp r10, 2
    je .rcl8
    cmp r10, 3
    je .rcr8
    cmp r10, 4
    je .shl8
    cmp r10, 5
    je .shr8
    cmp r10, 6
    je .sar8
    ret
.rol8:
    cmp qword [r11+40], 0
    jne .rol8mem
    push r8
    popfq
    rol al, cl
    pushfq
    pop r9
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.rol8mem:
    push r8
    popfq
    rol byte [r11+64], cl
    pushfq
    pop r9
    mov rax, [r11+64]
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.ror8:
    cmp qword [r11+40], 0
    jne .ror8mem
    push r8
    popfq
    ror al, cl
    pushfq
    pop r9
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.ror8mem:
    push r8
    popfq
    ror byte [r11+64], cl
    pushfq
    pop r9
    mov rax, [r11+64]
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.rcl8:
    cmp qword [r11+40], 0
    jne .rcl8mem
    push r8
    popfq
    rcl al, cl
    pushfq
    pop r9
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.rcl8mem:
    push r8
    popfq
    rcl byte [r11+64], cl
    pushfq
    pop r9
    mov rax, [r11+64]
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.rcr8:
    cmp qword [r11+40], 0
    jne .rcr8mem
    push r8
    popfq
    rcr al, cl
    pushfq
    pop r9
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.rcr8mem:
    push r8
    popfq
    rcr byte [r11+64], cl
    pushfq
    pop r9
    mov rax, [r11+64]
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.shl8:
    cmp qword [r11+40], 0
    jne .shl8mem
    push r8
    popfq
    shl al, cl
    pushfq
    pop r9
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.shl8mem:
    push r8
    popfq
    shl byte [r11+64], cl
    pushfq
    pop r9
    mov rax, [r11+64]
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.shr8:
    cmp qword [r11+40], 0
    jne .shr8mem
    push r8
    popfq
    shr al, cl
    pushfq
    pop r9
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.shr8mem:
    push r8
    popfq
    shr byte [r11+64], cl
    pushfq
    pop r9
    mov rax, [r11+64]
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.sar8:
    cmp qword [r11+40], 0
    jne .sar8mem
    push r8
    popfq
    sar al, cl
    pushfq
    pop r9
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.sar8mem:
    push r8
    popfq
    sar byte [r11+64], cl
    pushfq
    pop r9
    mov rax, [r11+64]
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.width16:
    cmp r10, 0
    je .rol16
    cmp r10, 1
    je .ror16
    cmp r10, 2
    je .rcl16
    cmp r10, 3
    je .rcr16
    cmp r10, 4
    je .shl16
    cmp r10, 5
    je .shr16
    cmp r10, 6
    je .sar16
    ret
.rol16:
    cmp qword [r11+40], 0
    jne .rol16mem
    push r8
    popfq
    rol ax, cl
    pushfq
    pop r9
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.rol16mem:
    push r8
    popfq
    rol word [r11+64], cl
    pushfq
    pop r9
    mov rax, [r11+64]
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.ror16:
    cmp qword [r11+40], 0
    jne .ror16mem
    push r8
    popfq
    ror ax, cl
    pushfq
    pop r9
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.ror16mem:
    push r8
    popfq
    ror word [r11+64], cl
    pushfq
    pop r9
    mov rax, [r11+64]
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.rcl16:
    cmp qword [r11+40], 0
    jne .rcl16mem
    push r8
    popfq
    rcl ax, cl
    pushfq
    pop r9
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.rcl16mem:
    push r8
    popfq
    rcl word [r11+64], cl
    pushfq
    pop r9
    mov rax, [r11+64]
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.rcr16:
    cmp qword [r11+40], 0
    jne .rcr16mem
    push r8
    popfq
    rcr ax, cl
    pushfq
    pop r9
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.rcr16mem:
    push r8
    popfq
    rcr word [r11+64], cl
    pushfq
    pop r9
    mov rax, [r11+64]
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.shl16:
    cmp qword [r11+40], 0
    jne .shl16mem
    push r8
    popfq
    shl ax, cl
    pushfq
    pop r9
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.shl16mem:
    push r8
    popfq
    shl word [r11+64], cl
    pushfq
    pop r9
    mov rax, [r11+64]
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.shr16:
    cmp qword [r11+40], 0
    jne .shr16mem
    push r8
    popfq
    shr ax, cl
    pushfq
    pop r9
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.shr16mem:
    push r8
    popfq
    shr word [r11+64], cl
    pushfq
    pop r9
    mov rax, [r11+64]
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.sar16:
    cmp qword [r11+40], 0
    jne .sar16mem
    push r8
    popfq
    sar ax, cl
    pushfq
    pop r9
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.sar16mem:
    push r8
    popfq
    sar word [r11+64], cl
    pushfq
    pop r9
    mov rax, [r11+64]
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.width32:
    cmp r10, 0
    je .rol32
    cmp r10, 1
    je .ror32
    cmp r10, 2
    je .rcl32
    cmp r10, 3
    je .rcr32
    cmp r10, 4
    je .shl32
    cmp r10, 5
    je .shr32
    cmp r10, 6
    je .sar32
    ret
.rol32:
    cmp qword [r11+40], 0
    jne .rol32mem
    push r8
    popfq
    rol eax, cl
    pushfq
    pop r9
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.rol32mem:
    push r8
    popfq
    rol dword [r11+64], cl
    pushfq
    pop r9
    mov rax, [r11+64]
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.ror32:
    cmp qword [r11+40], 0
    jne .ror32mem
    push r8
    popfq
    ror eax, cl
    pushfq
    pop r9
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.ror32mem:
    push r8
    popfq
    ror dword [r11+64], cl
    pushfq
    pop r9
    mov rax, [r11+64]
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.rcl32:
    cmp qword [r11+40], 0
    jne .rcl32mem
    push r8
    popfq
    rcl eax, cl
    pushfq
    pop r9
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.rcl32mem:
    push r8
    popfq
    rcl dword [r11+64], cl
    pushfq
    pop r9
    mov rax, [r11+64]
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.rcr32:
    cmp qword [r11+40], 0
    jne .rcr32mem
    push r8
    popfq
    rcr eax, cl
    pushfq
    pop r9
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.rcr32mem:
    push r8
    popfq
    rcr dword [r11+64], cl
    pushfq
    pop r9
    mov rax, [r11+64]
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.shl32:
    cmp qword [r11+40], 0
    jne .shl32mem
    push r8
    popfq
    shl eax, cl
    pushfq
    pop r9
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.shl32mem:
    push r8
    popfq
    shl dword [r11+64], cl
    pushfq
    pop r9
    mov rax, [r11+64]
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.shr32:
    cmp qword [r11+40], 0
    jne .shr32mem
    push r8
    popfq
    shr eax, cl
    pushfq
    pop r9
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.shr32mem:
    push r8
    popfq
    shr dword [r11+64], cl
    pushfq
    pop r9
    mov rax, [r11+64]
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.sar32:
    cmp qword [r11+40], 0
    jne .sar32mem
    push r8
    popfq
    sar eax, cl
    pushfq
    pop r9
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.sar32mem:
    push r8
    popfq
    sar dword [r11+64], cl
    pushfq
    pop r9
    mov rax, [r11+64]
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.width64:
    cmp r10, 0
    je .rol64
    cmp r10, 1
    je .ror64
    cmp r10, 2
    je .rcl64
    cmp r10, 3
    je .rcr64
    cmp r10, 4
    je .shl64
    cmp r10, 5
    je .shr64
    cmp r10, 6
    je .sar64
    ret
.rol64:
    cmp qword [r11+40], 0
    jne .rol64mem
    push r8
    popfq
    rol rax, cl
    pushfq
    pop r9
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.rol64mem:
    push r8
    popfq
    rol qword [r11+64], cl
    pushfq
    pop r9
    mov rax, [r11+64]
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.ror64:
    cmp qword [r11+40], 0
    jne .ror64mem
    push r8
    popfq
    ror rax, cl
    pushfq
    pop r9
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.ror64mem:
    push r8
    popfq
    ror qword [r11+64], cl
    pushfq
    pop r9
    mov rax, [r11+64]
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.rcl64:
    cmp qword [r11+40], 0
    jne .rcl64mem
    push r8
    popfq
    rcl rax, cl
    pushfq
    pop r9
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.rcl64mem:
    push r8
    popfq
    rcl qword [r11+64], cl
    pushfq
    pop r9
    mov rax, [r11+64]
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.rcr64:
    cmp qword [r11+40], 0
    jne .rcr64mem
    push r8
    popfq
    rcr rax, cl
    pushfq
    pop r9
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.rcr64mem:
    push r8
    popfq
    rcr qword [r11+64], cl
    pushfq
    pop r9
    mov rax, [r11+64]
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.shl64:
    cmp qword [r11+40], 0
    jne .shl64mem
    push r8
    popfq
    shl rax, cl
    pushfq
    pop r9
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.shl64mem:
    push r8
    popfq
    shl qword [r11+64], cl
    pushfq
    pop r9
    mov rax, [r11+64]
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.shr64:
    cmp qword [r11+40], 0
    jne .shr64mem
    push r8
    popfq
    shr rax, cl
    pushfq
    pop r9
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.shr64mem:
    push r8
    popfq
    shr qword [r11+64], cl
    pushfq
    pop r9
    mov rax, [r11+64]
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.sar64:
    cmp qword [r11+40], 0
    jne .sar64mem
    push r8
    popfq
    sar rax, cl
    pushfq
    pop r9
    mov [r11+48], rax
    mov [r11+56], r9
    ret
.sar64mem:
    push r8
    popfq
    sar qword [r11+64], cl
    pushfq
    pop r9
    mov rax, [r11+64]
    mov [r11+48], rax
    mov [r11+56], r9
    ret

global amd64_phase6_probe
global amd64_phase6_probe_instruction
global amd64_phase6_probe_resume
amd64_phase6_probe:
    mov rax, rcx
    mov ecx, edx
amd64_phase6_probe_instruction:
    shl byte [rax], cl
amd64_phase6_probe_resume:
    ret

; Independent immediate-byte oracle, with a distinct instruction for every count.
phase6_immediate:
    and ecx, 255
    shl r10d, 8
    add ecx, r10d
    lea r9, [rel phase6_imm_table]
    movsxd rdx, dword [r9+rcx*4]
    add r9, rdx
    jmp r9

%macro immediate_cases 2
%assign n 0
%rep 256
phase6_imm_%1_%+n:
    push r8
    popfq
    %2 al, n
    pushfq
    pop r9
    mov [r11+48], rax
    mov [r11+56], r9
    ret
%assign n n+1
%endrep
%endmacro
immediate_cases rol,rol
immediate_cases ror,ror
immediate_cases rcl,rcl
immediate_cases rcr,rcr
immediate_cases shl,shl
immediate_cases shr,shr
immediate_cases sar,sar

section .rdata align=4
phase6_imm_table:
%macro immediate_table 1
%assign n 0
%rep 256
    dd phase6_imm_%1_%+n - phase6_imm_table
%assign n n+1
%endrep
%endmacro
immediate_table rol
immediate_table ror
immediate_table rcl
immediate_table rcr
immediate_table shl
immediate_table shr
immediate_table sar
