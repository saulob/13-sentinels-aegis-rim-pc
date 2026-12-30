"""Whether each version's fonts can write Portuguese (Brazil), and pictures of it made offline from the player's own files."""
import functools
import unicodedata
from pathlib import Path

import catalog as cat
import glyphs
import png
from game import Game, sha256

LETTERS = '\u00e1\u00e0\u00e2\u00e3\u00e9\u00ea\u00eb\u00ed\u00f3\u00f4\u00f5\u00fa\u00fc\u00e7\u00c1\u00c0\u00c2\u00c3\u00c9\u00ca\u00cd\u00d3\u00d4\u00d5\u00da\u00dc\u00c7\u00ba\u00aa'
PUNCTUATION = '.,;:!?\'"()-/%&\u2026\u2013\u2014\u2018\u2019\u201c\u201d'
PHRASES = ('A\u00c7\u00c3O', 'PROTE\u00c7\u00c3O E DESTRUI\u00c7\u00c3O', 'N\u00e3o h\u00e1 informa\u00e7\u00f5es dispon\u00edveis',
           'Voc\u00ea j\u00e1 concluiu esta miss\u00e3o', 'Configura\u00e7\u00f5es de \u00e1udio',
           'S\u00e3o Paulo, cora\u00e7\u00e3o, amanh\u00e3, dif\u00edcil, frequ\u00eancia', '\u00c1\u00c0\u00c2\u00c3\u00c9\u00ca\u00cd\u00d3\u00d4\u00d5\u00da\u00dc\u00c7',
           '\u00e1\u00e0\u00e2\u00e3\u00e9\u00ea\u00ed\u00f3\u00f4\u00f5\u00fa\u00fc\u00e7', '1\u00ba e 2\u00aa: "fim".')
MARGIN = 16
LEAST_ALIKE = 0.75  # between a marked letter's body and the plain letter; the fonts of the nine versions have 0.83 and more
LEAST_SHADE = 40  # what storing a picture again may take from a pixel


def composed(text):
    """One character for each accented letter, as the fonts have them."""
    return unicodedata.normalize('NFC', text)


def draw(atlas, page, lines):
    """({(x, y): value}, width, height) of lines written with a font's own records."""
    pixels, across, most = {}, MARGIN, 0
    for row, line in enumerate(lines):
        x = MARGIN
        for letter in composed(line):
            held = glyphs.record(page, letter)
            if held is None:
                x += page[0x20 * glyphs.RECORD_SIZE + 2] or 10
                continue
            cell, width, offset = held[:3]
            for (px, py), value in atlas.read(cell).items():
                at = (x + px + offset, MARGIN + row * (atlas.cell_height + 8) + py + glyphs.lowered(page, letter))
                pixels[at] = max(value, pixels.get(at, 0))
            x += width
        most = max(most, x)
    return pixels, most + across, 2 * MARGIN + len(lines) * (atlas.cell_height + 8)


def _rows(pixels):
    return min(y for _, y in pixels), max(y for _, y in pixels)


def _alike(pixels, other, rows):
    """How much two pictures share between these rows, from 0 to 1."""
    pairs = [(pixels.get(at, 0), other.get(at, 0)) for at in {at for at in list(pixels) + list(other) if rows[0] <= at[1] <= rows[1]}]
    most = sum(max(pair) for pair in pairs)
    return sum(min(pair) for pair in pairs) / most if most else 0.0


def _likeness(drawn, picture, below):
    """How much the body of a marked letter is a plain letter's, whole over a tail and as low as a mark above left it room for."""
    picture = glyphs._dotless(picture)
    (top, bottom), (first, last) = _rows(drawn), _rows(picture)
    if below:
        return _alike(drawn, picture, (first, last))
    filled = {y for _, y in drawn}
    body = max((y for y in range(top, bottom) if y not in filled), default=top - 1) + 1
    return _alike(drawn, glyphs._squeeze(picture, max(body, first), last) if body > first else picture, (body, bottom))


def _looks(letter, drawn, width, page, atlas, bases):
    """What is wrong with the picture of one added letter."""
    ordinal, found = glyphs.ORDINALS.get(letter), []
    base = ordinal or unicodedata.normalize('NFD', letter)[0]
    _, base_width, *_ = glyphs.record(page, base)
    (top, bottom), (base_top, base_bottom) = _rows(drawn), _rows(bases[base])
    if ordinal:
        return ['is not small and raised'] if bottom >= base_bottom or bottom - top >= base_bottom - base_top or width >= base_width else []
    below = '\u0327' in unicodedata.normalize('NFD', letter)
    if width != base_width:
        found.append('is not as wide as ' + base)
    if below and (bottom <= base_bottom or top != base_top):
        found.append('has no mark below it')
    elif below and any(drawn.get(at, 0) < value - LEAST_SHADE for at, value in bases[base].items()):
        found.append('is not all of ' + base)
    if not below and (bottom != base_bottom or top > base_top or base != 'i' and top == base_top and base_top > 0):
        found.append('does not stand on the line with its mark above')
    likeness = {name: _likeness(drawn, picture, below) for name, picture in bases.items() if name.isupper() == base.isupper()}
    if likeness[base] < max(likeness.values()):
        found.append('looks like %s' % max(likeness, key=likeness.get))
    elif likeness[base] < LEAST_ALIKE:
        found.append('is not the shape of ' + base)
    edges = {x for x, _ in drawn} & {0, glyphs.CELL_WIDTH - 1}
    if edges - {x for x, _ in bases[base]}:
        found.append('is cut at the side')
    return found


