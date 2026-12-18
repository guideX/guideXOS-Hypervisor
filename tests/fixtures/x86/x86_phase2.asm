; NASM -f bin -DCASE=1..7. All termination boundaries are external.
BITS 32
ORG 0x1000

%if CASE = 1
    ; Carry propagation across widths
    mov eax, 0xffffffff
    mov ebx, 0
    mov ecx, 0
    add eax, 1
    adc ebx, 0
    adc ecx, 0
    mov ax, 0xffff
    add ax, 1
    adc bx, 0
    mov al, 0xff
    add al, 1
    adc bl, 0
%elif CASE = 2
    ; Borrow propagation and comparisons
    mov eax, 0
    mov ebx, 0
    mov ecx, 1
    sub eax, ecx
    sbb ebx, 0
    sbb ecx, 0
    cmp eax, ebx
    mov ax, 0
    sub ax, 1
    sbb cx, 0
    mov al, 0
    sub al, 1
    sbb ch, 0
%elif CASE = 3
    ; Signed boundaries, including overflow without carry
    mov eax, 0x7fffffff
    add eax, 1
    sub eax, 1
    neg eax
    mov ax, 0x8000
    neg ax
    inc ax
    dec ax
    mov al, 0x7f
    add al, 1
    neg al
%elif CASE = 4
    ; Logical operations and non-writing comparisons
    mov eax, 0x55aa55aa
    mov ebx, 0xaa55aa55
    and eax, ebx
    or eax, ebx
    xor ax, bx
    test al, bh
    cmp ax, bx
    and al, 0x0f
    or ax, 0x8000
    xor eax, 0xffffffff
    test eax, 0x80000000
    cmp eax, eax
%elif CASE = 5
    ; Register aliases and overlapping operands
    mov eax, 0x1234ab7f
    mov ecx, 0x89abcdef
    add al, ah
    adc ah, al
    sub ch, cl
    xor ax, cx
    add eax, ecx
    sbb ah, ah
    mov edx, 0x80007600
    mov ebx, 0x76543210
    cmp dh, bh
    test dl, bl
%elif CASE = 6
    ; Group 1 extensions, including sign-extended imm8
    mov eax, 0x80000000
    db 0x83, 0xc0, 0x80
    db 0x83, 0xd0, 0xff
    db 0x83, 0xd8, 0x7f
    db 0x66, 0x83, 0xe0, 0xff
    db 0x80, 0xc4, 0x80
    db 0x81, 0xc8, 0x78, 0x56, 0x34, 0x12
    db 0x83, 0xf0, 0x01
    db 0x83, 0xe8, 0x00
    db 0x83, 0xf8, 0xff
%elif CASE = 7
    ; Unary groups and legacy register encodings
    mov eax, 0xffffffff
    add eax, 1
    inc eax
    dec ax
    inc ah
    dec al
    not eax
    neg ax
    test ah, 0x80
    neg al
    not bh
    inc edi
    dec edi
%else
    %error CASE must be 1 through 7
%endif
