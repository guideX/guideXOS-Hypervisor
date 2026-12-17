bits 64
default rel
global amd64_phase2_body
section .text
amd64_phase2_body:
%include "amd64_phase2_body.inc"
ret
phase2_constant: dq 0x1122334455667788
