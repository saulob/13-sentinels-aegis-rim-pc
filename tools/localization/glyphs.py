"""The game's texture fonts: which letters they draw, and the accented letters they lack, composed from their own.

Each font has 256 records of 8 bytes for U+0000 to U+00FF (atlas cell u16, width u8, offset s8, then first row and height of
the picture in bytes 5 and 6, both 0 in the Japanese and Asian editions) and an atlas of cells 46 wide, 44 in a row, in one or
more BC4 textures. A letter is drawn into a blank cell of a copy of the player's own atlas: the font's base letter with the mark
of another of its letters, or with a drawn mark where the font has no accented letters.
"""
import hashlib
import math
import struct
import sys
import unicodedata
from collections import namedtuple
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'scripts' / 'prompts'))
import ftex  # noqa: E402

PAGE_SIZE, RECORD_SIZE = 0x800, 8
BC4 = 38
CELL_WIDTH, COLUMNS, TEXTURE_SIDE = 46, 44, 2048
FONTS = (('font', 'other/font.ftx'), ('fontbt', 'other/fontbt.ftx'), ('fontdigi', 'other/fontdigi.ftx'))

# `punctuation` is the SHA-256 of the page of U+2000 to U+20FF (dashes, curved quotes, ellipsis), None for a font without text.
Font = namedtuple('Font', 'sha256 punctuation cell_height')
# The rows of cells below `free_row` hold no letter in any version of the atlases.
Edition = namedtuple('Edition', 'fonts punctuation_offset free_row')
WESTERN = Edition((
    Font('7946902f658f8bf611eac3022ead4037f004a76dc480eb95ebc09bd45bc8f956', 'feed0ef2428c853e9b88e2ff00b518c190231858d3d26e841249dff2ed1326b7', 56),
    Font('0851e5a1e076a8338ab605dd74bfbf1ca804c6e8bb9d4edc694e1cd936933e5e', '4734b5fdb4738dddeb2d49575f3abad938db52f665f40dff46d1dde4436593da', 56),
    Font('df9b14cddb65bf3ce7a3dbdf75545d5364e243f24c03e141c0d8b72ee4cc62db', None, 56)), 0x2000, 7)
JAPANESE = Edition((
    Font('d6ea1f3eaaaded352ab579925298d1152ca5f416187cab170bacb53907b52ec4', '785db3624fbb59833c588107f92a71780b5944ae086db0cae51f32a05e5958c9', 46),
    Font('406b80788031c676d4ee53705bee51814d2c73bdcbcf087b9df9f3f2b68903a0', '64e904ac66b05e9ab500e943ece5a5ae804a7bea86a18dc6d7aceecb0326a4fd', 54)), 0x1000, 81)
SIMPLIFIED = Edition((
    Font('9cd2dfe9c9ef46073a5059b6d7efaf07f527b71947c816a019f5be3f5771a51b', '107a91241213026b7db21ce376da32a3c923e6bce57d6421946d080cbb3b0f85', 46),
    Font('ba2764bf25f66590b46c4f273b0138d21fe2a8d16705157610552466030cf910', '107a91241213026b7db21ce376da32a3c923e6bce57d6421946d080cbb3b0f85', 54)), 0x1000, 63)
TRADITIONAL = Edition((
    Font('ed89ff9c1ce9bec983a73f40dcdb9ad79b9945e2f8ce5d994b0e6a522044a0de', 'fadce5d0776e6b5fd7d2c5cf8b8d213a74d2861418723ddb916b5e9c4bbbc17c', 46),
    Font('e5bd979b1596b6e2243b500555461c4b65fa2e9fd140f1009d295854ea1717ed', '158c60984de0fe8ed060909fc95eb8439083f45b099f572c3841f028f58f5b36', 46)), 0x1000, 63)
