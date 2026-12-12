    .text
    .globl bounds_start
bounds_start:
    b       .+0x7fffffc
    b       .-0x8000000
    b       .+0
    b       .+4
    bl      .+0x7fffffc
    bl      .-0x8000000
    b       .+0x1000
    beqz    $r31, .+0x3ffffc
    bnez    $r0, .-0x400000
    beqz    $r1, .+0
    beq     $r31, $r0, .+0x1fffc
    bne     $r0, $r31, .-0x20000
    beq     $r1, $r2, .+0
    jirl    $r31, $r0, 131068
    jirl    $r0, $r31, -131072
    jirl    $r1, $r1, 0
