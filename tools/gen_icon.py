#!/usr/bin/env python3
"""生成 resources/app.ico: 青绿圆角方块 + 白色对勾 (多尺寸 16/24/32/48/64)。"""
import struct

def render(n):
    px = [(0, 0, 0, 0)] * (n * n)
    def set(x, y, c):
        if 0 <= x < n and 0 <= y < n: px[y * n + x] = c
    teal = (15, 118, 110, 255)
    white = (255, 255, 255, 255)
    r = max(2, n // 6)
    for y in range(n):
        for x in range(n):
            # 圆角判定
            ok = True
            if x < r and y < r and (x - r) ** 2 + (y - r) ** 2 > r * r: ok = False
            if x >= n - r and y < r and (x - (n - r - 1)) ** 2 + (y - r) ** 2 > r * r: ok = False
            if x < r and y >= n - r and (x - r) ** 2 + (y - (n - r - 1)) ** 2 > r * r: ok = False
            if x >= n - r and y >= n - r and (x - (n - r - 1)) ** 2 + (y - (n - r - 1)) ** 2 > r * r: ok = False
            if ok: set(x, y, teal)
    # 对勾 (归一化坐标)
    pts = [(0.24, 0.52), (0.30, 0.58), (0.38, 0.68), (0.48, 0.55), (0.58, 0.42), (0.72, 0.30)]
    w = max(1, n // 14)
    for i in range(len(pts) - 1):
        x0, y0 = pts[i]; x1, y1 = pts[i + 1]
        steps = n * 2
        for k in range(steps + 1):
            t = k / steps
            cx, cy = (x0 + (x1 - x0) * t) * n, (y0 + (y1 - y0) * t) * n
            for dy in range(-w, w + 1):
                for dx in range(-w, w + 1):
                    if dx * dx + dy * dy <= w * w:
                        set(int(cx) + dx, int(cy) + dy, white)
    return px

def bmp(n):
    px = render(n)
    xor = b''.join(bytes([b, g, r, a]) for (r, g, b, a) in px)
    andmask = b'\x00' * (((n * n + 31) // 32) * 4 * n)
    hdr = struct.pack('<IiiHHIIiiII', 40, n, n * 2, 1, 32, 0, len(xor) + len(andmask), 0, 0, 0, 0)
    # AND 掩码全 0 (32bpp alpha 生效)
    return hdr + xor + b'\x00' * (((n + 31) // 32 * 4) * n)

sizes = [16, 24, 32, 48, 64]
imgs = [(s, bmp(s)) for s in sizes]
icondir = struct.pack('<HHH', 0, 1, len(imgs))
offset = 6 + 16 * len(imgs)
for s, d in imgs:
    icondir += struct.pack('<BBBBHHII', s % 256, s % 256, 0, 0, 1, 32, len(d), offset)
    offset += len(d)
data = icondir + b''.join(d for _, d in imgs)
open('resources/app.ico', 'wb').write(data)
print('app.ico', len(data), 'bytes, sizes', sizes)
