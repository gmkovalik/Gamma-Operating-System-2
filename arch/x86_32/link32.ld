ENTRY(_start)
SECTIONS
{
    . = 0x100000;
    __text_start = .;
    .text : { *(.text.entry) *(.text*) }
    .rodata : ALIGN(16) { *(.rodata*) }
    . = ALIGN(4096);
    __read_end = .;
    .data : ALIGN(16) { *(.data*) }
    .bss : ALIGN(16) { __bss_start = .; *(.bss*) *(COMMON) __bss_end = .; }
    __kernel_end = .;
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
