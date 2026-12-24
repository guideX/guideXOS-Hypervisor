bits 64
section .text
global amd64_phase8_native
; RCX points to a 72-byte input/output record:
; base value, offset, RFLAGS, op index, width, form, memory pointer, RFLAGS out, result out.
; form 0/1 is register/register-offset or register/imm8; form 2/3 is memory/register-offset or memory/imm8.
amd64_phase8_native:
    mov r11, rcx
    mov rax, [r11]
    mov rdx, [r11+8]
    mov r8, [r11+16]
    mov r9, [r11+24]
    mov r10, [r11+32]
    mov rcx, [r11+40]
    cmp rcx, 2
    jb .register_base
    mov rax, [r11+48]
.register_base:
    cmp r10, 16
    je .width16
    cmp r10, 32
    je .width32
    mov r10d, 2
    jmp .index
.width16:
    xor r10d, r10d
    jmp .index
.width32:
    mov r10d, 1
.index:
    ; Index is op*6 + width*2 + memory-base bit.
    imul r9d, r9d, 6
    lea r10d, [r9d+r10d*2]
    shr ecx, 1
    and ecx, 1
    add r10d, ecx
    mov ecx, [r11+40]
    test ecx, 1
    jnz .immediate
    cmp ecx, 2
    jae .register_memory_ready
    mov rax, [r11]
.register_memory_ready:
    lea r9, [rel register_dispatch]
    jmp qword [r9+r10*8]
.immediate:
    movzx edx, byte [r11+8]
    shl r10, 8
    add r10, rdx
    lea r9, [rel immediate_dispatch]
    jmp qword [r9+r10*8]
phase8_capture:
    pushfq
    pop r9
    mov [r11+56], r9
    mov rcx, [r11+40]
    cmp rcx, 2
    jae .memory_result
    mov [r11+64], rax
    ret
.memory_result:
    mov rax, [r11+48]
    mov rax, [rax]
    mov [r11+64], rax
    ret

%macro make_register_cases 7
register_%1_%2_%3:
    push r8
    popfq
%if %3 = 0
    %4 %5, %6
%else
    %4 %7 [rax], %6
%endif
    jmp phase8_capture
%endmacro

; Register-offset cases are emitted in the same order as register_dispatch.
%macro reg_pair 6
make_register_cases %1, %2, 0, %3, %4, %5, %6
make_register_cases %1, %2, 1, %3, %4, %5, %6
%endmacro
reg_pair 0,16,bt,ax,dx,word
reg_pair 0,32,bt,eax,edx,dword
reg_pair 0,64,bt,rax,rdx,qword
reg_pair 1,16,bts,ax,dx,word
reg_pair 1,32,bts,eax,edx,dword
reg_pair 1,64,bts,rax,rdx,qword
reg_pair 2,16,btr,ax,dx,word
reg_pair 2,32,btr,eax,edx,dword
reg_pair 2,64,btr,rax,rdx,qword
reg_pair 3,16,btc,ax,dx,word
reg_pair 3,32,btc,eax,edx,dword
reg_pair 3,64,btc,rax,rdx,qword

; Register offset dispatch entries: op, width, register base then memory base.
register_dispatch:
    dq register_0_16_0,register_0_16_1,register_0_32_0,register_0_32_1,register_0_64_0,register_0_64_1
    dq register_1_16_0,register_1_16_1,register_1_32_0,register_1_32_1,register_1_64_0,register_1_64_1
    dq register_2_16_0,register_2_16_1,register_2_32_0,register_2_32_1,register_2_64_0,register_2_64_1
    dq register_3_16_0,register_3_16_1,register_3_32_0,register_3_32_1,register_3_64_0,register_3_64_1

; Each immediate variant has a literal imm8, including values above operand width.
%macro immediate_cases 5
%assign imm 0
%rep 256
immediate_%1_%2_%3_%+imm:
    push r8
    popfq
%if %3 = 0
    %4 %5, imm
%else
    %4 %5 [rax], imm
%endif
    jmp phase8_capture
