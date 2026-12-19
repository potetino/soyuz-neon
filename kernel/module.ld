OUTPUT_FORMAT("a.out-pdp11")
ENTRY(_module_start)
SECTIONS
{
    .text 0xc000 : {
        *module_entry.o(.text)
        *(.text .text.*)
        *(.rodata .rodata.*)
        . = ALIGN(2);
    }
    .data : { *(.data .data.*) . = ALIGN(2); }
    .bss : {
        *(.bss .bss.*) *(COMMON)
        . = ALIGN(2);
        _module_end = .;
    }
    ASSERT(_module_start == 0xc000 && _module_end <= 0xdff0, "Kernel module exceeds UR6 slot")
}
