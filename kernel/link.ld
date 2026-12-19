OUTPUT_FORMAT("a.out-pdp11")
ENTRY(_start)
SECTIONS
{
    .text 0x200 : {
        *entry.o(.text)
        *(.text .text.*)
        *(.rodata .rodata.*)
        . = ALIGN(2);
    }
    .data : { *(.data .data.*) . = ALIGN(2); }
    .bss : {
        _bss_begin = .;
        *(.bss .bss.*) *(COMMON)
        . = ALIGN(2);
        _bss_end = .;
    }
    ASSERT(__stack_top == 0xc000 && __stack_top - __stack_floor == 3072, "Kernel stack")
    ASSERT(__stack_floor - __stack_guard == 128, "Kernel stack guard")
    ASSERT(__stack_guard - __stack_rescue == 256, "Emergency stack")
    ASSERT(_bss_end + 1024 <= __stack_rescue, "Resident reserve below 1 KiB")
}
