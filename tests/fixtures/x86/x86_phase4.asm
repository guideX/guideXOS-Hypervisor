BITS 32
ORG 0x1000

start:
    mov ecx, 2
    jmp near jump_top
jump_done:
    mov ecx, 100
    mov eax, 0
sum_loop:
    add eax, ecx
    dec ecx
    jnz sum_loop
    mov edi, sum_result
    mov [edi], eax

    ; Exercise every short condition code through the same production decoder.
    mov eax, 7
    cmp eax, eax
    jo short .o
    jmp short .o_done
.o: nop
.o_done:
    cmp eax, eax
    jno short .no
    jmp short .no_done
.no: nop
.no_done:
    cmp eax, eax
    jb short .b
    jmp short .b_done
.b: nop
.b_done:
    cmp eax, eax
    jae short .ae
    jmp short .ae_done
.ae: nop
.ae_done:
    cmp eax, eax
    je short .e
    jmp short .e_done
.e: nop
.e_done:
    cmp eax, eax
    jne short .ne
    jmp short .ne_done
.ne: nop
.ne_done:
    cmp eax, eax
    jbe short .be
    jmp short .be_done
.be: nop
.be_done:
    cmp eax, eax
    ja short .a
    jmp short .a_done
.a: nop
.a_done:
    cmp eax, eax
    js short .s
    jmp short .s_done
.s: nop
.s_done:
    cmp eax, eax
    jns short .ns
    jmp short .ns_done
.ns: nop
.ns_done:
    cmp eax, eax
    jp short .p
    jmp short .p_done
.p: nop
.p_done:
    cmp eax, eax
    jnp short .np
    jmp short .np_done
.np: nop
.np_done:
    cmp eax, eax
    jl short .l
    jmp short .l_done
.l: nop
.l_done:
    cmp eax, eax
    jge short .ge
    jmp short .ge_done
.ge: nop
.ge_done:
    cmp eax, eax
    jle short .le
    jmp short .le_done
.le: nop
.le_done:
    cmp eax, eax
    jg short .g
    jmp short .g_done
.g: nop
.g_done:

    ; Near Jcc encoding and fall-through are used in addition to rel8 forms.
    cmp eax, 7
    je near .near_taken
    jmp short .near_done
.near_taken:
    mov edx, 1
.near_done:
    cmp eax, 8
cp_before_not_taken_jcc:
    je near .near_not_taken
.near_not_taken:

    ; Register preservation by real PUSH/POP instructions.
    mov eax, 0x11111111
    mov ecx, 0x22222222
    mov edx, 0x33333333
    mov ebx, 0x44444444
    mov ebp, 0x55555555
    mov esi, 0x66666666
    mov edi, 0x77777777
cp_before_push:
    push eax
    push ecx
    push edx
    push ebx
    push ebp
    push esi
    push edi
cp_after_stack_write:
    mov eax, 0
    mov ecx, 0
    mov edx, 0
    mov ebx, 0
    mov ebp, 0
    mov esi, 0
    mov edi, 0
    pop edi
cp_before_pop:
    pop esi
    pop ebp
    pop ebx
    pop edx
    pop ecx
    pop eax

    ; Immediate sign extension, 16-bit operands, and memory POP destination.
    push byte -128
    pop dword [imm8_result]
    push word 0x80FF
    pop word [word_result]

    ; Nested calls and EBP-based frames, with an argument in ordinary RAM.
cp_before_call:
    call outer
cp_after_call:
    mov edi, nested_result
    mov [edi], eax

    ; A bounded recursive call workload exercises nested return addresses.
    mov ecx, 4
    call recurse

    ; Signed and unsigned comparisons take separate paths.
    mov eax, 0xFFFFFFFF
    cmp eax, 0
cp_before_taken_jcc:
    jl short signed_less
    mov ebx, 0
    jmp short signed_done
signed_less:
    mov ebx, 1
signed_done:
    cmp eax, 1
    ja short unsigned_greater
    mov edx, 0
    jmp short unsigned_done
unsigned_greater:
    mov edx, 1
unsigned_done:
    mov [compare_result], ebx
    mov [compare_result + 4], edx

    ; Indirect register and memory CALL targets resolve before the stack write.
    mov ebx, indirect_register_worker
    call ebx
    mov dword [target_pointer], indirect_memory_worker
cp_before_indirect_memory_call:
    call dword [target_pointer]

    ; RET imm16 removes two 32-bit arguments in the callee.
    push dword 0x11
    push dword 0x22
    call cleanup_args
    mov edi, cleanup_result
    mov [edi], eax

    ; Mixed 16-bit stack operands retain the independent 32-bit stack profile.
    mov ax, 0x0200
    push word 0x100
    pop bx
    ; External boundary is the byte immediately following this instruction.
    jmp short program_end

jump_top:
    dec ecx
    cmp ecx, 0
    jne short jump_back
    jmp near jump_done
jump_back:
    jmp short jump_top

outer:
    push ebp
    mov ebp, esp
    push ebx
    mov edi, sum_result
    mov eax, [edi]
    add eax, 1
    push eax
    call inner
    add esp, 4
    pop ebx
    mov esp, ebp
    pop ebp
    ret

inner:
    push ebp
    mov ebp, esp
cp_nested_frame:
    mov eax, [ebp + 8]
    add eax, 2
    mov edi, nested_result
    mov [edi], eax
    mov esp, ebp
    pop ebp
cp_before_ret:
    ret

recurse:
    push ebp
    mov ebp, esp
    push ecx
    cmp ecx, 0
    je short .base
    dec ecx
    call recurse
.base:
    pop ecx
    mov esp, ebp
    pop ebp
    ret

indirect_register_worker:
    mov dword [indirect_result], 0xB16B00B5
    ret

indirect_memory_worker:
    mov dword [indirect_result + 4], 0xC0DEC0DE
    ret

cleanup_args:
    mov eax, [esp + 4]
    add eax, [esp + 8]
cp_before_ret_imm:
    ret 8

program_end:
    nop
    jmp program_end

times 0x8000 - ($ - $$) db 0
sum_result:       dd 0
nested_result:    dd 0
imm8_result:      dd 0
word_result:      dw 0
compare_result:   dd 0, 0
indirect_result:  dd 0, 0
cleanup_result:   dd 0
target_pointer:   dd 0