%assign imm imm+1
%endrep
%endmacro
immediate_cases 0,16,0,bt,ax
immediate_cases 0,16,1,bt,word
immediate_cases 0,32,0,bt,eax
immediate_cases 0,32,1,bt,dword
immediate_cases 0,64,0,bt,rax
immediate_cases 0,64,1,bt,qword
immediate_cases 1,16,0,bts,ax
immediate_cases 1,16,1,bts,word
immediate_cases 1,32,0,bts,eax
immediate_cases 1,32,1,bts,dword
immediate_cases 1,64,0,bts,rax
immediate_cases 1,64,1,bts,qword
immediate_cases 2,16,0,btr,ax
immediate_cases 2,16,1,btr,word
immediate_cases 2,32,0,btr,eax
immediate_cases 2,32,1,btr,dword
immediate_cases 2,64,0,btr,rax
immediate_cases 2,64,1,btr,qword
immediate_cases 3,16,0,btc,ax
immediate_cases 3,16,1,btc,word
immediate_cases 3,32,0,btc,eax
immediate_cases 3,32,1,btc,dword
immediate_cases 3,64,0,btc,rax
immediate_cases 3,64,1,btc,qword

immediate_dispatch:
%macro immediate_table 3
%assign imm 0
%rep 256
    dq immediate_%1_%2_%3_%+imm
%assign imm imm+1
%endrep
%endmacro
immediate_table 0,16,0
immediate_table 0,16,1
immediate_table 0,32,0
immediate_table 0,32,1
immediate_table 0,64,0
immediate_table 0,64,1
immediate_table 1,16,0
immediate_table 1,16,1
immediate_table 1,32,0
immediate_table 1,32,1
immediate_table 1,64,0
immediate_table 1,64,1
immediate_table 2,16,0
immediate_table 2,16,1
immediate_table 2,32,0
immediate_table 2,32,1
immediate_table 2,64,0
immediate_table 2,64,1
immediate_table 3,16,0
immediate_table 3,16,1
immediate_table 3,32,0
immediate_table 3,32,1
immediate_table 3,64,0
immediate_table 3,64,1

section .text
global amd64_phase8_probe
global amd64_phase8_probe_bt
global amd64_phase8_probe_bts
global amd64_phase8_probe_btr
global amd64_phase8_probe_btc
global amd64_phase8_probe_resume
; RCX is a controlled page pointer; EDX selects BT, BTS, BTR or BTC.
amd64_phase8_probe:
    mov r10, rcx
    cmp edx, 0
    je amd64_phase8_probe_bt
    cmp edx, 1
    je amd64_phase8_probe_bts
    cmp edx, 2
    je amd64_phase8_probe_btr
    jmp amd64_phase8_probe_btc
amd64_phase8_probe_bt:
    bt qword [r10], 0
    jmp amd64_phase8_probe_resume
amd64_phase8_probe_bts:
    bts qword [r10], 0
    jmp amd64_phase8_probe_resume
amd64_phase8_probe_btr:
    btr qword [r10], 0
    jmp amd64_phase8_probe_resume
amd64_phase8_probe_btc:
    btc qword [r10], 0
amd64_phase8_probe_resume:
    ret

section .text
global amd64_phase8_register_alias
; Record: destination/offset register value, flags, op index, width, flags out, result out.
amd64_phase8_register_alias:
    mov r11, rcx
    mov rax, [r11]
    mov r8, [r11+8]
    mov r9, [r11+16]
    mov r10, [r11+24]
    cmp r10, 16
    je .alias16
    cmp r10, 32
    je .alias32
    cmp r9, 0
    je .alias_bt64
    cmp r9, 1
    je .alias_bts64
    cmp r9, 2
    je .alias_btr64
    jmp .alias_btc64
.alias16:
    cmp r9, 0
    je .alias_bt16
    cmp r9, 1
    je .alias_bts16
    cmp r9, 2
    je .alias_btr16
    jmp .alias_btc16
.alias32:
    cmp r9, 0
    je .alias_bt32
    cmp r9, 1
    je .alias_bts32
    cmp r9, 2
    je .alias_btr32
    jmp .alias_btc32
.alias_bt16:
    push r8
    popfq
    bt ax, ax
    jmp .alias_capture
.alias_bts16:
    push r8
    popfq
    bts ax, ax
    jmp .alias_capture
.alias_btr16:
    push r8
    popfq
    btr ax, ax
    jmp .alias_capture
.alias_btc16:
    push r8
    popfq
    btc ax, ax
    jmp .alias_capture
.alias_bt32:
    push r8
    popfq
    bt eax, eax
    jmp .alias_capture
.alias_bts32:
    push r8
    popfq
    bts eax, eax
    jmp .alias_capture
.alias_btr32:
    push r8
    popfq
    btr eax, eax
    jmp .alias_capture
.alias_btc32:
    push r8
    popfq
    btc eax, eax
    jmp .alias_capture
.alias_bt64:
    push r8
    popfq
    bt rax, rax
    jmp .alias_capture
.alias_bts64:
    push r8
    popfq
    bts rax, rax
    jmp .alias_capture
