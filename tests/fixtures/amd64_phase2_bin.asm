bits 64
default rel
%include "amd64_phase2_body.inc"
ret                         ; native-only boundary
phase2_constant: dq 0x1122334455667788
