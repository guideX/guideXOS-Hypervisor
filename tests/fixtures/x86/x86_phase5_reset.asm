BITS 16
ORG 0xFFFFFFF0

reset_entry:
    mov ax, 0x1234
    mov bx, 0x0010
    mov si, 0x0002
    mov [bx + si], ax
