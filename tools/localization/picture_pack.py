"""The pictures of a translation as the port reads them (launcher/localization/picture_pack.h): for one texture file of the
game, the 16-byte blocks that were redrawn for each of its versions, once with the controller icons of the game and once
with Xbox ones where the picture has any. Blocks that several versions share are stored once.

    TSRPIC01, plain size (u32), CRC32 of the plain bytes (u32), then the plain bytes compressed with zlib:
    path (u16 length, UTF-8), blocks in the pool (u32), targets (u16), the pool,
    and per target: icons (u8), size, CRC32 before, CRC32 after, runs, bytes of the runs (u32 each), and the runs:
    LEB128 numbers: bytes since the end of the run before, blocks, and the first pool index less the one expected (zigzag)
"""
import struct
import zlib

MAGIC = b'TSRPIC01'
OWN_ICONS, XBOX_ICONS = 0, 1
BLOCK = 16


class PackError(ValueError):
    pass


def _number(out, value):
    while value > 127:
        out.append(value & 127 | 128)
        value >>= 7
    out.append(value)


def target(icons, old, new):
    """What `new` changes of `old`, the game's file, with these controller icons."""
    if len(old) != len(new):
        raise PackError('the redrawn file has another size')
    blocks, page = [], BLOCK * 256
    for at in range(0, len(old), page):
        if old[at:at + page] != new[at:at + page]:
            blocks += [(o, new[o:o + BLOCK]) for o in range(at, min(at + page, len(old)), BLOCK) if new[o:o + BLOCK] != old[o:o + BLOCK]]
    if not blocks:
        raise PackError('the redrawn file is the same')
    if len(blocks[-1][1]) != BLOCK:
        raise PackError('the end of the file is no block of a picture')
    return {'icons': icons, 'size': len(old), 'before': zlib.crc32(old), 'after': zlib.crc32(new), 'blocks': blocks}


def write(path, targets):
    """The bytes of a pack with these targets, as `target` makes them and `read` gives them."""
    pool, index, written = [], {}, bytearray()
    for one in targets:
        runs = []
        for offset, block in one['blocks']:
            found = index.setdefault(block, len(pool))
            if found == len(pool):
                pool.append(block)
            if runs and runs[-1][0] + runs[-1][1] * BLOCK == offset and runs[-1][2] + runs[-1][1] == found:
                runs[-1][1] += 1
            else:
                runs.append([offset, 1, found])
        coded, end, expected = bytearray(), 0, 0
        for offset, count, first in runs:
            step = first - expected
            for value in (offset - end, count, step * 2 if step >= 0 else -step * 2 - 1):
                _number(coded, value)
            end, expected = offset + count * BLOCK, first + count
        written += struct.pack('<B5I', one['icons'], one['size'], one['before'], one['after'], len(runs), len(coded)) + coded
    name = path.lower().encode()
    plain = struct.pack('<H', len(name)) + name + struct.pack('<IH', len(pool), len(targets)) + b''.join(pool) + bytes(written)
    return MAGIC + struct.pack('<II', len(plain), zlib.crc32(plain)) + zlib.compress(plain, 9)


def read(data):
    """(path, [{icons, size, before, after, blocks: [(offset, 16 bytes)]}])."""
    if data[:8] != MAGIC or len(data) < 16:
        raise PackError('not a picture pack')
    size, crc = struct.unpack_from('<II', data, 8)
    try:
        plain = zlib.decompress(data[16:])
    except zlib.error as problem:
        raise PackError('the picture pack is damaged') from problem
    if len(plain) != size or zlib.crc32(plain) != crc:
        raise PackError('the picture pack is damaged')
    length = struct.unpack_from('<H', plain)[0]
    path, at = plain[2:2 + length].decode(), 2 + length
    count, targets = struct.unpack_from('<IH', plain, at)
    at += 6
    pool = [plain[at + i * BLOCK:at + i * BLOCK + BLOCK] for i in range(count)]
    at += count * BLOCK
    out = []
    for _ in range(targets):
        icons, whole, before, after, runs, coded = struct.unpack_from('<B5I', plain, at)
        at += 21
        numbers, value, shift = [], 0, 0
        for byte in plain[at:at + coded]:
            value |= (byte & 127) << shift
            shift += 7
            if byte < 128:
                numbers.append(value)
                value = shift = 0
        at += coded
        if len(numbers) != runs * 3:
            raise PackError('the picture pack is damaged')
        blocks, end, expected = [], 0, 0
        for i in range(runs):
            gap, number, step = numbers[3 * i:3 * i + 3]
            first = expected + (step >> 1 if step % 2 == 0 else -(step + 1 >> 1))
            blocks += [(end + gap + k * BLOCK, pool[first + k]) for k in range(number)]
            end, expected = end + gap + number * BLOCK, first + number
        out.append({'icons': icons, 'size': whole, 'before': before, 'after': after, 'blocks': blocks})
    if at != len(plain):
        raise PackError('the picture pack is damaged')
    return path, out


def apply(one, old):
    """The redrawn file made from the game's."""
    if len(old) != one['size'] or zlib.crc32(old) != one['before']:
        raise PackError('made for another picture')
    new = bytearray(old)
    for offset, block in one['blocks']:
        new[offset:offset + BLOCK] = block
    if zlib.crc32(new) != one['after']:
        raise PackError('the result is not the one it was made to give')
    return bytes(new)
