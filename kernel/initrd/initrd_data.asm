global _initrd_data
global _initrd_size

section .data
_initrd_data:
    incbin "build/initrd.bin"
_initrd_data_end:

_initrd_size:
    dd _initrd_data_end - _initrd_data
