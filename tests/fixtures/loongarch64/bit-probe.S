    .text
    .globl bit_probe_start
bit_probe_start:
    clo.w $r4, $r5
    clz.w $r4, $r5
    cto.w $r4, $r5
    ctz.w $r4, $r5
    clo.d $r4, $r5
    clz.d $r4, $r5
    cto.d $r4, $r5
    ctz.d $r4, $r5
    bstrins.w $r4, $r5, 31, 0
    bstrpick.w $r4, $r5, 31, 0
    bstrins.d $r4, $r5, 63, 0
    bstrpick.d $r4, $r5, 63, 0
    bstrins.w $r5, $r5, 31, 31
    bstrpick.w $r5, $r5, 31, 31
    bstrins.d $r5, $r5, 63, 63
    bstrpick.d $r5, $r5, 63, 63
    bstrins.w $r0, $r5, 12, 3
    bstrpick.d $r0, $r5, 42, 9
    clo.w $r0, $r5
    ctz.d $r5, $r5
bit_probe_end:
    addi.d $r11, $r0, 93
    addi.d $r4, $r0, 0
    syscall 0
