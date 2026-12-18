ENTRY(transform_start)
PHDRS {
    code PT_LOAD FLAGS(5);
    data PT_LOAD FLAGS(6);
}
SECTIONS {
    . = BASE;
    .text : { *(.text) } :code
    . = BASE + 0x2000;
    .data : { *(.data) } :data
    . = BASE + 0x3000;
    .stack : { *(.stack) } :data
    /DISCARD/ : { *(.comment) *(.note*) }
}
