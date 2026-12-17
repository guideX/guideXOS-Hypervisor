bits 64
default rel
mov qword [rel value], -1
mov eax, [rel value]
lea rbx, [rel value]
value: dq 0
