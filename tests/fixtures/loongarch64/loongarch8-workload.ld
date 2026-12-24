OUTPUT_ARCH(loongarch)
ENTRY(loongarch8_workload_start)
SECTIONS
{
    . = BASE;
    .text : { *(.text) }
    . = BASE + 0x2000;
    .data : { *(.data) }
}
