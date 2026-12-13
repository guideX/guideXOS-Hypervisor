BITS 32

; This is an execution fixture, not firmware or an operating-system boot.
; Load at 0x1000 and execute with flat32 fixture segment caches.
start:
    mov eax, 0x00000000
    mov ecx, 0x80000000
    mov edx, 0xFFFFFFFF
    mov ebx, 0x12345678
    mov esp, 0x89ABCDEF
    mov ebp, 0x0F1E2D3C
    mov esi, 0xA5A55A5A
    mov edi, 0x55AA33CC
    nop

    mov al, 0x00
    mov cl, 0x80
    mov dl, 0xFF
    mov bl, 0x55
    mov ah, 0x11
    mov ch, 0x22
    mov dh, 0x33
    mov bh, 0x44

    ; NASM emits the canonical 89 direction for these register-only pairs.
    mov eax, ecx
    mov edx, ebx
    mov esi, esp
    mov ebp, edi

    ; Exercise the opposite opcode direction and high-byte register mapping.
    db 0x8B, 0xC1             ; mov eax, ecx
    db 0x8B, 0xD3             ; mov edx, ebx
    db 0x88, 0xC4             ; mov ah, al
    db 0x8A, 0xC4             ; mov al, ah
    db 0x88, 0xD8             ; mov al, bl
    db 0x8A, 0xE0             ; mov ah, al

    mov ax, 0x0000
    mov cx, 0x8001
    mov dx, 0xFFFF
    db 0x66, 0x89, 0xC8       ; mov ax, cx
    db 0x66, 0x8B, 0xD9       ; mov bx, cx
    db 0x66, 0x89, 0xD8       ; mov ax, bx
    db 0x66, 0x8B, 0xC3       ; mov ax, bx
    db 0x66, 0x89, 0xC0       ; mov ax, ax
    mov eax, eax
    nop