def looks_wrong(blob, texture, page, records, cell_height):
    """[(letter, what is wrong)] of the added letters, looked at as pictures, and of the font's own ones."""
    before, atlas = glyphs.Atlas(blob, cell_height), glyphs.Atlas(texture, cell_height)
    bases = {name: before.read(glyphs.record(page, name)[0]) for name in 'aceiouACEIOU'}
    new, found, pictures = glyphs.apply_records(page, records), [], {}
    for letter in sorted(records):
        cell, width, *_ = glyphs.record(new, letter)
        base = glyphs.ORDINALS.get(letter) or unicodedata.normalize('NFD', letter)[0]
        moved = glyphs.lowered(new, letter) - glyphs.lowered(page, base)
        drawn = {(x, y + moved): value for (x, y), value in atlas.read(cell).items()}  # on the line of its letter
        if not drawn:
            continue  # told as blank
        found += [(letter, why) for why in _looks(letter, drawn, width, page, atlas, bases)]
        same = pictures.setdefault(frozenset(drawn.items()), letter)
        mine, its = (glyphs.ORDINALS.get(one) or unicodedata.normalize('NFD', one)[0] for one in (letter, same))
        if same != letter and (mine == its or bases[mine] != bases[its]):  # a font may draw two plain letters alike
            found.append((letter, 'has the picture of ' + same))
    allowed = {at for letter in records for at in atlas.blocks(glyphs.record(new, letter)[0])}
    changed = {at for at in range(0, len(blob), 8) if blob[at:at + 8] != texture[at:at + 8]}
    if len(texture) != len(blob) or changed - allowed:
        found.append(('', "the font's own letters changed"))
    return found


def _one_font(blob, page, font, free_row):
    """(what check() tells of a font with its letters added, the picture of them)."""
    missing = ''.join(c for c in LETTERS if not glyphs.has(page, c))
    row = {'missing': missing, 'text_font': font.punctuation is not None, 'added': 0, 'blank_after': [], 'problem': '', 'looks_wrong': []}
    if not missing:
        return row, None
    try:
        texture, records = glyphs.compose(blob, page, LETTERS, font.cell_height, free_row)
    except glyphs.GlyphError as error:
        return dict(row, blank_after=list(missing), problem=str(error)), None
    new, atlas = glyphs.apply_records(page, records), glyphs.Atlas(texture, font.cell_height)
    blank = [c for c in LETTERS if not glyphs.has(new, c) or not atlas.read(glyphs.record(new, c)[0])]
    pixels, width, height = draw(atlas, new, PHRASES)
    wrong = ['%s %s' % pair for pair in looks_wrong(blob, texture, page, records, font.cell_height)]
    return dict(row, added=len(records), blank_after=blank, looks_wrong=wrong, texture_sha256=sha256(texture)), png.grey(width, height, pixels)


def check(key, language, folders, image, out=None, met=None):
    """What each font of a version draws before and after the letters are added; pictures in `out` when given. `met` keeps
    the fonts looked at before, for most versions share theirs."""
    game, met = Game(folders, key, language), {} if met is None else met
    edition, _ = glyphs.tables(key, language)
    rows = []
    for (name, path), font, page in zip(glyphs.FONTS, edition.fonts, glyphs.read_pages(image, key, language)):
        blob = game.read(path)
        identity = sha256(blob), sha256(page), font.cell_height, edition.free_row
        if identity not in met:
            met[identity] = _one_font(blob, page, font, edition.free_row)
        row, picture = met[identity]
        rows.append(dict({'build': key, 'language': language, 'font': name}, **row))
        if out and picture:
            cat.write_bytes(Path(out) / ('%s-%s-%s.png' % (key, language, name)), picture, durable=False)
    marks, own = glyphs.punctuation(image, key, language, lent=True), glyphs.punctuation(image, key, language)
    absent = [c for c in PUNCTUATION if ord(c) >= 0x2000 and c not in marks]
    return {'rows': rows, 'absent': absent, 'lent': [c for c in marks if c not in own]}


def drawer(image, key, language, shown, letters):
    """Whether an edition can write a character, as Drawable of launcher/localization/game_translation.cpp: the tables of two
    pages are known, and of the others only what the game itself shows."""
    edition, _ = glyphs.tables(key, language)
    pages = [page for font, page in zip(edition.fonts, glyphs.read_pages(image, key, language)) if font.punctuation]
    marks = glyphs.punctuation(image, key, language, lent=True)

    @functools.lru_cache(maxsize=None)
    def drawn(letter):
        if letter in letters:
            return True
        if letter < '\u0100':
            return all(glyphs.has(page, letter) for page in pages)
        return letter in (marks if '\u2000' <= letter < '\u2100' else shown)
    return drawn


def tools_identity():
    return sha256(b''.join((Path(__file__).parent / name).read_bytes() for name in ('fonts.py', 'glyphs.py', 'png.py')))


def write_report(out, found):
    cat.write_json(Path(out) / 'fonts.json', {
        'format': 1, 'letters': LETTERS, 'fonts': [row for one in found.values() for row in one['rows']], 'punctuation_missing': {name: one['absent'] for name, one in found.items()},
        'punctuation_lent': {name: one['lent'] for name, one in found.items()}}, durable=False)