.alias_btr64:
    push r8
    popfq
    btr rax, rax
    jmp .alias_capture
.alias_btc64:
    push r8
    popfq
    btc rax, rax
.alias_capture:
    pushfq
    pop r9
    mov [r11+32], r9
    mov [r11+40], rax
    ret

global amd64_phase8_address_alias
; Record: offset, flags, operation, width, memory pointer, flags out.
amd64_phase8_address_alias:
    push rbx
    push rdi
    mov r11, rcx
    mov rbx, [r11]
    mov r8, [r11+8]
    mov r9, [r11+16]
    mov rdi, [r11+32]
    cmp r9, 0
    je .address_bt
    cmp r9, 1
    je .address_bts
    cmp r9, 2
    je .address_btr
    jmp .address_btc
.address_bt:
    push r8
    popfq
    bt dword [rdi+rbx], ebx
    jmp .address_capture
.address_bts:
    push r8
    popfq
    bts dword [rdi+rbx], ebx
    jmp .address_capture
.address_btr:
    push r8
    popfq
    btr dword [rdi+rbx], ebx
    jmp .address_capture
.address_btc:
    push r8
    popfq
    btc dword [rdi+rbx], ebx
.address_capture:
    pushfq
    pop r9
    mov [r11+40], r9
    pop rdi
    pop rbx
    ret

global amd64_phase8_extended_alias
; Record: initial value, unused, RFLAGS, operation, width, register index,
; RFLAGS out, destination out. Exercise R8 through R15 with both REX fields set.
amd64_phase8_extended_alias:
    push r12
    push r13
    push r14
    push r15
    mov r11, rcx
    mov eax, [r11+24]
    imul eax, eax, 3
    mov ecx, [r11+32]
    cmp ecx, 16
    je .extended_width16
    cmp ecx, 32
    je .extended_width32
    add eax, 2
    jmp .extended_width_ready
.extended_width16:
    jmp .extended_width_ready
.extended_width32:
    add eax, 1
.extended_width_ready:
    imul eax, eax, 8
    add eax, [r11+40]
    lea r10, [rel extended_alias_dispatch]
    jmp qword [r10+rax*8]

%macro extended_alias_leaf 5
extended_alias_%1_%2_%3:
    push r11
    mov rax, r11
    mov %4, [rax]
    push qword [rax+16]
    popfq
    %5 %4, %4
    pushfq
    pop rdx
    mov rcx, [rsp]
    mov [rcx+48], rdx
%if %2 = 16
    movzx rax, %4
%elif %2 = 32
    mov eax, %4
%else
    mov rax, %4
%endif
    mov [rcx+56], rax
    add rsp, 8
    jmp extended_alias_restore
%endmacro

%macro extended_alias_set 3
extended_alias_leaf %1,16,%3,r%3w,%2
extended_alias_leaf %1,32,%3,r%3d,%2
extended_alias_leaf %1,64,%3,r%3,%2
%endmacro

%macro extended_alias_op 2
extended_alias_set %1,%2,8
extended_alias_set %1,%2,9
extended_alias_set %1,%2,10
extended_alias_set %1,%2,11
extended_alias_set %1,%2,12
extended_alias_set %1,%2,13
extended_alias_set %1,%2,14
extended_alias_set %1,%2,15
%endmacro
extended_alias_op 0,bt
extended_alias_op 1,bts
extended_alias_op 2,btr
extended_alias_op 3,btc

extended_alias_dispatch:
%macro extended_alias_table 1
    dq extended_alias_%1_16_8,extended_alias_%1_16_9
    dq extended_alias_%1_16_10,extended_alias_%1_16_11
    dq extended_alias_%1_16_12,extended_alias_%1_16_13
    dq extended_alias_%1_16_14,extended_alias_%1_16_15
    dq extended_alias_%1_32_8,extended_alias_%1_32_9
    dq extended_alias_%1_32_10,extended_alias_%1_32_11
    dq extended_alias_%1_32_12,extended_alias_%1_32_13
    dq extended_alias_%1_32_14,extended_alias_%1_32_15
    dq extended_alias_%1_64_8,extended_alias_%1_64_9
    dq extended_alias_%1_64_10,extended_alias_%1_64_11
    dq extended_alias_%1_64_12,extended_alias_%1_64_13
    dq extended_alias_%1_64_14,extended_alias_%1_64_15
%endmacro
extended_alias_table 0
extended_alias_table 1
extended_alias_table 2
extended_alias_table 3

extended_alias_restore:
    pop r15
    pop r14
    pop r13
    pop r12
    ret
