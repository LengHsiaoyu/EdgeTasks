#!/usr/bin/env python3
"""生成 resources/app.ico：黑色圆角底、白色对勾，16–256 像素。"""
import struct
import zlib
from pathlib import Path

SIZES = (16, 24, 32, 48, 64, 128, 256)
SAMPLES = 8
CHECK = ((0.24, 0.50), (0.42, 0.68), (0.76, 0.32))


def segment_distance_sq(x, y, a, b):
    dx, dy = b[0] - a[0], b[1] - a[1]
    t = max(0., min(1., ((x - a[0]) * dx + (y - a[1]) * dy) / (dx * dx + dy * dy)))
    return (x - a[0] - t * dx) ** 2 + (y - a[1] - t * dy) ** 2


def dib(n):
    # ICO DIBs store BGRA rows bottom-up, followed by a DWORD-aligned 1bpp AND mask.
    xor, mask = bytearray(), bytearray()
    radius, margin, stroke = 0.22, 0.025, 0.069
    corner = 0.5 - margin - radius
    segments = tuple(zip(CHECK, CHECK[1:]))
    samples = SAMPLES if n <= 64 else 4
    for y in range(n - 1, -1, -1):
        row_mask = bytearray((n + 31) // 32 * 4)
        for x in range(n):
            covered = white = 0
            for sy in range(samples):
                yy = (y + (sy + 0.5) / samples) / n
                for sx in range(samples):
                    xx = (x + (sx + 0.5) / samples) / n
                    dx = max(0., abs(xx - 0.5) - corner)
                    dy = max(0., abs(yy - 0.5) - corner)
                    if dx * dx + dy * dy <= radius * radius:
                        covered += 1
                        white += any(segment_distance_sq(xx, yy, a, b) <= stroke * stroke
                                     for a, b in segments)
            alpha = round(255 * covered / (samples * samples))
            gray = round(255 * white / covered) if covered else 0
            xor.extend((gray, gray, gray, alpha))
            if not covered:
                row_mask[x // 8] |= 0x80 >> (x % 8)
        mask.extend(row_mask)
    header = struct.pack('<IiiHHIIiiII', 40, n, 2 * n, 1, 32, 0, len(xor), 0, 0, 0, 0)
    return header + xor + mask


def png_from_monochrome_dib(n, data):
    # Gray channels are equal, so BGRA bytes can be used as RGBA. PNG rows are top-down.
    stride = n * 4
    rows = b''.join(b'\x00' + data[40 + i * stride:40 + (i + 1) * stride]
                    for i in range(n - 1, -1, -1))

    def chunk(tag, payload):
        return (struct.pack('>I', len(payload)) + tag + payload
                + struct.pack('>I', zlib.crc32(tag + payload)))

    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', n, n, 8, 6, 0, 0, 0))
            + chunk(b'IDAT', zlib.compress(rows, 9)) + chunk(b'IEND', b''))


def main():
    images = [dib(size) if size <= 64 else png_from_monochrome_dib(size, dib(size)) for size in SIZES]
    directory = bytearray(struct.pack('<HHH', 0, 1, len(images)))
    offset = 6 + 16 * len(images)
    for size, image in zip(SIZES, images):
        # In the ICO directory, dimension byte 0 means 256 pixels.
        directory.extend(struct.pack('<BBBBHHII', size % 256, size % 256, 0, 0, 1, 32, len(image), offset))
        offset += len(image)
    path = Path(__file__).resolve().parents[1] / 'resources' / 'app.ico'
    path.write_bytes(directory + b''.join(images))
    print('app.ico', offset, 'bytes, sizes', SIZES)


if __name__ == '__main__':
    main()
