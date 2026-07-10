import pycdlib
import sys
import os

iso = pycdlib.PyCdlib()
iso.new(interchange_level=3, joliet=3, rock_ridge='1.09')

iso.add_file('build/kernel.elf', '/KERNEL.ELF;1', joliet_path='/kernel.elf', rr_name='kernel.elf')
iso.add_file('limine.conf', '/LIMINE.CONF;1', joliet_path='/limine.conf', rr_name='limine.conf')
iso.add_file('toolchain/limine/limine-binary/limine-bios.sys', '/LIMINE_BIOS.SYS;1', joliet_path='/limine-bios.sys', rr_name='limine-bios.sys')
iso.add_file('toolchain/limine/limine-binary/limine-bios-cd.bin', '/LIMINE_BIOS_CD.BIN;1', joliet_path='/limine-bios-cd.bin', rr_name='limine-bios-cd.bin')

iso.add_directory('/EFI', joliet_path='/EFI', rr_name='EFI')
iso.add_directory('/EFI/BOOT', joliet_path='/EFI/BOOT', rr_name='BOOT')
iso.add_file('toolchain/limine/limine-binary/BOOTX64.EFI', '/EFI/BOOT/BOOTX64.EFI;1', joliet_path='/EFI/BOOT/BOOTX64.EFI', rr_name='BOOTX64.EFI')

iso.add_eltorito('/LIMINE_BIOS_CD.BIN;1', boot_info_table=True, boot_load_size=4)

iso.write('build/phos0.2.iso')
iso.close()

print("Created build/phos0.2.iso successfully!")
