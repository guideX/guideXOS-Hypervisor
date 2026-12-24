    .text
    .align 2
    .globl loongarch8_probe_start
loongarch8_probe_start:
    ext.w.b $r0, $r0
    ext.w.b $r31, $r31
    ext.w.h $r0, $r31
    ext.w.h $r31, $r0
    bytepick.w $r0, $r0, $r0, 0
    bytepick.w $r31, $r31, $r31, 1
    bytepick.w $r0, $r31, $r0, 2
    bytepick.w $r31, $r0, $r31, 3
    bytepick.d $r0, $r0, $r0, 0
    bytepick.d $r31, $r31, $r31, 1
    bytepick.d $r0, $r31, $r0, 2
    bytepick.d $r31, $r0, $r31, 3
    bytepick.d $r0, $r0, $r31, 4
    bytepick.d $r31, $r31, $r0, 5
    bytepick.d $r0, $r31, $r31, 6
    bytepick.d $r31, $r0, $r0, 7
loongarch8_probe_end:
