bits 64
section .text
global amd64_phase7_native
; RCX points to destination, count, flags, operation, width, form, result, flags out, scratch, source.
; Form 0 is CL register, 1 immediate register, 2 CL memory, 3 immediate memory.
amd64_phase7_native:
    mov r11, rcx
    mov rax, [r11]
    mov rdx, [r11+72]
    mov r8, [r11+16]
    mov r10, [r11+24]
    mov r9, [r11+32]
    mov rcx, [r11+8]
    mov [r11+64], rax
    cmp qword [r11+40], 1
    je p7_immediate
    cmp qword [r11+40], 3
    je p7_immediate
; Dispatch before setting flags.
%macro dispatch_width 1
    cmp r9, %1
    je %%width
    jmp %%end
%%width:
    cmp r10, 0
    je %%left
    jmp %%right
%%left:
    cmp qword [r11+40], 2
    je cl_shld_%1_mem
    jmp cl_shld_%1_reg
%%right:
    cmp qword [r11+40], 2
    je cl_shrd_%1_mem
    jmp cl_shrd_%1_reg
%%end:
%endmacro
    dispatch_width 16
    dispatch_width 32
    dispatch_width 64
    ret
%macro make_cl 5
cl_%1_%2_%3:
    push r8
    popfq
%if %3 = 0
    %1 %4, %5, cl
%else
    %1 [r11+64], %5, cl
%endif
    jmp p7_capture
%endmacro
; Use numeric suffixes for macro labels.
%macro cl_pair 4
make_cl shld, %1, 0, %2, %3
make_cl shld, %1, 1, %2, %3
make_cl shrd, %1, 0, %2, %3
make_cl shrd, %1, 1, %2, %3
%endmacro
; Dispatch labels use 0 and 1 for register and memory.
%undef dispatch_width
%macro cl_alias 1
cl_shld_%1_reg: jmp cl_shld_%1_0
cl_shld_%1_mem: jmp cl_shld_%1_1
cl_shrd_%1_reg: jmp cl_shrd_%1_0
cl_shrd_%1_mem: jmp cl_shrd_%1_1
%endmacro
cl_alias 16
cl_alias 32
cl_alias 64
cl_pair 16, ax, dx, word
cl_pair 32, eax, edx, dword
cl_pair 64, rax, rdx, qword
p7_capture:
    pushfq
    pop r9
    cmp qword [r11+40], 2
    jb p7_register
    mov rax, [r11+64]
p7_register:
    mov [r11+48], rax
    mov [r11+56], r9
    ret
p7_immediate:
    and ecx, 255
    shl r10d, 1
    mov eax, 0
    cmp r9, 32
    je p7_w32
    cmp r9, 64
    je p7_w64
    jmp p7_index
p7_w32:
    mov eax, 4
    jmp p7_index
p7_w64:
    mov eax, 8
p7_index:
    add eax, r10d
    mov r10d, [r11+40]
    shr r10d, 1
    add eax, r10d
    shl eax, 8
    add eax, ecx
    lea r9, [rel imm_table]
    movsxd r10, dword [r9+rax*4]
    add r9, r10
    ; Restore destination and count-independent input registers before the instruction.
    mov rax, [r11]
    mov rdx, [r11+72]
    jmp r9
%macro imm_cases 5
%assign n 0
%rep 256
imm_%1_%2_%3_%+n:
    push r8
    popfq
%if %3 = 0
    %1 %4, %5, n
%else
    %1 [r11+64], %5, n
%endif
    jmp p7_capture
%assign n n+1
%endrep
%endmacro
imm_cases shld, 16, 0, ax, dx
imm_cases shld, 16, 1, word, dx
imm_cases shrd, 16, 0, ax, dx
imm_cases shrd, 16, 1, word, dx
imm_cases shld, 32, 0, eax, edx
imm_cases shld, 32, 1, dword, edx
imm_cases shrd, 32, 0, eax, edx
imm_cases shrd, 32, 1, dword, edx
imm_cases shld, 64, 0, rax, rdx
imm_cases shld, 64, 1, qword, rdx
imm_cases shrd, 64, 0, rax, rdx
imm_cases shrd, 64, 1, qword, rdx
section .rdata align=4
imm_table:
%macro imm_table_group 3
%assign n 0
%rep 256
    dd imm_%1_%2_%3_%+n - imm_table
%assign n n+1
%endrep
%endmacro
imm_table_group shld, 16, 0
imm_table_group shld, 16, 1
imm_table_group shrd, 16, 0
imm_table_group shrd, 16, 1
imm_table_group shld, 32, 0
imm_table_group shld, 32, 1
imm_table_group shrd, 32, 0
imm_table_group shrd, 32, 1
imm_table_group shld, 64, 0
imm_table_group shld, 64, 1
imm_table_group shrd, 64, 0
imm_table_group shrd, 64, 1
section .text
global amd64_phase7_probe
global amd64_phase7_probe_left
global amd64_phase7_probe_right
global amd64_phase7_probe_resume
; RCX is the destination address, EDX the count, R8 the source, R9D selects direction.
amd64_phase7_probe:
    mov r10, rcx
    mov ecx, edx
    test r9d, r9d
    jnz amd64_phase7_probe_right
amd64_phase7_probe_left:
    shld qword [r10], r8, cl
    jmp amd64_phase7_probe_resume
amd64_phase7_probe_right:
    shrd qword [r10], r8, cl
amd64_phase7_probe_resume:
    ret
