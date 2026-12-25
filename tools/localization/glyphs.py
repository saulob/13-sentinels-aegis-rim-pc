"""The game's texture fonts: which letters they draw, and the accented letters they lack, composed from their own.

Each font has 256 records of 8 bytes for U+0000 to U+00FF (atlas cell u16, width u8, offset s8, then first row and height of
the picture in bytes 5 and 6) and an atlas of 46 x 56 cells, 44 in a row, as one BC4 texture. A letter is drawn into a blank
cell of a copy of the player's own atlas: the font's base letter with the mark of another of its letters.
"""
import hashlib
import struct
import sys
import unicodedata
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'scripts' / 'prompts'))
import ftex  # noqa: E402

PAGE_SIZE, RECORD_SIZE = 0x800, 8
BC4 = 38
CELL_WIDTH, CELL_HEIGHT, COLUMNS = 46, 56, 44
FIRST_FREE_ROW = 7  # the rows below hold no letter in any version of the atlases
# As kFonts and kPages of launcher/mods/glyph_tables.cpp.
FONTS = (
    ('font', 'other/font.ftx', '7946902f658f8bf611eac3022ead4037f004a76dc480eb95ebc09bd45bc8f956'),
    ('fontbt', 'other/fontbt.ftx', '0851e5a1e076a8338ab605dd74bfbf1ca804c6e8bb9d4edc694e1cd936933e5e'),
    ('fontdigi', 'other/fontdigi.ftx', 'df9b14cddb65bf3ce7a3dbdf75545d5364e243f24c03e141c0d8b72ee4cc62db'),
)
PAGES = {'CUSA19610-1.00': 0x6f6a50, 'CUSA19610-1.01': 0x6f8dd0, 'CUSA19610-1.02': 0x6a703e,
         'CUSA19620-1.00': 0x6f6a50, 'CUSA19620-1.01': 0x6f8dd0}
PAGE_STRIDE = 0x7800
# U+2000 to U+20FF of the two fonts that draw text (dashes, curved quotes, ellipsis), four pages after the first.
PUNCTUATION_OFFSET = 4 * PAGE_SIZE
PUNCTUATION = ('feed0ef2428c853e9b88e2ff00b518c190231858d3d26e841249dff2ed1326b7',
               '4734b5fdb4738dddeb2d49575f3abad938db52f665f40dff46d1dde4436593da')
# Letters whose mark can be taken, each with the letter it stands on: small ones, then capitals.
DONORS = {
    '\u0303': ('\u00f1n', '\u00d1N'),                                  # tilde
    '\u0302': ('\u00eae \u00e2a \u00f4o', '\u00c2A \u00caE \u00d4O'),  # circumflex
    '\u0301': ('\u00e9e \u00e1a \u00f3o', '\u00c9E \u00c1A \u00d3O'),  # acute
    '\u0300': ('\u00e8e \u00e0a', '\u00c8E \u00c0A'),                  # grave
}


class GlyphError(ValueError):
    pass


def read_pages(boot_image, build, offset=0, expected=None):
    """One page of each font from a boot image (boot.bin), the first by default; refused when not the game's own."""
    if build not in PAGES:
        raise GlyphError('the letter tables of %s are not known' % build)
    data = Path(boot_image).read_bytes()
    if data[:8] != b'TSRBOOT1':
        raise GlyphError('%s is not a boot image' % boot_image)
    base = len(data) - struct.unpack_from('<Q', data, 8)[0]
    pages = []
    for index, sha256 in enumerate(expected or [sha256 for _, _, sha256 in FONTS]):
        at = base + PAGES[build] + index * PAGE_STRIDE + offset
        page = data[at:at + PAGE_SIZE]
        if hashlib.sha256(page).hexdigest() != sha256:
            raise GlyphError("the boot image's %s letters are not the game's own" % FONTS[index][0])
        pages.append(page)
    return pages


