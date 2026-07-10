/* user.ld — linker script for phOS user programs
 *
 * Programs are linked at 0x01000000 (16 MB) to avoid conflicting with the
 * kernel identity map (0–6 MB) and the kernel stack identity mappings.
 * The user virtual-address layout is:
 *   0x01000000+  ELF text/rodata/data/bss
 *   0x1FF0000 – 0x1FFFFFF  user stack (64 KB, RSP = 0x2000000)
 *   0x2100000+   heap (grows upward)
 */

ENTRY(_start)

SECTIONS {
    . = 0x01000000;

    .text   : { *(.text .text.*) }
    .rodata : { *(.rodata .rodata.*) }
    .data   : { *(.data .data.*) }
    .bss    : {
        *(.bss .bss.*)
        *(COMMON)
    }

    .init_array : {
        PROVIDE_HIDDEN(__init_array_start = .);
        KEEP(*(.init_array .init_array.*))
        PROVIDE_HIDDEN(__init_array_end = .);
    }

    .fini_array : {
        PROVIDE_HIDDEN(__fini_array_start = .);
        KEEP(*(.fini_array .fini_array.*))
        PROVIDE_HIDDEN(__fini_array_end = .);
    }
}
