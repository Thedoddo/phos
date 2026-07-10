import os
import struct

def generate_initrd(src_dir, out_bin):
    bytes_data = bytearray()
    fc = 0
    
    if os.path.exists(src_dir):
        base_len = len(os.path.abspath(src_dir))
        for root, dirs, files in os.walk(src_dir):
            for d in dirs:
                path = os.path.join(root, d)
                rel = os.path.abspath(path)[base_len + 1:].replace('\\', '/')
                if len(rel) > 63:
                    raise Exception(f"initrd: path too long: {rel}")
                
                name_pad = rel.encode('ascii').ljust(64, b'\0')
                bytes_data.extend(name_pad)
                bytes_data.append(1) # type = dir
                bytes_data.extend(b'\0\0\0')
                bytes_data.extend(struct.pack('<I', 0)) # size = 0
            
            for f in files:
                path = os.path.join(root, f)
                rel = os.path.abspath(path)[base_len + 1:].replace('\\', '/')
                if len(rel) > 63:
                    raise Exception(f"initrd: path too long: {rel}")
                
                with open(path, 'rb') as file:
                    data = file.read()
                
                name_pad = rel.encode('ascii').ljust(64, b'\0')
                bytes_data.extend(name_pad)
                bytes_data.append(0) # type = file
                bytes_data.extend(b'\0\0\0')
                bytes_data.extend(struct.pack('<I', len(data)))
                bytes_data.extend(data)
                fc += 1

    # Sentinel: 72 zero bytes
    bytes_data.extend(b'\0' * 72)

    with open(out_bin, 'wb') as out:
        out.write(bytes_data)

    print(f"initrd: {fc} file(s), {len(bytes_data)} bytes")

generate_initrd('initrd', 'build/initrd.bin')