def punctuation(boot_image, build):
    """{character: how far it moves the next one} of U+2000 to U+20FF, as far as both text fonts draw them."""
    pages = read_pages(boot_image, build, PUNCTUATION_OFFSET, PUNCTUATION)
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
    """A font's texture, read and written by cell."""

    def __init__(self, blob):
        self.blob = bytearray(blob)
        textures = ftex.textures(blob)
        if len(textures) != 1 or textures[0]['dfmt'] != BC4 or textures[0]['width'] != COLUMNS * CELL_WIDTH + 24:
            raise GlyphError('not an atlas of the kind this tool knows')
        self.texture = textures[0]

    def _block(self, bx, by):
        return self.texture['data'] + ftex.tiled_offset(bx, by, self.texture['pitch'] // 4, 8)

    def _origin(self, cell):
        return cell % COLUMNS * CELL_WIDTH, cell // COLUMNS * CELL_HEIGHT

    def _area(self, cell):
        x, y = self._origin(cell)
        return range(x // 4, (x + CELL_WIDTH + 3) // 4), range(y // 4, (y + CELL_HEIGHT + 3) // 4)

    def _read_blocks(self, columns, rows):
        pixels = {}
        for by in rows:
            for bx in columns:
                at = self._block(bx, by)
                palette = _palette(self.blob[at], self.blob[at + 1])
                bits = int.from_bytes(self.blob[at + 2:at + 8], 'little')
                for index in range(16):
                    value = palette[bits >> (3 * index) & 7]
                    if value:
                        pixels[bx * 4 + index % 4, by * 4 + index // 4] = value
        return pixels

    def read(self, cell):
        """{(x, y): value} of the pixels that are not blank, from the cell's corner."""
        x, y = self._origin(cell)
        pixels = self._read_blocks(*self._area(cell))
        return {(px - x, py - y): value for (px, py), value in pixels.items() if x <= px < x + CELL_WIDTH and y <= py < y + CELL_HEIGHT}

    def is_blank(self, cell):
        x, y = self._origin(cell)
        return x + CELL_WIDTH <= self.texture['width'] and y + CELL_HEIGHT <= self.texture['height'] and \
            not self._read_blocks(*self._area(cell))

    def write(self, cell, pixels):
        """Draws into a blank cell, whose blocks no other letter shares."""
        x, y = self._origin(cell)
        columns, rows = self._area(cell)
        for by in rows:
            for bx in columns:
                block = [pixels.get((bx * 4 + i % 4 - x, by * 4 + i // 4 - y), 0) for i in range(16)]
                at = self._block(bx, by)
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


def compose(blob, page, letters):
    """(the texture with the letters the font lacks, {letter: its new record}). Letters it has are left alone."""
    atlas, records = Atlas(blob), {}
    cell = FIRST_FREE_ROW * COLUMNS
    for letter in sorted(set(letters)):
        if has(page, letter):
            continue
        parts = unicodedata.normalize('NFD', letter)
        if len(parts) != 2 or parts[1] not in DONORS or ord(letter) > 0xFF:
            raise GlyphError('%s cannot be composed' % letter)
        base = record(page, parts[0])
        mark = _mark(atlas, page, parts[1], parts[0].isupper())
        if not base or not mark:
            raise GlyphError('%s cannot be composed: the font lacks its parts' % letter)
        body = atlas.read(base[0])
        pixels, middle, top = mark
        shift = round(_middle(body) + middle - _middle(pixels))
        drawn = dict(body)
        for (x, y), value in pixels.items():
            if 0 <= x + shift < CELL_WIDTH:
                drawn[x + shift, y] = max(value, drawn.get((x + shift, y), 0))
        while not atlas.is_blank(cell):
            cell += 1
        atlas.write(cell, drawn)
        _, width, offset, first, height = base
        own = page[ord(parts[0]) * RECORD_SIZE:][:RECORD_SIZE]
        records[letter] = struct.pack('<HBbBBBB', cell, width, offset, own[4], top, first + height - top, own[7])
        cell += 2  # neighbours share blocks
    return bytes(atlas.blob), records


def apply_records(page, records):
    out = bytearray(page)
    for letter, data in records.items():
        out[ord(letter) * RECORD_SIZE:(ord(letter) + 1) * RECORD_SIZE] = data
    return bytes(out)
