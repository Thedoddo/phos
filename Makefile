AS      := nasm
CC      := x86_64-elf-gcc
CXX     := x86_64-elf-g++
LD      := x86_64-elf-ld
OBJCOPY := x86_64-elf-objcopy

CFLAGS  := -std=c11 -ffreestanding -O2 -Wall -Wextra \
           -mno-red-zone -mno-mmx -mno-sse -mno-sse2 \
           -isystem $(shell $(CC) --print-file-name=include) \
           -Ikernel/include -Ikernel \
           -DLODEPNG_NO_COMPILE_DISK -DLODEPNG_NO_COMPILE_ALLOCATORS
CXXFLAGS := -std=c++17 -ffreestanding -O2 -Wall -Wextra -fno-exceptions -fno-rtti \
            -mno-red-zone -mno-mmx -mno-sse -mno-sse2 \
            -isystem $(shell $(CC) --print-file-name=include) \
            -Ikernel/include -Ikernel
LDFLAGS := -T link.ld -nostdlib

KSRCS   := $(shell find kernel -name '*.c')
KCPPS    = $(shell find kernel -name '*.cpp')
KASMS   := $(shell find kernel -name '*.asm')
KAOBJS  := $(KASMS:.asm=.asm.o)
KOBJS   := $(KSRCS:.c=.o) $(KCPPS:.cpp=.o) $(KAOBJS)

.PHONY: all clean run debug

all: os.img

bootloader/stage1.bin: bootloader/stage1.asm
	$(AS) -f bin -o $@ $<

bootloader/stage2.bin: bootloader/stage2.asm
	$(AS) -f bin -o $@ $<

%.o: %.c
	$(CC) $(CFLAGS) -c -o $@ $<

%.o: %.cpp
	$(CXX) $(CXXFLAGS) -c -o $@ $<

%.asm.o: %.asm
	$(AS) -f elf64 -o $@ $<

kernel.elf: $(KOBJS)
	$(LD) $(LDFLAGS) -o $@ $^

kernel.bin: kernel.elf
	$(OBJCOPY) -O binary $< $@

os.img: bootloader/stage1.bin bootloader/stage2.bin kernel.bin
	dd if=/dev/zero              of=$@ bs=512 count=4096 2>/dev/null
	dd if=bootloader/stage1.bin  of=$@ bs=512 conv=notrunc 2>/dev/null
	dd if=bootloader/stage2.bin  of=$@ bs=512 seek=1  conv=notrunc 2>/dev/null
	dd if=kernel.bin              of=$@ bs=512 seek=17 conv=notrunc 2>/dev/null

run: os.img
	qemu-system-x86_64 \
		-drive format=raw,file=os.img \
		-serial stdio \
		-m 256M \
		-no-reboot -no-shutdown

debug: os.img
	qemu-system-x86_64 \
		-drive format=raw,file=os.img \
		-serial stdio \
		-m 256M \
		-no-reboot -no-shutdown \
		-s -S

clean:
	find kernel -name '*.o' -delete
	find kernel -name '*.asm.o' -delete
	rm -f bootloader/stage1.bin bootloader/stage2.bin
	rm -f kernel.elf kernel.bin os.img
