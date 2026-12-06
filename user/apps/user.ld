ENTRY(main)

PHDRS
{
    app PT_LOAD FLAGS(7);
}

SECTIONS
{
    . = 0x04000000;
    .text : { *(.text*) } :app
    .rodata : { *(.rodata*) } :app
    .data : { *(.data*) } :app
    .bss : { *(.bss*) *(COMMON) } :app
    /DISCARD/ : { *(.eh_frame*) *(.note*) *(.comment*) }
}