# {(build, language): (edition, address of each font's first page)}; no language: every one of the build. As kTables of
# launcher/mods/glyph_tables.cpp.
TABLES = {
    ('CUSA19610-1.00', None): (WESTERN, (0x6f6a50, 0x6fe250, 0x705a50)),
    ('CUSA19610-1.01', None): (WESTERN, (0x6f8dd0, 0x7005d0, 0x707dd0)),
    ('CUSA19610-1.02', None): (WESTERN, (0x6a703e, 0x6ae83e, 0x6b603e)),
    ('CUSA19620-1.00', None): (WESTERN, (0x6f6a50, 0x6fe250, 0x705a50)),
    ('CUSA19620-1.01', None): (WESTERN, (0x6f8dd0, 0x7005d0, 0x707dd0)),
    ('CUSA10602-1.00', None): (JAPANESE, (0x6a5bb0, 0x6d33b0)),
    ('CUSA10602-1.03', None): (JAPANESE, (0x7129d0, 0x7401d0)),
    ('CUSA10602-1.04', None): (JAPANESE, (0x6c0a8e, 0x6ee28e)),
    ('CUSA18093-1.00', 'tchinese'): (TRADITIONAL, (0x744480, 0x7b8c80)),
    ('CUSA18093-1.00', 'schinese'): (SIMPLIFIED, (0x711480, 0x785c80)),
}
# Letters whose mark can be taken, each with the letter it stands on: small ones, then capitals.
DONORS = {
    '\u0303': ('\u00f1n', '\u00d1N'),                                  # tilde
    '\u0302': ('\u00eae \u00e2a \u00f4o', '\u00c2A \u00caE \u00d4O'),  # circumflex
    '\u0301': ('\u00e9e \u00e1a \u00f3o', '\u00c9E \u00c1A \u00d3O'),  # acute
    '\u0300': ('\u00e8e \u00e0a', '\u00c8E \u00c0A'),                  # grave
}


class GlyphError(ValueError):
    pass


def tables(build, language):
    """(edition, addresses) of the fonts a build draws a language with."""
    found = TABLES.get((build, language)) or TABLES.get((build, None))
    if not found:
        raise GlyphError('the letter tables of %s in %s are not known' % (build, language))
    return found


def _pages(boot_image, addresses, hashes):
    data = Path(boot_image).read_bytes()
    if data[:8] != b'TSRBOOT1':
        raise GlyphError('%s is not a boot image' % boot_image)
    base = len(data) - struct.unpack_from('<Q', data, 8)[0]
    pages = [data[base + at:base + at + PAGE_SIZE] for at in addresses]
    for (name, _), page, sha256 in zip(FONTS, pages, hashes):
        if hashlib.sha256(page).hexdigest() != sha256:
            raise GlyphError("the boot image's %s letters are not the game's own" % name)
    return pages


def read_pages(boot_image, build, language='english'):
    """The first page of each font the build has, from a boot image (boot.bin); refused when not the game's own."""
    edition, addresses = tables(build, language)
    return _pages(boot_image, addresses, [font.sha256 for font in edition.fonts])


LENT_DASHES = {'\u2013': '-', '\u2014': '\u2015'}  # what the port draws a dash as, where the fonts lack it


def punctuation(boot_image, build, language='english', lent=False):
    """{character: how far it moves the next one} of U+2000 to U+20FF, as far as both text fonts draw them; with `lent`, also
    the dashes that only the port's own translation can use."""
    edition, addresses = tables(build, language)
    hashes = [font.punctuation for font in edition.fonts if font.punctuation]
    pages = _pages(boot_image, [at + edition.punctuation_offset for at in addresses[:len(hashes)]], hashes)
    found = _in_every(pages)
    if lent:
        letters = [widths(page) for page in read_pages(boot_image, build, language)[:len(pages)]]
        for dash, other in LENT_DASHES.items():
            held = [page[other] for page in letters if other in page] if other < '\u0100' else [found[other]] if other in found else []
            if dash not in found and held:
                found[dash] = max(held)
    return found


def _in_every(pages):
    return {chr(0x2000 + code): max(page[code * RECORD_SIZE + 2] for page in pages) for code in range(256)
            if all(struct.unpack_from('<H', page, code * RECORD_SIZE)[0] for page in pages)}


def record(page, letter):
    """(cell, width, offset, first row, height), or None when the font does not have the letter."""
    code = ord(letter)
    if code > 0xFF:
        return None
    cell, width, offset, _, top, height, _ = struct.unpack_from('<HBbBBBB', page, code * RECORD_SIZE)
    return (cell, width, offset, top, height) if cell else None


def has(page, letter):
    return letter == ' ' or record(page, letter) is not None


def widths(page):
    """{letter: how far it moves the next one}."""
    return {chr(code): page[code * RECORD_SIZE + 2] for code in range(0x20, 0x100) if has(page, chr(code))}


