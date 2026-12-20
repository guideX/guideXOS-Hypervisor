BITS 32
ORG 0x1000
; Each case starts with the same register and RAM image.
mov eax, 0x11223344
mov ecx, 3
mov edx, 4
mov ebx, 0x2000
mov esp, 0x3040
mov ebp, 0x3040
mov esi, 8
mov edi, 12

%if CASE = 1
; Sum four guest array elements and store the result.
mov eax, [ebx]
add eax, [ebx+4]
add eax, [ebx+8]
add eax, [ebx+12]
mov [ebx+32], eax
%elif CASE = 2
mov eax, [ebx+ecx*4+8]
mov [ebx+edx*8-4], eax
mov al, [ebx+esi*2+1]
mov [ebx+edi+3], al
%elif CASE = 3
mov eax, [ebp-12]
mov [ebp-8], eax
add word [ebp-6], 0x8123
%elif CASE = 4
mov eax, [esp+4]
mov [esp-4], eax
inc byte [esp-1]
%elif CASE = 5
mov edx, [0x2004]
mov [ecx*4+0x2000], eax
mov edx, [esi*2+0x2000]
%elif CASE = 6
mov dword [ebx], 0xffffffff
add dword [ebx], 1
adc dword [ebx+4], 0
sbb dword [ebx+8], -1
adc word [ebx+12], 0x7fff
sub dword [ebx+16], 0x12345678
sub eax, [ebx+16]
adc eax, [ebx+4]
%elif CASE = 7
cmp [ebx], eax
cmp eax, [ebx+4]
and byte [ebx+1], 0x7f
or word [ebx+2], 0x8001
xor [ebx+4], edx
test dword [ebx+4], 0x12345678
test [ebx], eax
and eax, [ebx]
or eax, [ebx+4]
xor eax, [ebx+8]
%elif CASE = 8
inc byte [ebx]
dec word [ebx+2]
neg dword [ebx+4]
not byte [ebx+8]
%elif CASE = 9
lea eax, [ebx+ecx*8-128]
lea edx, [ecx*4+0xdeadbeef]
lea ax, [esp+esi*2+0x1234]
lea eax, [bx+si+0x7f]
lea edx, [bp+di-128]
%elif CASE = 10
mov word [ebx+1], 0x9876
mov ax, [ebx+1]
add word [ebx+1], ax
mov byte [ebx+3], 0x80
mov ah, [ebx+3]
mov [ebx+5], ah
mov eax, [bx+si]
%endif
