ENTRY(probe_start)
PHDRS { code PT_LOAD FLAGS(5); }
SECTIONS {
    . = 0x10000;
    .text : { *(.text) } :code
    /DISCARD/ : { *(.comment) *(.note*) }
}
