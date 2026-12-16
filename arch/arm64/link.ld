ENTRY(kernel_start)
SECTIONS {
    . = 0;
    .text : { *(.head) *(.text .text.*) . = ALIGN(4096); }
    text_end = .;
    .rodata : { *(.rodata .rodata.*) . = ALIGN(8); }
    .rela.dyn : { moves_start = .; *(.rela .rela.*) moves_end = .; }
    . = ALIGN(4096);
    read_end = .;
    .data : { *(.data.rel.ro .data.rel.ro.*) *(.got .got.*) *(.data .data.*) . = ALIGN(8); }
    .early (NOLOAD) : { *(.early) }
    .bss (NOLOAD) : { bss_start = .; *(.bss .bss.*) *(COMMON) . = ALIGN(4096); bss_end = .; }
    kernel_end = .;
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) *(.ARM*) }
}
