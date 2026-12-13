; AMD64-1 reference sequence. Keep this body limited to the implemented subset.
mov rax, 0x7fffffffffffffff
mov ebx, 1
add rax, rbx                    ; signed overflow, no unsigned carry
; Same-register XOR followed by an unsigned borrow.
xor ecx, ecx
sub rcx, rbx                    ; unsigned borrow boundary
mov rdx, 0x1122334455667788
mov dx, 0x1234                  ; 16-bit alias preserves upper bits
mov dh, 0x56                    ; legacy high-byte alias
mov dl, 0x78
mov rbp, 0x5566778899aabbcc
mov rsi, 0x1020304050607080
mov rdi, 0x8877665544332211
mov r8d, 0xffffffff             ; 32-bit write zero-extends R8
mov r9, 0x0123456789abcdef
mov r11, 0x0f1e2d3c4b5a6978
mov r10, rax                     ; 64-bit register-direct MOV
xor r10, r10                    ; same-register XOR
mov r12, 0x8877665544332211
mov r12b, al                     ; REX.R selects an extended low byte register
mov r13d, 0x89abcdef
mov r14, 0x8877665544332211
mov r14w, 0x1357
mov r15, 0xffffffff00000000     ; construct maximum-width operand with supported MOV
mov r14d, 0xffffffff             ; zero-extended 32-bit addend
add r15, r14                     ; R15 becomes UINT64_MAX without carry
add r15, rbx                     ; R15 wraps to zero with CF=1
cmp rax, rbx                    ; final flags are all defined
ret
