"""PNG pictures of grey values, with the standard library alone."""
import struct
import zlib


def _chunk(kind, data):
    return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))


def grey(width, height, pixels):
    """{(x, y): 0 to 255} on black."""
    rows = [bytearray(width + 1) for _ in range(height)]
    for (x, y), value in pixels.items():
        if 0 <= x < width and 0 <= y < height:
            rows[y][x + 1] = max(rows[y][x + 1], value)
    return (b'\x89PNG\r\n\x1a\n' + _chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 0, 0, 0, 0)) +
            _chunk(b'IDAT', zlib.compress(b''.join(map(bytes, rows)), 6)) + _chunk(b'IEND', b''))
