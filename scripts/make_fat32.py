import sys
import os
import pyfatfs.PyFatFS

def create_image(img_path, size_mb):
    size_bytes = size_mb * 1024 * 1024
    with open(img_path, "wb") as f:
        f.seek(size_bytes - 1)
        f.write(b"\0")
        
    fs = pyfatfs.PyFatFS.PyFatFS(filename=img_path, offset=0, size=size_bytes)
    # PyFatFS does not have a "format" function that initializes the FAT structures.
    # Wait, PyFatFS is for reading/writing existing FAT filesystems, not formatting!
