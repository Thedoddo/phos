import os
import struct

def compress_frames(input_dir, output_file):
    files = sorted([f for f in os.listdir(input_dir) if f.endswith('.txt')])
    if not files:
        print("No files found!")
        return
        
    width = 100
    height = 75
    fps = 30
    num_frames = len(files)
    
    with open(output_file, 'wb') as out:
        # Header: 'BA' (2 bytes), width (2 bytes LE), height (2 bytes LE), fps (2 bytes LE), num_frames (2 bytes LE)
        out.write(b'BA')
        out.write(struct.pack('<HHHH', width, height, fps, num_frames))
        
        for f in files:
            with open(os.path.join(input_dir, f), 'r') as file:
                lines = file.read().splitlines()
            
            # Combine all characters in the frame
            frame_data = "".join(lines)
            
            # Simple RLE: count (1 byte), char (1 byte)
            # count max is 255.
            i = 0
            while i < len(frame_data):
                char = frame_data[i]
                count = 1
                while i + count < len(frame_data) and frame_data[i + count] == char and count < 255:
                    count += 1
                out.write(struct.pack('<Bc', count, char.encode('ascii')))
                i += count
                
    print(f"Compressed {num_frames} frames into {output_file}")

compress_frames('badapple_frames/ASCIIframes', 'initrd/badapple.bin')
