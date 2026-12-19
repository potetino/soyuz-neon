OUTPUT_FORMAT("a.out-pdp11")
ENTRY(_app_main)
SECTIONS
{
    .text 0xc018 : {
        *(.text .text.*)
        *(.rodata .rodata.*)
        . = ALIGN(2);
        _text_end = .;
    }
    .data : {
        *(.data .data.*)
        . = ALIGN(2);
        _data_end = .;
    }
    .bss : {
        *(.bss .bss.*) *(COMMON)
        . = ALIGN(2);
        _image_end = .;
    }
}
