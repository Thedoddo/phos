ENTRY(_start)

SECTIONS
{
    . = 0xffffffff80100000;

    .text ALIGN(0x1000) : {
        KEEP(*(.requests))
        *(.text)
    }

    .rodata ALIGN(0x1000) : {
        *(.rodata)
    }

    /* Built-in driver registry — populated by DECLARE_DRIVER() macro */
    .drivers ALIGN(8) : {
        __drivers_start = .;
        KEEP(*(.drivers))
        __drivers_end = .;
    }

    /* C++ static constructors / destructors */
    .init_array ALIGN(8) : {
        __init_array_start = .;
        KEEP(*(SORT(.init_array.*)))
        KEEP(*(.init_array))
        __init_array_end = .;
    }
    .fini_array ALIGN(8) : {
        __fini_array_start = .;
        KEEP(*(SORT(.fini_array.*)))
        KEEP(*(.fini_array))
        __fini_array_end = .;
    }

    .data ALIGN(0x1000) : {
        *(.data)
    }

    .bss ALIGN(0x1000) : {
        _bss_start = .;
        *(COMMON)
        *(.bss)
        _bss_end = .;
    }

    _kernel_end = .;
}
