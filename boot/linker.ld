ENTRY(kernel_main)

PHDRS
{
    text PT_LOAD FLAGS(0x5);
    data PT_LOAD FLAGS(0x3);
}

SECTIONS
{
    . = 0x100000;
    __kernel_text_start = .;

    .text ALIGN(4) :
    {
        KEEP(*(.text.entry))
        *(.text)
        *(.text.*)
    } :text

    .rodata ALIGN(4) :
    {
        *(.rodata)
        *(.rodata.*)
    } :text
    __kernel_ro_end = .;

    .data ALIGN(4) :
    {
        *(.data)
        *(.data.*)
    } :data

    .got ALIGN(4) :
    {
        *(.got)
        *(.got.plt)
    } :data

    .init_array ALIGN(4) :
    {
        *(.init_array)
        *(.init_array.*)
    } :data

    __kernel_load_end = .;

    .bss 0x01000000 : AT(0x01000000)
    {
        __bss_start = .;
        *(COMMON)
        *(.bss)
        *(.bss.*)
        . = ALIGN(4);
        __bss_end = .;
    } :data

    /DISCARD/ :
    {
        *(.comment)
        *(.eh_frame)
        *(.note*)
    }

    .stack ALIGN(4) :
    {
        . += 0x1000;
        __stack_end = .;
    } :data
}

ASSERT(__kernel_load_end <= 0x00200000, "Blad linkera: jadro przekracza 0x00200000 i nadpisze alokator ramek");
ASSERT(__kernel_load_end <= __bss_start, "Blad linkera: sekcje ladujace sie nachodza na sekcje .bss");
ASSERT(__bss_start >= 0x01000000, "Blad linkera: sekcja .bss zaczyna sie ponizej 0x01000000");
ASSERT(__bss_end <= 0x02800000, "Blad linkera: sekcja .bss przekracza zmapowana pamiec jadra (40 MiB)");
ASSERT(__stack_end <= 0x02800000, "Blad linkera: stos przekracza zmapowana pamiec jadra (40 MiB)");