def _palette(low, high):
    if low > high:
        return [low, high] + [((7 - i) * low + i * high) // 7 for i in range(1, 7)]
    return [low, high] + [((5 - i) * low + i * high) // 5 for i in range(1, 5)] + [0, 255]


def _encode(pixels):
    high, low = max(pixels), min(pixels)
    if high == low:
        return bytes((high, low)) + bytes(6)
    palette = _palette(high, low)
    bits = 0
    for index, value in enumerate(pixels):
        bits |= min(range(8), key=lambda i: abs(palette[i] - value)) << (3 * index)
    return bytes((high, low)) + bits.to_bytes(6, 'little')


class Atlas:
    """A font's textures, read and written by cell."""

    def __init__(self, blob, cell_height=56):
        self.blob, self.cell_height = bytearray(blob), cell_height
        self.textures = ftex.textures(blob)
        self.cells = COLUMNS * (TEXTURE_SIDE // cell_height)  # in each texture
        if not self.textures or any(t['dfmt'] != BC4 or t['width'] != TEXTURE_SIDE for t in self.textures):
            raise GlyphError('not an atlas of the kind this tool knows')

    def _place(self, cell):
        """(texture, x, y) of a cell's corner."""
        index, cell = divmod(cell, self.cells)
        if index >= len(self.textures):
            raise GlyphError('the atlas has no room for more letters')
        return self.textures[index], cell % COLUMNS * CELL_WIDTH, cell // COLUMNS * self.cell_height

    @staticmethod
    def _block(texture, bx, by):
        return texture['data'] + ftex.tiled_offset(bx, by, texture['pitch'] // 4, 8)

    def _area(self, x, y):
        return range(x // 4, (x + CELL_WIDTH + 3) // 4), range(y // 4, (y + self.cell_height + 3) // 4)

    def _read_blocks(self, texture, columns, rows):
        pixels = {}
        for by in rows:
            for bx in columns:
                at = self._block(texture, bx, by)
                palette = _palette(self.blob[at], self.blob[at + 1])
                bits = int.from_bytes(self.blob[at + 2:at + 8], 'little')
                for index in range(16):
                    value = palette[bits >> (3 * index) & 7]
                    if value:
                        pixels[bx * 4 + index % 4, by * 4 + index // 4] = value
        return pixels

    def read(self, cell):
        """{(x, y): value} of the pixels that are not blank, from the cell's corner."""
        texture, x, y = self._place(cell)
        pixels = self._read_blocks(texture, *self._area(x, y))
        return {(px - x, py - y): value for (px, py), value in pixels.items() if x <= px < x + CELL_WIDTH and y <= py < y + self.cell_height}

    def blocks(self, cell):
        """Where in the file the blocks of a cell are."""
        texture, x, y = self._place(cell)
        columns, rows = self._area(x, y)
        return [self._block(texture, bx, by) for by in rows for bx in columns]

    def is_blank(self, cell):
        texture, x, y = self._place(cell)
        return y + self.cell_height <= texture['height'] and not self._read_blocks(texture, *self._area(x, y))

    def write(self, cell, pixels):
        """Draws into a blank cell, whose blocks no other letter shares."""
        texture, x, y = self._place(cell)
        columns, rows = self._area(x, y)
        for by in rows:
            for bx in columns:
                block = [pixels.get((bx * 4 + i % 4 - x, by * 4 + i // 4 - y), 0) for i in range(16)]
                at = self._block(texture, bx, by)
                self.blob[at:at + 8] = _encode(block)


def _rows(pixels):
    return min(y for _, y in pixels), max(y for _, y in pixels)


def _middle(pixels):
    return (min(x for x, _ in pixels) + max(x for x, _ in pixels)) / 2


def _mark(atlas, page, mark, capital):
    """(pixels of the mark, its middle from its letter's, first row of the record) from the first letter that has it."""
    for pair in DONORS[mark][capital].split():
        marked, plain = record(page, pair[0]), record(page, pair[1])
        if not marked or not plain:
            continue
        letter, whole = atlas.read(plain[0]), atlas.read(marked[0])
        top = _rows(letter)[0]
        pixels = {at: value for at, value in whole.items() if at[1] < top - 1}
        if pixels and _rows(pixels)[1] < top - 1:
            return pixels, _middle(pixels) - _middle(letter), marked[3]
    return None


def _arc(x, y, rx, ry, first, last):
    """Points of an ellipse, the angles in eighths of a turn from the right, clockwise."""
    return [(x + rx * math.cos(a * math.pi / 8), y + ry * math.sin(a * math.pi / 8)) for a in range(first * 2, last * 2 + 1)]


# Marks for fonts without accented letters: (width, height, strokes) in units of the mark's size, 1 being its height.
STROKES = {
    '\u0300': (0.9, 0.9, [[(0, 0), (0.9, 0.9)]]),
    '\u0301': (0.9, 0.9, [[(0, 0.9), (0.9, 0)]]),
    '\u0302': (1.6, 0.9, [[(0, 0.9), (0.8, 0), (1.6, 0.9)]]),
    '\u0303': (1.9, 0.6, [[(0, 0.6)] + _arc(0.5, 0.5, 0.45, 0.4, 4, 7) + [(1.4, 0.55), (1.9, 0)]]),
    '\u0308': (1.4, 0.2, [[(0, 0.1), (0, 0.1)], [(1.4, 0.1), (1.4, 0.1)]]),
    '\u030a': (1.0, 1.0, [_arc(0.5, 0.5, 0.5, 0.5, 0, 8)]),
    '\u0327': (0.7, 1.0, [[(0.4, 0)] + _arc(0.3, 0.65, 0.4, 0.3, 6, 10)]),
}


def _distance(px, py, a, b):
    dx, dy = b[0] - a[0], b[1] - a[1]
    along = max(0, min(1, ((px - a[0]) * dx + (py - a[1]) * dy) / (dx * dx + dy * dy or 1)))
    return math.hypot(px - a[0] - along * dx, py - a[1] - along * dy)


def _draw(mark, size, weight):
    """(pixels, width, height) of a mark."""
    width, height, strokes = STROKES[mark]
    lines = [((a[0] * size + weight / 2, a[1] * size + weight / 2), (b[0] * size + weight / 2, b[1] * size + weight / 2))
             for stroke in strokes for a, b in zip(stroke, stroke[1:])]
    columns, rows = math.ceil(width * size + weight), math.ceil(height * size + weight)
    pixels = {}
    for y in range(rows):
        for x in range(columns):
            cover = weight / 2 + 0.5 - min(_distance(x + 0.5, y + 0.5, a, b) for a, b in lines)
            if cover > 0:
                pixels[x, y] = round(255 * min(cover, 1))
    return pixels, columns, rows


def _squeeze(pixels, top, bottom):
    """The picture between two rows, both included."""
    first, last = _rows(pixels)
    scale = (last - first + 1) / (bottom - top + 1)
    out = {}
    for x in {x for x, _ in pixels}:
        for y in range(top, bottom + 1):
            start, end = first + (y - top) * scale, first + (y - top + 1) * scale
            value = sum(pixels.get((x, row), 0) * (min(end, row + 1) - max(start, row)) for row in range(int(start), math.ceil(end)))
            if round(value / scale):
                out[x, y] = round(value / scale)
    return out


def _dotless(pixels):
    """The letter without what floats over it: the dot of i and j."""
    first, last = _rows(pixels)
    filled = {y for _, y in pixels}
    gap = next((y for y in range(first, last) if y not in filled), None)
    return pixels if gap is None else {at: value for at, value in pixels.items() if at[1] > gap}


def _with_drawn_mark(atlas, page, letter, base, mark):
    """(the letter with a mark, how many rows lower the game has to draw it because it moved in its cell to make room)."""
    body = atlas.read(base[0])
    capital = atlas.read(record(page, 'H')[0])
    first, last = _rows(capital)
    size = (last - first + 1) * 0.17
    stem = sum(value for (_, y), value in capital.items() if y == first + 4) / 255 / 2
    pixels, width, height = _draw(mark, size, max(2.0, min(stem * 0.8, size * 0.7)))
    if mark == '\u0327':
        top, bottom = _rows(body)
        room = atlas.cell_height - 1 - height
        moved = max(0, min(bottom - room, top - 1))
        body = {(x, y - moved): value for (x, y), value in body.items()}
        low = min(bottom - moved, room + height // 2)  # the mark may start over the letter
        body = _squeeze(body, top - moved, low) if low < bottom - moved else body
        down = min(low, room)
    else:
        if letter[0] in 'ij':
            body = _dotless(body)
        top, bottom = _rows(body)
        start = max(top, height + 2)
        moved = -max(0, min(start - top, atlas.cell_height - 2 - bottom))
        body = {(x, y - moved): value for (x, y), value in body.items()}
        body = _squeeze(body, start, bottom - moved) if start > top - moved else body
        down = start - 1 - height
    shift = max(0, min(CELL_WIDTH - width, round(_middle(body) + 0.5 - width / 2)))
    drawn = dict(body)
    for (x, y), value in pixels.items():
        drawn[x + shift, y + down] = max(value, drawn.get((x + shift, y + down), 0))
    return drawn, moved


def _with_own_mark(atlas, base, mark):
    body = atlas.read(base[0])
    pixels, middle, _ = mark
    shift = round(_middle(body) + middle - _middle(pixels))
    drawn = dict(body)
    for (x, y), value in pixels.items():
        if 0 <= x + shift < CELL_WIDTH:
            drawn[x + shift, y] = max(value, drawn.get((x + shift, y), 0))
    return drawn


# The letter each ordinal is a small raised copy of, and the copy's share of the letter's size.
ORDINALS, ORDINAL_SCALE = {'\u00aa': 'a', '\u00ba': 'o'}, 0.6


def _ordinal(atlas, page, base):
    """The letter made smaller, its top where the capital H has its own."""
    turned = {(y, x): value for (x, y), value in atlas.read(base[0]).items()}
    left, right = _rows(turned)
    turned = _squeeze(turned, left, left + max(1, round((right - left + 1) * ORDINAL_SCALE)) - 1)
    body = {(y, x): value for (x, y), value in turned.items()}
    first, last = _rows(body)
    top = _rows(atlas.read(record(page, 'H')[0]))[0]
    return _squeeze(body, top, top + max(1, round((last - first + 1) * ORDINAL_SCALE)) - 1)


def lowered(page, letter):
    """How many rows below the place of its cell the game draws a letter; letters with a tail sit higher in the cell."""
    return struct.unpack_from('<b', page, ord(letter) * RECORD_SIZE + 4)[0]


def compose(blob, page, letters, cell_height=56, free_row=WESTERN.free_row):
    """(the texture with the letters the font lacks, {letter: its new record}). Letters it has are left alone."""
    atlas, records = Atlas(blob, cell_height), {}
    cell = free_row * COLUMNS
    for letter in sorted(set(letters)):
        if has(page, letter):
            continue
        parts = ORDINALS.get(letter) or unicodedata.normalize('NFD', letter)
        if letter not in ORDINALS and (len(parts) != 2 or parts[1] not in STROKES or ord(letter) > 0xFF):
            raise GlyphError('%s cannot be composed' % letter)
        base = record(page, parts[0])
        if not base:
            raise GlyphError('%s cannot be composed: the font lacks its parts' % letter)
        (_, width, offset, first, height), moved = base, 0
        mark = _mark(atlas, page, parts[1], parts[0].isupper()) if parts[1:] in DONORS else None
        if letter in ORDINALS:
            drawn, width = _ordinal(atlas, page, base), max(1, round(width * ORDINAL_SCALE))
            top, bottom = _rows(drawn)[0], _rows(drawn)[1] + 1
        elif mark:
            drawn, top, bottom = _with_own_mark(atlas, base, mark), mark[2], first + height
        else:
            drawn, moved = _with_drawn_mark(atlas, page, parts[0], base, parts[1])
            top, bottom = _rows(drawn)[0] + moved, _rows(drawn)[1] + 1 + moved
        while not atlas.is_blank(cell):
            cell += 1
        atlas.write(cell, drawn)
        own = page[ord(parts[0]) * RECORD_SIZE:][:RECORD_SIZE]
        rows = (max(0, top), bottom - max(0, top)) if height else (0, 0)
        records[letter] = struct.pack('<HBbbBBB', cell, width, offset, lowered(page, parts[0]) + moved, *rows, own[7])
        cell += 2  # neighbours share blocks
    return bytes(atlas.blob), records


def apply_records(page, records):
    out = bytearray(page)
    for letter, data in records.items():
        out[ord(letter) * RECORD_SIZE:(ord(letter) + 1) * RECORD_SIZE] = data
    return bytes(out)
