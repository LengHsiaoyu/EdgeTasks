#!/usr/bin/env python3
"""把 PE 子系统从 Console(3) 改写为 Windows GUI(2)。

zig cc 驱动不透传 -subsystem 链接参数, 链接完成后直接改可选头字段。
"""
import struct, sys

path = sys.argv[1]
with open(path, 'r+b') as f:
    f.seek(0x3C)
    pe = struct.unpack('<I', f.read(4))[0]
    f.seek(pe + 4 + 20 + 68)  # PE sig + file header + subsystem offset
    sub = struct.unpack('<H', f.read(2))[0]
    if sub != 2:
        f.seek(pe + 4 + 20 + 68)
        f.write(struct.pack('<H', 2))
        print(f'{path}: subsystem {sub} -> 2 (GUI)')
    else:
        print(f'{path}: already GUI')
