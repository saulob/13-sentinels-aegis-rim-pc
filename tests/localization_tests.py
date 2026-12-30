#!/usr/bin/env python3
"""The localization tools (tools/localization) on a made-up game:

    python -I -B tests/localization_tests.py [FOLDER] [--only 105,126]

Everything here is invented: texts, letters, archives and boot image. FOLDER has to be new or empty and keeps the results
that tests/localization_tests.cpp installs with the launcher's own code, listed in its result.txt; without one a temporary
folder is used and removed. Python 3.8 or newer, standard library only."""
import argparse
import contextlib
import hashlib
import io
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import traceback
import unicodedata
from pathlib import Path

THIS = Path(__file__).resolve()
ROOT = THIS.parents[1]
sys.path[:0] = [str(ROOT / 'tools' / 'localization'), str(ROOT / 'scripts'), str(ROOT / 'scripts' / 'prompts')]
import catalog as cat  # noqa: E402
import cpk  # noqa: E402
import fmsb  # noqa: E402
import glyphs  # noqa: E402
import localize  # noqa: E402
import markup  # noqa: E402
from game import LANGUAGES, archives_of  # noqa: E402
from game_profiles import PROFILES  # noqa: E402

BASE, UPDATE = 'CUSA19620-1.00', 'CUSA19620-1.01'
LETTERS = 'áàâãéêíóôõúüçÁÀÂÃÉÊÍÓÔÕÚÜÇ'
ABSENT = 'ãõÃÊÔÕ'  # what the made-up text fonts lack
SHORT = ('Continuar', 'Novo jogo', 'Carregar jogo', 'Configurações', 'Confirmar', 'Cancelar', 'Sair do jogo', 'Informações',
         'Seleção de personagem', 'Ação e reação', 'Você está pronto?', 'Atenção', 'Coração', 'Não', 'São Paulo', 'Proteção',
         'Missão concluída')
FOR_THE_LAUNCHER = ('mod', 'mod-letters')
NOWHERE = 'localization-tests-%d' % os.getpid()  # a name that is not in the repository

checks = failures = 0


def without_paths(text):
    """What is printed names no folder of this PC."""
    for folder, name in ((world.folder if world else None, '<work>'), (ROOT, '<repository>'), (Path.home(), '<home>')):
        for shown in ((str(folder), repr(str(folder))[1:-1], folder.as_posix()) if folder else ()):
            text = text.replace(shown, name)
    return text


def check(passed, what):
    global checks, failures
    checks += 1
    if not passed:
        failures += 1
        line = traceback.extract_stack(limit=2)[0].lineno
        print('FAIL line %d: %s' % (line, without_paths(what)))


# ------------------------------------------------------------------ a made-up game

def messages(language, count):
    records = ['%s message %d' % (language, index) for index in range(60)]
    records[3] = ''
    records[5] = language + ' has %d of %05d'
    records[6] = '@c(14)' + language + '@/c opens @#(2)'
    records[7] = language + ' says it\nin two lines'
    records[8] = records[9] = records[20] = language + ' word'
    records[10] = '@i' + language + '@/i leans'
    if count == 61:
        records.insert(45, language + ' message of the update')
    return records


def story(language):
    return ['%s line %d, which goes on for a while' % (language, index) for index in range(30)] + ['Continue', 'Settings, please']


def crilayla(data):
    return cpk._crilayla_literals(data) if len(data) > 0x100 else data


def archive(files):
    rows, content = [], bytearray()
    for index, (path, data) in enumerate(files.items()):
        stored = crilayla(data) if index % 2 == 0 and len(data) < 65536 else data
        content += bytes(-len(content) % 0x800)
        folder, name = path.rsplit('/', 1)
        rows.append(dict(DirName=folder, FileName=name, FileSize=len(stored), ExtractSize=len(data), FileOffset=len(content), ID=index))
        content += stored

    def table():
        columns = [('DirName', cpk.TYPE_STRING), ('FileName', cpk.TYPE_STRING), ('FileSize', 4), ('ExtractSize', 4), ('FileOffset', 6), ('ID', 4)]
        return cpk._section(b'TOC ', cpk._utf('CpkTocInfo', [(name, kind, cpk.STORAGE_PERROW) for name, kind in columns], rows))
    start = 0x800 + (len(table()) + 0x7ff) // 0x800 * 0x800
    for row in rows:
        row['FileOffset'] += start - 0x800
    head = cpk._section(b'CPK ', cpk._utf('CpkHeader', [(name, kind, cpk.STORAGE_PERROW) for name, kind in
                                                        (('TocOffset', 6), ('ContentOffset', 6), ('Align', 4))],
                                          [dict(TocOffset=0x800, ContentOffset=start, Align=0x800)]))
    return bytes((head.ljust(0x800, b'\0') + table()).ljust(start, b'\0') + content)


def box(left, right, top, bottom):
    return {(x, y): 255 for x in range(left, right) for y in range(top, bottom)}


MARKS = {'\u0303': box(12, 22, 6, 9), '\u0302': box(14, 20, 5, 9), '\u0301': box(17, 21, 5, 9), '\u0300': box(13, 17, 5, 9),
         '\u0308': box(12, 22, 7, 9), '\u0327': box(15, 19, 42, 46)}


OUT_OF_PLACE = 'ÿ'  # drawn among the cells that new letters are given


FREE_ROW = glyphs.WESTERN.free_row


def font(absent, bottom=40, capital=12):
    """(texture, first page) of a font that draws every Latin-1 letter except these, down to the row `bottom`."""
    width, height = glyphs.TEXTURE_SIDE, 640
    entry = b'made-up.gnf'.ljust(32, b'\0') + bytes(16)
    descriptor = [0, glyphs.BC4 << 20, (width - 1) | (height - 1) << 14, 13 << 20, (width - 1) << 13, 0, 0, 0]
    pixels = width // 4 * (height // 4) * 8
    gnf = (b'GNF ' + bytes(12) + struct.pack('<8I', *descriptor)).ljust(0x100, b'\0') + bytes(pixels)
    section = struct.pack('<4sII', b'FTX0', len(gnf), 0x40).ljust(0x40, b'\0') + gnf
    blob = struct.pack('<4sIII', b'FTEX', 0, 0x50, 1).ljust(0x20, b'\0') + entry + section
    atlas, page = glyphs.Atlas(blob), bytearray(glyphs.PAGE_SIZE)
    cell = 1
    for code in list(range(0x21, 0x7f)) + list(range(0xa1, 0x100)):
        letter = chr(code)
        if letter in absent:
            continue
        parts = unicodedata.normalize('NFD', letter)
        top = capital if parts[0].isupper() else 20
        drawn = box(8 + ord(parts[0]) % 3, 26 - ord(parts[0]) % 4, top, bottom)
        if len(parts) == 2 and parts[1] in MARKS:
            shift = 0 if parts[0].isupper() else 8
            drawn.update({(x, y + (shift if y < 20 else 0) - (2 if shift == 0 and y < 20 else 0)): v for (x, y), v in MARKS[parts[1]].items()})
        at = FREE_ROW * glyphs.COLUMNS + 2 if letter == OUT_OF_PLACE else cell
        atlas.write(at, drawn)
        first, last = min(y for _, y in drawn), max(y for _, y in drawn)
        struct.pack_into('<HBbBBBB', page, code * glyphs.RECORD_SIZE, at, 20, 0, 1, first, last - first + 1, 0)
        cell += 1
    struct.pack_into('<HBbBBBB', page, 0x20 * glyphs.RECORD_SIZE, 0, 10, 0, 0, 0, 0, 0)
    return bytes(atlas.blob), bytes(page)


MOD_IDS = ('a', '7', 'b1', 'a--b', 'made-up-language', 'com', 'com10', 'nul-1', 'a' * 64)
NO_MOD_IDS = ('', ' ', ' a', 'a ', 'a b', '-a', 'a-', '-', 'Made-Up', 'a.b', 'a.', '..', '../a', 'a/b', 'a\\b', 'a_b', 'ação', 'a' * 65, 'nul', 'con', 'aux', 'prn') + tuple(
    device + digit for device in ('com', 'lpt') for digit in '0123456789')


def facts():
    """What the tools and the launcher have to agree on, one fact a line."""
    lines = ['font %s %s' % entry for entry in glyphs.FONTS]
    lines += ['page %s %s %d %d %s' % (build, language or '-', index, at, font.sha256)
              for (build, language), (edition, addresses) in glyphs.TABLES.items() for index, (at, font) in enumerate(zip(addresses, edition.fonts))]
    return lines + ['id %d %s' % (valid, text) for valid, texts in ((1, MOD_IDS), (0, NO_MOD_IDS)) for text in texts]


def write_lines(path, lines):
    """The same bytes on every system, for the launcher's tests to read."""
    path.write_bytes(''.join(line + '\n' for line in lines).encode('utf-8'))


def contents(folder):
    """{path: bytes} of every file in a folder."""
    return {path: path.read_bytes() for path in Path(folder).rglob('*') if path.is_file()}


class World:
    """The made-up game in its folders and the tools told of its letters."""

    def __init__(self, folder):
        self.folder = folder
        self.base, self.update = folder / 'game', folder / 'update'
        drawn = [font(ABSENT), font(ABSENT), font('')]
        punctuation = bytearray(glyphs.PAGE_SIZE)
        for code in (0x13, 0x14, 0x18, 0x19, 0x1c, 0x1d, 0x26):
            struct.pack_into('<HB', punctuation, code * glyphs.RECORD_SIZE, 200 + code, 12)
        stride, after = 0x7800, glyphs.WESTERN.punctuation_offset
        addresses = tuple(0x100 + index * stride for index in range(3))
        image = bytearray(0x100 + 3 * stride)
        for at, (_, page) in zip(addresses, drawn):
            image[at:at + glyphs.PAGE_SIZE] = page
            image[at + after:at + after + glyphs.PAGE_SIZE] = punctuation
        fonts = tuple(glyphs.Font(hashlib.sha256(page).hexdigest(), hashlib.sha256(punctuation).hexdigest() if index < 2 else None, 56)
                      for index, (_, page) in enumerate(drawn))
        glyphs.TABLES = dict.fromkeys(((BASE, None), (UPDATE, None)), (glyphs.Edition(fonts, after, FREE_ROW), addresses))
        self.pages = [page for _, page in drawn]
        self.image = folder / 'boot.bin'
        self.image.write_bytes(b'TSRBOOT1' + struct.pack('<Q', len(image)) + b'relocations' + image)
        self.records = {'fms/sysmsg.fms': messages('English', 60), 'fms/scripttext.fms': story('English')}
        self.newer = messages('English', 61)
        files = {'FMS/sysmsg.fms': fmsb.build(self.records['fms/sysmsg.fms']), 'FMS/scripttext.fms': fmsb.build(self.records['fms/scripttext.fms']),
                 'FMS/names.fms': fmsb.build(['日本語の名前', 'もう一つ', '']), 'Script/start.fms': fmsb.build(['label'])}
        files.update({'Other/' + name: texture for name, (texture, _) in zip(('Font.ftx', 'FontBt.ftx', 'FontDigi.ftx'), drawn)})
        self.write(self.base / 'ROBO_US.CPK', files)
        self.write(self.base / 'ROBO_FR.CPK', {'FMS/sysmsg.fms': fmsb.build(messages('Francais, bien plus long', 60)),
                                               'FMS/scripttext.fms': fmsb.build(story('Francais, bien plus long'))})
        self.write(self.update / 'ROBO_PATCH_US.CPK', {'FMS/sysmsg.fms': fmsb.build(self.newer)})
        self.expected = folder / 'expected'
        self.expected.mkdir()
        self.kept = self.game_files()

    def game_files(self):
        return {**contents(self.base), **contents(self.update), self.image: self.image.read_bytes()}

    @staticmethod
    def write(path, files):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(archive(files))

    def target(self, build=BASE):
        return ['--target', build, str(self.base)] + ([str(self.update)] if build == UPDATE else [])

    def intact(self):
        return self.game_files() == self.kept


def run(*arguments):
    """(exit code, what it printed)."""
    out = io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(out):
        code = localize.main([str(argument) for argument in arguments])
    return code, out.getvalue()


world = None
work_folders = 0


def language(**changes):
    """A new language folder; `letters` is there when the texts may use them."""
    global work_folders
    work_folders += 1
    folder = world.folder / 'languages' / ('language-%d' % work_folders)
    settings = {'format': 1, 'language': 'x-made-up', 'language_name': 'Made-up', 'replaces_language': 'english', 'letters': LETTERS,
                'mod': {'id': 'made-up-language', 'name': 'Made-up language', 'version': '1.0', 'author': 'Nobody', 'description': 'Synthetic.'}}
    settings.update(changes)
    cat.write_json(folder / 'language.json', settings)
    cat.write_json(folder / 'glossary.json', {'format': 1, 'terms': [{'source': 'Settings', 'translation': 'Configurações'}]})
    return folder


class Work:
    """An extracted work folder whose catalogs are edited as a translator does."""

    def __init__(self, lang, build=BASE):
        global work_folders
        work_folders += 1
        self.language, self.build = lang, build
        self.folder = world.folder / 'work' / ('work-%d' % work_folders)
        code, text = run('extract', *world.target(build), '--work', self.folder, '--language', lang, '--image', world.image)
        if code:
            raise RuntimeError('extract: ' + text)

    def path(self, table='sysmsg'):
        return self.folder / 'catalog' / (table + '.json')

    def read(self, table='sysmsg'):
        return json.loads(self.path(table).read_text(encoding='utf-8'))

    def translate(self, texts, table='sysmsg', reverse=False):
        """{record number: text}."""
        catalog = self.read(table)
        for entry in catalog['entries']:
            if entry['record'] in texts:
                entry['translation'] = texts[entry['record']]
        if reverse:
            catalog['entries'].reverse()
        cat.write_json(self.path(table), catalog)

    def bring_in(self):
        return run('import', '--work', self.folder, '--language', self.language)

    def validate(self):
        return run('validate', '--work', self.folder, '--language', self.language)

    def build_mod(self, name, *more):
        out = world.folder / name
        return (out,) + run('build', *world.target(self.build), '--image', '%s=%s' % (self.build, world.image), '--language', self.language, '--out', out, *more)


def portuguese_mod(name):
    """The folder of a mod whose texts use every letter of Brazilian Portuguese."""
    work = Work(language())
    work.translate({0: ' '.join(SHORT), 1: LETTERS})
    code, printed = work.bring_in()
    out = None
    if not code:
        out, code, printed = work.build_mod(name, '--allow-missing')
    if code:
        raise RuntimeError('no mod was made: ' + printed)
    return out


def refused(text, record, code, table='sysmsg'):
    """The import refuses this text with this problem and leaves the language folder without texts."""
    lang = language()
    work = Work(lang)
    work.translate({record: text}, table)
    result, printed = work.bring_in()
    check(result == 1 and '[%s]' % code in printed and 'nothing was imported' in printed, '%r is refused as %s: %s' % (text, code, printed))
    check(not (lang / 'texts').exists(), '%r left nothing' % text)


def everything(texts):
    """Every text of the made-up game translated, with some given."""
    out = {}
    for index, text in enumerate(texts):
        if text:
            out[index] = 'T ' + text
    return out


# ------------------------------------------------------------------------ scenarios

def exported_catalogs():
    work = Work(language())
    for table in ('sysmsg', 'scripttext'):
        raw = work.path(table).read_bytes()
        raw.decode('utf-8')
        catalog, records = work.read(table), world.records['fms/%s.fms' % table]
        entries = catalog['entries']
        check([e['source'] for e in entries] == [r for r in records if r], table + ' has every text')
        check(len({e['id'] for e in entries}) == len(entries), 'ids are unique')
        check(all(records[e['record']] == e['source'] and not e['translation'] for e in entries), 'each entry names its record')
    entries = {e['record']: e for e in work.read()['entries']}
    check(entries[5]['keep'] == ['%d', '%05d'] and entries[6]['keep'] == ['@c(14)', '@/c', '@#(2)'], 'what has to stay is listed')
    check(set(entries[8]['context']['same_text']) == {entries[9]['id'], entries[20]['id']}, 'equal texts are named')
    check(entries[4]['context'] == {'before': entries[2]['id'], 'after': entries[5]['id']}, 'neighbours skip empty records')
    check(not (work.folder / 'catalog' / 'names.json').exists(), 'a table left in Japanese is not translated')
    inventory = json.loads((work.folder / 'inventory.json').read_text(encoding='utf-8'))
    check(inventory['left_in_japanese'] == ['fms/names.fms'], 'and is listed')
    code, _ = run('extract', *world.target(), '--work', work.folder, '--image', world.image)
    check(code == 1, 'an extraction does not overwrite catalogs')
    check(run('extract', *world.target(), '--work', work.folder, '--image', world.image, '--replace')[0] == 0, 'unless told to')


def nothing_changed():
    for table, records in world.records.items():
        data = fmsb.build(records)
        check(fmsb.parse(data) == records and fmsb.build(fmsb.parse(data)) == data, table + ' reads and writes the same bytes')
    lang = language()
    work = Work(lang)
    code, printed = work.bring_in()
    check(code == 0 and '0 translations' in printed and not (lang / 'texts').exists(), 'catalogs without translations import nothing')
    check(work.build_mod('mod-nothing')[1] == 1, 'a language without texts builds nothing')
    work.translate({1: world.records['fms/sysmsg.fms'][1]})
    check(work.bring_in()[0] == 0, 'a text may stay as it is')
    out, code, printed = work.build_mod('mod-same', '--allow-missing')
    check(code == 1 and 'changes nothing' in printed and not out.exists(), 'a translation that changes no text builds nothing: ' + printed)


def changed_and_read_back():
    lang = language()
    work = Work(lang)
    long = 'Uma frase bem mais longa do que a do jogo, com “aspas”, travessão – e reticências…'
    texts = {index: text for index, text in zip([0, 1, 2, 4] + list(range(11, 25)), SHORT)}
    texts.update({5: 'Já são %d de %05d', 6: '@c(14)Coração@/c abre @#(2)', 7: 'Você diz\nem duas linhas', 10: 'Sem inclinação', 30: 'Só', 31: long,
                  32: LETTERS})
    work.translate(texts, reverse=True)
    code, printed = work.bring_in()
    check(code == 0 and '%d translations' % len(texts) in printed, 'imported: ' + printed)
    stored = json.loads((lang / 'texts' / 'sysmsg.json').read_text(encoding='utf-8'))
    check(sorted(e['text'] for e in stored['entries'].values()) == sorted(texts.values()), 'the language folder holds the texts')
    check(list(stored['entries']) == sorted(stored['entries']), 'in the order of their ids')
    check(work.bring_in()[1].count('0 new or changed') == 1, 'importing again changes nothing')
    for text in ('Outra frase', texts[2]):
        work.translate({2: text})
        code, printed = work.bring_in()
        stored = json.loads((lang / 'texts' / 'sysmsg.json').read_text(encoding='utf-8'))['entries'].values()
        check(code == 0 and ', 1 new or changed' in printed, 'one text changed: ' + printed)
        check(sorted(e['text'] for e in stored) == sorted({**texts, 2: text}.values()), 'the later translation of a text is the one kept')
    code, printed = work.validate()
    check(code == 0 and '\n0 errors' in '\n' + printed, 'valid: ' + printed)
    check(work.build_mod('mod-letters')[1] == 1, 'texts that are not translated stop the build')
    out, code, printed = work.build_mod('mod-letters', '--allow-missing')
    check(code == 0, 'built: ' + printed)
    records = fmsb.parse((out / 'resources/fms/sysmsg.fms').read_bytes())
    original = world.records['fms/sysmsg.fms']
    check(records == [texts.get(index, text) for index, text in enumerate(original)], 'every text is where it was, the rest as the game has it')
    check(records[3] == '' and len(records) == 60, 'an empty record stays empty')
    check(not (out / 'resources/fms/scripttext.fms').exists(), 'a table without translations is not in the mod')
    check(world.intact(), 'the game is as it was')

    manifest = json.loads((out / 'manifest.json').read_text(encoding='utf-8'))
    check((manifest['id'], manifest['type'], manifest['replaces_language'], manifest['builds']) == ('made-up-language', 'translation', 'english', [BASE]), 'manifest')
    for resource in manifest['resources']:
        data = (out / resource['file']).read_bytes()
        check((resource['size'], resource['sha256']) == (len(data), hashlib.sha256(data).hexdigest()), resource['file'])
        check(list(resource['sources']) == [BASE], 'the game file it replaces is named')
    check({p.name for p in out.rglob('*') if p.is_file()} == {'manifest.json', 'sysmsg.fms', 'font.ftx', 'fontbt.ftx'}, 'nothing else is in the mod')
    (world.expected / 'mod-letters.txt').write_bytes(b'\0'.join(record.encode('utf-8') for record in records))


def brazilian_letters():
    mod = portuguese_mod('mod-every-letter')
    manifest = json.loads((mod / 'manifest.json').read_text(encoding='utf-8'))
    game = localize.open_target([BASE, str(world.base)])
    for (name, path), page in zip(glyphs.FONTS, world.pages):
        records = {chr(g['code']): bytes.fromhex(g['record']) for g in manifest['glyphs'] if g['font'] == name}
        check(set(records) == (set() if name == 'fontdigi' else set(ABSENT)), name + ' gets the letters it lacks and no other')
        if not records:
            continue
        before, after = glyphs.Atlas(game.read(path)), glyphs.Atlas((mod / 'resources' / path).read_bytes())
        whole = glyphs.apply_records(page, records)
        for letter in LETTERS:
            cell, _, _, top, height = glyphs.record(whole, letter)
            drawn = after.read(cell)
            rows = {y for _, y in drawn}
            check(drawn and min(rows) == top and max(rows) == top + height - 1, '%s of %s is drawn where its record says' % (letter, name))
            base = after.read(glyphs.record(whole, unicodedata.normalize('NFD', letter)[0])[0])
            check(len(drawn) > len(base), '%s of %s has its mark' % (letter, name))
        check(all(before.read(glyphs.record(page, chr(code))[0]) == after.read(glyphs.record(page, chr(code))[0])
                  for code in range(0x21, 0x100) if glyphs.record(page, chr(code))), 'every other letter of %s is as it was' % name)


def values_and_markup():
    for text in ('Já são %d', '%05d de %d', 'Já são %d de %05d e %s', 'Já são % d de %05d', 'nada'):
        refused(text, 5, 'format')
    refused('100%d', 1, 'format')
    for text in ('Coração abre @#(2)', '@c(15)Coração@/c abre @#(2)', '@c(14)Coração@/c abre @#(3)', '@c(14)Coração@/c abre @#(2) @#(2)',
                 '@/cCoração@c(14) abre @#(2)', '@c(14)Coração@/c abre @#(2) @(x)'):
        refused(text, 6, 'markup')
    refused('uma linha\tcom tabulação', 7, 'control')
    refused('fim\u0000', 1, 'control')
    refused('O rato ő roeu', 1, 'glyph')
    refused('漢字', 1, 'glyph')
    source = '@c(14)One@/c %d @X(-3)two@s(0.95)three@/s %s\nfour @i%05d@/i'
    check(markup.check(source, source) == [], 'a text keeps itself')
    for token in markup.formats(source) + [t for t in markup.markup(source) if t not in ('@i', '@/i')]:
        check(any(level == markup.ERROR for level, _, _ in markup.check(source, source.replace(token, '', 1))), token + ' cannot get lost')
        check(any(level == markup.ERROR for level, _, _ in markup.check(source, source + token)), token + ' cannot be added')
    check([code for level, code, _ in markup.check(source, source.replace('@i', '', 1).replace('@/i', ''))] == [], 'italics are free')


def warnings_only():
    lang = language()
    work = Work(lang)
    work.translate({7: 'Você diz em uma linha'})
    work.translate({31: 'Opções, por favor', 30: 'Continuar ' * 40}, 'scripttext')
    code, printed = work.bring_in()
    check(code == 0 and all('[%s]' % code in printed for code in ('lines', 'width', 'glossary')), 'told, not refused: ' + printed)
    check('0 errors, 3 warnings' in printed, 'three warnings: ' + printed)
    fits = Work(language())
    fits.translate({1: 'Continuar mais longo 1'})  # wider than the English lines, not than the French ones
    check('0 errors, 0 warnings' in fits.bring_in()[1], 'as wide as another language of the game is')


def ids_and_order():
    lang = language()
    work = Work(lang)
    catalog = work.read()
    catalog['entries'].append(dict(catalog['entries'][0]))
    cat.write_json(work.path(), catalog)
    code, printed = work.bring_in()
    check(code == 1 and 'appears twice' in printed, 'a repeated id: ' + printed)
    catalog['entries'].pop()
    catalog['entries'][0]['id'] = 'sysmsg-0123456789-0'
    catalog['entries'][0]['translation'] = 'Continuar'
    cat.write_json(work.path(), catalog)
    code, printed = work.bring_in()
    check(code == 1 and '[id]' in printed, 'an id the game does not have: ' + printed)
    work = Work(lang)
    catalog = work.read()
    catalog['entries'][1].update(source='Edited by mistake', translation='Continuar')
    cat.write_json(work.path(), catalog)
    code, printed = work.bring_in()
    check(code == 1 and '[source]' in printed, 'an edited original: ' + printed)
    (lang / 'texts').mkdir()
    (lang / 'texts' / 'sysmsg.json').write_text('{"format": 1, "table": "fms/sysmsg.fms", "entries": {"a": {"text": "x", "state": "translated"}, '
                                                '"a": {"text": "y", "state": "translated"}}}', encoding='utf-8')
    code, printed = work.validate()
    check(code == 1 and 'appears twice' in printed, 'a repeated id in the language folder: ' + printed)
    (lang / 'texts' / 'sysmsg.json').write_text('{"format": 1, "table": "fms/sysmsg.fms", "entries": {"sysmsg-0123456789-0": {"text": "x", '
                                                '"state": "translated"}}}', encoding='utf-8')
    code, printed = work.validate()
    check(code == 1 and '[id]' in printed, 'an unknown one: ' + printed)


def equal_texts():
    lang = language()
    work = Work(lang)
    work.translate({8: 'Palavra', 20: 'Termo'})
    check(work.bring_in()[0] == 0, 'imported')
    out, code, printed = work.build_mod('mod-equal', '--allow-missing')
    check(code == 0, printed)
    records = fmsb.parse((out / 'resources/fms/sysmsg.fms').read_bytes())
    check((records[8], records[9], records[20]) == ('Palavra', 'English word', 'Termo'), 'equal texts are translated one by one')


def broken_encodings():
    work = Work(language())
    good, empty = work.path().read_bytes(), b'"translation":""'
    check(empty in good, 'the sheet has texts to translate')
    work.path().write_bytes(good.decode('utf-8').replace(empty.decode(), '"translation":"Coração"', 1).encode('latin-1'))
    code, printed = work.bring_in()
    check(code == 1 and 'not UTF-8' in printed, 'another encoding: ' + printed)
    work.path().write_bytes(good.replace(empty, b'"translation":"half \\ud83d"', 1))
    code, printed = work.bring_in()
    check(code == 1 and '[encoding]' in printed, 'half of a character: ' + printed)
    work.path().write_bytes(b'\xef\xbb\xbf' + good)
    check(work.bring_in()[0] == 0, 'the mark some editors put first is no problem')
    work.path().write_bytes(good[:len(good) // 2])
    check(work.bring_in()[0] == 1, 'half of a catalog')


def another_version():
    lang = language()
    work = Work(lang)
    whole = {table: everything(records) for table, records in world.records.items()}
    for table, texts in whole.items():
        work.translate(texts, cat.stem(table))
    code, printed = work.bring_in()
    check(code == 0, printed)
    check('0 texts of %s are not translated' % BASE in work.validate()[1], 'the first version is complete')
    newer = Work(lang, UPDATE)
    code, printed = run('validate', '--work', newer.folder, '--language', lang)
    check(code == 0 and '1 texts of %s are not translated' % UPDATE in printed, 'the update moved the others, and asks for its new one: ' + printed)
    found = {e['record']: e for e in newer.read()['entries']}
    check(found[45]['translation'] == '' and found[46]['translation'] == 'T English message 45', 'what was translated is in the new catalog')
    out = world.folder / 'mod-builds'
    images = ['--image', '%s=%s' % (BASE, world.image), '--image', '%s=%s' % (UPDATE, world.image)]
    both = world.target(BASE) + world.target(UPDATE) + images + ['--language', lang, '--out', out]
    check(run('build', *both)[0] == 1, 'the update is not complete')
    newer.translate({45: 'T novo'})
    check(newer.bring_in()[0] == 0, 'its text translated')
    code, printed = run('build', *both)
    check(code == 0, printed)
    manifest = json.loads((out / 'manifest.json').read_text(encoding='utf-8'))
    tables = {tuple(r.get('builds', [])): r['file'] for r in manifest['resources'] if r['path'] == 'fms/sysmsg.fms'}
    check(set(tables) == {(BASE,), (UPDATE,)}, 'a file for each version')
    check([len(fmsb.parse((out / tables[build]).read_bytes())) for build in ((BASE,), (UPDATE,))] == [60, 61], 'each with its number of texts')
    code, printed = run('report', '--work', work.folder, '--against', newer.folder)
    check(code == 0 and '0 texts only in %s, 1 only in %s' % (BASE, UPDATE) in printed, 'the difference is reported: ' + printed)

    # A text the update rewrites is a new one: the old translation is not put on it.
    changed = world.folder / 'rewritten'
    world.write(changed / 'ROBO_PATCH_US.CPK', {'FMS/sysmsg.fms': fmsb.build(['Rewritten'] + world.newer[1:])})
    code, printed = run('build', '--target', UPDATE, world.base, changed, '--image', '%s=%s' % (UPDATE, world.image), '--language', lang, '--out',
                        world.folder / 'mod-rewritten')
    check(code == 1 and '1 texts of %s are not translated' % UPDATE in printed, 'the rewritten text is missing: ' + printed)


def complete_mod():
    """Without letters of its own, for the launcher's own test of the whole way."""
    lang = language(letters='')
    work = Work(lang)
    for table, records in world.records.items():
        work.translate(everything(records), cat.stem(table))
    check(work.bring_in()[0] == 0, 'imported')
    out, code, printed = work.build_mod('mod')
    check(code == 0 and '0 letters added, 0 texts left' in printed, printed)
    check('glyphs' not in json.loads((out / 'manifest.json').read_text(encoding='utf-8')), 'no letters')
    for table, records in world.records.items():
        translated = ['T ' + record if record else '' for record in records]
        check(fmsb.parse((out / 'resources' / table).read_bytes()) == translated, table)
        (world.expected / (cat.stem(table) + '.txt')).write_bytes(b'\0'.join(record.encode('utf-8') for record in translated))
    again, code, _ = work.build_mod('mod')
    check(code == 0 and again == out, 'built again in place')
    other = world.folder / 'other files'
    other.mkdir()
    (other / 'notes.txt').write_text('mine', encoding='utf-8')
    check(run('build', *world.target(), '--image', '%s=%s' % (BASE, world.image), '--language', lang, '--out', other)[0] == 1, 'never over other files')
    check([p.name for p in other.iterdir()] == ['notes.txt'], 'which stay')
    check(run('build', *world.target(), '--image', '%s=%s' % (BASE, world.image), '--language', lang, '--out', world.base / 'mod')[0] == 1, 'never in the game')
    check(world.intact(), 'the game is as it was')


def coverage():
    lang = language()
    work = Work(lang)
    work.translate({0: 'Continuar', 1: 'Não'})
    catalog = work.read()
    catalog['entries'][0]['state'] = 'reviewed'
    cat.write_json(work.path(), catalog)
    check(work.bring_in()[0] == 0, 'imported')
    numbers = world.folder / 'report.json'
    code, printed = run('report', '--work', work.folder, '--language', lang, '--json', numbers)
    check(code == 0 and 'lacks ' + ' '.join(sorted(ABSENT)) in printed, printed)
    found = json.loads(numbers.read_text(encoding='utf-8'))
    row = found['tables']['fms/sysmsg.fms']
    records = [r for r in world.records['fms/sysmsg.fms'] if r]
    check((row['records'], row['texts'], row['unique']) == (60, 59, 57), 'texts are counted')
    check((row['translated'], row['reviewed']) == (2, 1), 'and what is done')
    check(row['characters'] == sum(len(markup.visible(r)) for r in records), 'characters without markup')
    check(found['total']['texts'] == 59 + 32 and found['textures'] == {'other': 3}, 'the whole game')
    check(localize.words("It's a well-known @c(14)word@/c, 42 times") == 5, 'words')


BUILDS = {'%s-%s' % (title, version) for title, held in PROFILES.items() for version in held['versions']}
ASIAN = re.compile('[\u3040-\u30ff\u4e00-\u9fff]{8}')
GAMES_WORDS = 7  # in a row, as many as tools/localization/ptbr.py takes for a text of the game


def not_only_translation(name, entry):
    """Why an entry of a language folder is not the project's own translation; '' for nothing."""
    own = entry.get('builds', {})
    if not set(entry) <= {'text', 'state', 'builds'}:
        return 'a field of its own'
    if not isinstance(own, dict) or not set(own) <= BUILDS or ('builds' in entry and not own):
        return 'a text for no known version'
    if entry.get('text') in own.values():
        return 'the common text again for a version'
    for text in [entry.get('text'), *own.values()]:
        if not isinstance(text, str):
            return 'a text that is none'
        same = name.rsplit('-', 2)[1] == hashlib.sha256(text.encode('utf-8')).hexdigest()[:10]
        if ASIAN.search(text) or (same and len(localize.WORD.findall(markup.visible(text))) >= GAMES_WORDS):
            return 'a text of the game'
    return ''


def what_counts_as_translation():
    source = 'One two three four five six seven eight.'
    name = cat.ids('fms/sysmsg.fms', [source])[0]
    own = {'text': 'Uma fala do projeto.', 'state': 'reviewed'}
    short = cat.ids('fms/sysmsg.fms', ['APSOS EX ##(UNIT_LV)'])[0]
    for place, entry in ((name, own), (name, dict(own, builds={'CUSA18093-1.00': 'Outra fala, para a versão asiática.'})), (short, dict(own, text='APSOS EX ##(UNIT_LV)'))):
        check(not not_only_translation(place, entry), 'a translation is refused: %r' % entry)
    for what, entry in (('the game\'s text', dict(own, text=source)), ('the game\'s text for a version', dict(own, builds={'CUSA18093-1.00': source})),
                        ('a page of the game\'s Japanese', dict(own, text='\u58ca\u6ec5' * 4)), ('the original beside it', dict(own, source=source)),
                        ('a version of no game', dict(own, builds={'CUSA00000-1.00': 'Outra.'})), ('no text for any version', dict(own, builds={})),
                        ('versions that are a list', dict(own, builds=['Outra.'])), ('the same text twice', dict(own, builds={'CUSA18093-1.00': own['text']})),
                        ('a text that is a number', dict(own, builds={'CUSA18093-1.00': 7}))):
        check(not_only_translation(name, entry), what + ' is taken for a translation')


def the_players_texts_stay_private():
    lang = language()
    for place in (ROOT / 'localization' / NOWHERE, ROOT / 'build' / 'cmake' / 'linux' / NOWHERE):
        code, printed = run('extract', *world.target(), '--work', place, '--image', world.image)
        check(code == 1 and 'outside of the repository' in printed, 'not in the repository: ' + printed)
        check(not place.exists(), 'nothing was written there')
    check(run('extract', *world.target(), '--work', world.base / 'work', '--image', world.image)[0] == 1, 'not in the game')
    work = Work(lang)
    work.translate({0: 'Continuar'})
    check(work.bring_in()[0] == 0, 'imported')
    committed = {p.name: p.read_text(encoding='utf-8') for p in lang.rglob('*.json')}
    check('sysmsg.json' in committed and not any('English' in text or '"source"' in text and name != 'glossary.json' for name, text in committed.items()),
          'a language folder has no text of the game: %s' % sorted(committed))
    for folder in sorted((ROOT / 'localization').iterdir()):
        if folder.is_dir():
            settings = cat.read_language(folder)
            check(settings['language'] == folder.name, folder.name + ' is a language')
            for table, entries in cat.read_translations(folder).items():
                wrong = ['%s: %s' % (name, why) for name, entry in entries.items() for why in [not_only_translation(name, entry)] if why]
                check(not wrong, '%s of %s holds translations only: %s' % (table, folder.name, wrong[:3]))
    what_counts_as_translation()


def settings_of_a_language():
    for changes in ({'format': 2}, {'language': ''}, {'language_name': 'x' * 61}, {'mod': {'id': 'made-up'}}, {'mod': None}):
        folder = language(**changes)
        code, printed = run('validate', '--work', world.folder / 'none', '--language', folder)
        check(code == 1 and 'language.json' in printed, '%s: %s' % (changes, printed))
    mod = {'name': 'Made-up', 'version': '1', 'author': 'Nobody', 'description': ''}
    for name in MOD_IDS:
        check(cat.read_language(language(mod=dict(mod, id=name)))['mod']['id'] == name, name + ' is an id')
    for name in NO_MOD_IDS:
        code, printed = run('validate', '--work', world.folder / 'none', '--language', language(mod=dict(mod, id=name)))
        check(code == 1 and "the mod's id" in printed, '%s is none: %s' % (name, printed))
    work = Work(language())
    folder = language(replaces_language='klingon')
    work.translate({0: 'Continuar'})
    work.language = folder
    work.bring_in()
    check(work.build_mod('mod-klingon', '--allow-missing')[1] == 1, 'a language the game does not have')


def damaged_tables():
    good = fmsb.build(world.records['fms/sysmsg.fms'])
    broken = [b'', good[:40], good[:-1], good + b'\0', b'XXXX' + good[4:], good.replace(b'English message 1\0', b'English\0message 1\0', 1),
              good[:0x14] + struct.pack('<I', 59) + good[0x18:], good[:0x14] + struct.pack('<I', 2 ** 31) + good[0x18:],
              good.replace(b'message 2', b'message \xff', 1)]
    for index, data in enumerate(broken):
        try:
            fmsb.parse(data)
            check(False, 'damaged table %d was read' % index)
        except fmsb.TableError:
            check(True, '')
    try:
        fmsb.build(['one\0two'])
        check(False, 'a record with NUL was written')
    except fmsb.TableError:
        check(True, '')


@contextlib.contextmanager
def replaced(owner, name, value):
    kept = getattr(owner, name)
    setattr(owner, name, value)
    try:
        yield
    finally:
        setattr(owner, name, kept)


def started(program, *arguments, folder, **environment):
    """(exit code, what it printed) of a program of its own, started in a folder."""
    done = subprocess.run([sys.executable, '-I', '-B', str(program)] + [str(a) for a in arguments], cwd=str(folder), env=dict(os.environ, **environment),
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    return done.returncode, done.stdout.decode('utf-8', 'replace')


def places_for_the_games_files():
    repository = world.folder / 'a repository'
    repository.mkdir()
    lang = language()
    ready = Work(lang)
    ready.translate({1: 'Continuar'})
    check(ready.bring_in()[0] == 0, 'imported')
    allowed = [world.folder / 'beside it', repository / 'cache' / 'work', repository / 'build' / '..' / 'cache' / 'tests' / 'work']
    forbidden = [repository, repository / 'work', repository / 'build' / 'cmake' / 'win' / 'localization-tests', repository / 'cache of mine',
                 repository / 'cache' / '..' / 'work', repository / 'localization' / 'pt-BR']
    with replaced(localize, 'ROOT', repository):
        for place in allowed:
            code, printed = run('extract', *world.target(), '--work', place, '--image', world.image)
            check(code == 0 and (place / 'inventory.json').is_file(), 'a work folder: ' + printed)
            out, code, printed = ready.build_mod(place / 'mod', '--allow-missing')
            check(code == 0 and (out / 'manifest.json').is_file(), 'a place for a mod: ' + printed)
        kept, names = contents(repository), sorted(repository.rglob('*'))
        for place in forbidden:
            for code, printed in (run('extract', *world.target(), '--work', place, '--image', world.image), ready.build_mod(place, '--allow-missing')[1:]):
                check(code == 1 and 'outside of the repository' in printed, '%s is refused: %s' % (place, printed))
        check(contents(repository) == kept and sorted(repository.rglob('*')) == names, 'nothing was written there')


def from_another_folder():
    tool, relative = ROOT / 'tools' / 'localization' / 'localize.py', lambda path: path.relative_to(world.folder)
    lang = language()
    work = Work(lang)
    work.translate({1: 'Continuar'})
    for command in ('import', 'validate', 'report'):
        code, printed = started(tool, command, '--work', relative(work.folder), '--language', relative(lang), folder=world.folder)
        check(code == 0, '%s with relative folders: %s' % (command, printed))
    check(list(cat.read_translations(lang)) == ['fms/sysmsg.fms'], 'the translations are where they belong')
    place = Path('build') / NOWHERE
    code, printed = started(tool, 'extract', *world.target(), '--work', place, folder=ROOT)
    check(code == 1 and 'outside of the repository' in printed, 'a relative folder is judged by where it is: ' + printed)
    check(not (ROOT / place).exists(), 'nothing was written there')


def missing_files():
    lang = language()
    work = Work(lang)
    work.translate({1: 'Continuar'})
    check(work.bring_in()[0] == 0, 'imported')

    def told(code, printed, name, what):
        check(code == 1 and printed.startswith('localize: ') and name in printed and 'Traceback' not in printed, '%s: %s' % (what, printed))
    told(*run('validate', '--work', world.folder / 'none', '--language', lang), 'inventory.json', 'no work folder')
    told(*run('validate', '--work', work.folder, '--language', world.folder / 'none'), 'language.json', 'no language')
    told(*run('build', '--target', BASE, world.folder / 'none', '--language', lang, '--out', world.folder / 'mod-none', '--allow-missing'), '', 'no game')
    told(*run('build', *world.target(), '--image', '%s=%s' % (BASE, world.folder / 'none.bin'), '--language', lang, '--out', world.folder / 'mod-none',
              '--allow-missing'), 'none.bin', 'no boot image')
    check(not (world.folder / 'mod-none').exists(), 'and no mod')
    (work.folder / 'inventory.json').unlink()
    told(*run('report', '--work', work.folder), 'inventory.json', 'no inventory')
    for name, manifest in (('without a manifest', None), ('with half a manifest', '{"id": "made-up-'), ('of another mod', '{"id": "another"}')):
        folder = world.folder / name
        folder.mkdir()
        (folder / 'texts.fms').write_bytes(b'mine')
        if manifest:
            (folder / 'manifest.json').write_text(manifest, encoding='utf-8')
        kept = contents(folder)
        code, printed = run('build', *world.target(), '--image', '%s=%s' % (BASE, world.image), '--language', lang, '--out', folder, '--allow-missing')
        told(code, printed, '', 'a folder ' + name)
        check(contents(folder) == kept, 'a folder %s stays' % name)


def failing_builds():
    lang = language()
    work = Work(lang)
    work.translate({1: 'Continuar'})
    check(work.bring_in()[0] == 0, 'imported')
    place = world.folder / 'builds'
    (place / 'mod.new').mkdir(parents=True)
    (place / 'mod.new' / 'notes.txt').write_text('of the translator', encoding='utf-8')
    alone = contents(place)
    write_json, digest, rename = cat.write_json, localize.sha256, Path.rename

    def full(path, value):
        if Path(path).name == 'manifest.json':
            raise OSError(28, 'No space left on device')
        write_json(path, value)

    def held(self, target):
        if Path(target) == place / 'mod' and self.name == 'new':
            raise PermissionError(13, 'in use')
        return rename(self, target)
    faults = (('no space for the manifest', cat, 'write_json', full, 'No space left'), ('no place for the new one', Path, 'rename', held, 'in use'))
    for round_, before in enumerate((alone, None)):
        if round_:
            out, code, printed = work.build_mod(place / 'mod', '--allow-missing')
            check(code == 0, printed)
            before = contents(place)
            work.translate({1: 'Continuar', 2: 'Novo jogo'})
            check(work.bring_in()[0] == 0, 'imported')
        for what, owner, name, fault, message in faults:
            with replaced(owner, name, fault):
                _, code, printed = work.build_mod(place / 'mod', '--allow-missing')
            check(code == 1 and message in printed, '%s: %s' % (what, printed))
            check(contents(place) == before, '%s: the folder is as it was' % what)
            check({p.name for p in place.iterdir()} == {'mod.new'} | ({'mod'} if round_ else set()), '%s: nothing is left behind' % what)
    calls = []

    def once_more(data):
        calls.append(data)
        return digest(data + b'x') if calls.count(data) > 1 else digest(data)
    with replaced(localize, 'sha256', once_more):
        _, code, printed = work.build_mod(place / 'mod', '--allow-missing')
    check(code == 1 and 'does not read back' in printed and contents(place) == before, 'a file written wrong: ' + printed)
    out, code, printed = work.build_mod(place / 'mod', '--allow-missing')
    check(code == 0 and contents(place) != before, 'and then it is built: ' + printed)
    check((place / 'mod.new' / 'notes.txt').read_text(encoding='utf-8') == 'of the translator', 'a folder of the translator stays')


def runs_of_these_tests():
    place = world.folder / 'runs'
    place.mkdir()

    def begin(folder, only='105'):
        return started(THIS, folder, '--only', only, folder=place)
    both = [subprocess.Popen([sys.executable, '-I', '-B', str(THIS), name, '--only', '105'], cwd=str(place), stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            for name in ('one', 'other')]
    printed = [run_.communicate()[0].decode('utf-8', 'replace') for run_ in both]
    check([run_.returncode for run_ in both] == [0, 0] and printed[0] == printed[1], 'two at once: ' + '\n'.join(printed))
    results = [(place / name / 'result.txt').read_text(encoding='utf-8').splitlines() for name in ('one', 'other')]
    check(results[0] == results[1] and results[0][1:] == ['failed 0'], 'each has its result')
    for name in ('facts.txt', 'formats.txt', 'result.txt'):
        data = (place / 'one' / name).read_bytes()
        check(b'\r' not in data and data == (place / 'other' / name).read_bytes(), name + ' has the same bytes on every system')
    kept = contents(place)
    code, text = begin('one')
    check(code == 2 and 'not empty' in text, 'a folder with results is not used again: ' + text)
    (place / 'mine').mkdir()
    (place / 'mine' / 'notes.txt').write_text('mine', encoding='utf-8')
    code, text = begin('mine')
    check(code == 2 and (place / 'mine' / 'notes.txt').read_text(encoding='utf-8') == 'mine', 'nor one with other files: ' + text)
    check({path: data for path, data in contents(place).items() if path in kept} == kept, 'they stay as they were')
    forbidden = ROOT / 'build' / NOWHERE
    code, text = begin(forbidden)
    check(code == 2 and 'outside of the repository' in text and not forbidden.exists(), 'nor one in the repository: ' + text)
    temporary = place / 'temporary'
    temporary.mkdir()
    for only, expected in (('167', 0), ('9999', 2)):
        code, text = started(THIS, '--only', only, folder=place, TMPDIR=str(temporary), TEMP=str(temporary), TMP=str(temporary))
        check(code == expected and not any(temporary.iterdir()), 'a temporary folder does not stay: ' + text)


def facts_for_the_launcher():
    data = (world.folder / 'facts.txt').read_bytes()
    lines = data.decode('utf-8').split('\n')
    check(lines.pop() == '' and lines == world.told and not data.startswith(b'\xef\xbb\xbf'), 'one fact a line, as it is')
    fonts = [line.split(' ') for line in lines if line.startswith('font ')]
    check(len(fonts) == len(glyphs.FONTS) and all(len(font) == 3 for font in fonts), 'the fonts: %s' % fonts)
    pages = [line.split(' ') for line in lines if line.startswith('page ')]
    check(all(len(page) == 6 and len(page[5]) == 64 and not set(page[5]) - set('0123456789abcdef') for page in pages),
          'the SHA-256 of a page is 64 digits: %s' % pages)
    builds = {'%s-%s' % (title, version) for title, profile in PROFILES.items() for version in profile['versions']}
    check(len(builds) == 9 and {page[1] for page in pages} == builds, 'every supported build has letter tables')
    for valid, texts in (('1', MOD_IDS), ('0', NO_MOD_IDS)):
        check(tuple(line[5:] for line in lines if line.startswith('id %s ' % valid)) == texts, 'ids that are %s' % valid)


MARKED = 'áàâãäåçéíîïñóõúüýÁÂÃÇÉÍÕÚÑ'


def plain_font(cell_height, textures, used):
    """(texture, first page) of a font with ASCII letters alone, whose records name no rows, as in Japan and Asia."""
    side = glyphs.TEXTURE_SIDE
    descriptor = [0, glyphs.BC4 << 20, (side - 1) | (side - 1) << 14, 13 << 20, (side - 1) << 13, 0, 0, 0]
    gnf = (b'GNF ' + bytes(12) + struct.pack('<8I', *descriptor)).ljust(0x100, b'\0') + bytes(side * side // 2)
    section = struct.pack('<4sII', b'FTX0', len(gnf), 0x40).ljust(0x40, b'\0') + gnf
    names = b''.join((b'made-up-%d.gnf' % index).ljust(32, b'\0') + bytes(16) for index in range(textures))
    first = 0x20 + len(names)
    blob = struct.pack('<4sIII', b'FTEX', 0, first, textures).ljust(0x20, b'\0') + names + section * textures
    atlas, page = glyphs.Atlas(blob, cell_height), bytearray(glyphs.PAGE_SIZE)
    for cell, code in enumerate(range(0x21, 0x7f), 1):
        letter = chr(code)
        drawn = box(6, 24, 8 if letter.isupper() else 18, cell_height - 3)
        if letter in 'ij':
            drawn = {**box(12, 16, 18, cell_height - 3), **box(12, 16, 10, 14)}
        atlas.write(cell, drawn)
        struct.pack_into('<HBbBBBB', page, code * glyphs.RECORD_SIZE, cell, 28, 0, 7, 0, 0, 0)
    atlas.write(used, box(4, 40, 4, 40))
    return bytes(atlas.blob), bytes(page)


def every_edition():
    for (build, language_), (edition, addresses) in world.tables.items():
        languages = [language_] if language_ else [name for name in LANGUAGES if archives_of(build, name)]
        check(len(addresses) == len(edition.fonts) and languages, '%s has fonts and a language: %s' % (build, languages))
    check(archives_of('CUSA10602-1.03', 'japanese') == ['ROBO.CPK', 'ROBO_PATCH.CPK', 'ROBO_PATCH2.CPK'], 'the Japanese archives')
    check(archives_of('CUSA18093-1.00', 'tchinese') == ['ROBO_CN.CPK', 'ROBO_TW.CPK'], 'Traditional Chinese is laid over Simplified Chinese')
    check(archives_of('CUSA18093-1.00', 'schinese') == ['ROBO_CN.CPK'], 'which is read alone')
    check(archives_of('CUSA10602-1.00', 'english') == [] and archives_of('CUSA19610-1.00', 'japanese') == [], 'no language a build does not have')

    for name, edition in (('Japan', glyphs.JAPANESE), ('Simplified Chinese', glyphs.SIMPLIFIED), ('Traditional Chinese', glyphs.TRADITIONAL)):
        for font_, textures in zip(edition.fonts, (2, 3 if edition is glyphs.JAPANESE else 2)):
            used = edition.free_row * glyphs.COLUMNS
            blob, page = plain_font(font_.cell_height, textures, used)
            made, records = glyphs.compose(blob, page, MARKED, font_.cell_height, edition.free_row)
            check(set(records) == set(MARKED) and len(made) == len(blob), name + ' gets every letter')
            atlas, whole = glyphs.Atlas(made, font_.cell_height), glyphs.apply_records(page, records)
            cells = [glyphs.record(whole, letter)[0] for letter in MARKED]
            check(len(set(cells)) == len(cells) and min(cells) > used, name + ' uses blank cells only')
            check(atlas.read(used) == box(4, 40, 4, 40), 'what was drawn there stays')
            for letter in MARKED:
                cell, width, _, top, height = glyphs.record(whole, letter)
                base = atlas.read(glyphs.record(whole, unicodedata.normalize('NFD', letter)[0])[0])
                drawn = atlas.read(cell)
                check(drawn and drawn != base and (width, top, height) == (28, 0, 0), '%s of %s has its mark and its letter\'s record' % (letter, name))
                moved = glyphs.lowered(whole, letter) - 7  # the plain letters are drawn 7 rows lower
                if letter in 'çÇ':
                    check(moved > 0 and all(drawn.get((x, y - moved), 0) >= value for (x, y), value in base.items()), '%s of %s is its letter, whole and on the line' % (letter, name))
                else:
                    check(max(y for _, y in drawn) + moved == max(y for _, y in base), '%s of %s stands on the line' % (letter, name))
    wide = markup.width('ab\u3042', {'a': 10, 'b': 12})
    check(wide == 22 + markup.FULL_WIDTH, 'ideographs and kana are counted: %d' % wide)


def shared_rules(folder):
    """The same texts for the launcher's reader of the values the game fills in."""
    texts = ['', 'none', '%d', '%05d of %-3d', '100%', '100%% sure', '%s: %.2f', '%5.1f%%', '%ld %lld %hx', '% d', '%', '%z', '%d%s%c', 'ação %u\n%X']
    lines = [text + '\x1f' + '\x1f'.join(markup.formats(text)) for text in texts]
    (folder / 'formats.txt').write_bytes('\x1e'.join(lines).encode('utf-8'))
    check(markup.formats('%05d of %-3d %%') == ['%05d', '%-3d', '%%'], 'formats')


SCENARIOS = (
    (101, 'the texts exported as UTF-8, with ids, context and what has to stay', exported_catalogs),
    (103, 'nothing changed: the same bytes, and no mod', nothing_changed),
    (104, 'changed texts imported in any order, built and read back', changed_and_read_back),
    (105, 'the letters of Brazilian Portuguese added to fonts that lack them', brazilian_letters),
    (115, 'values, markup, control characters and letters no font has', values_and_markup),
    (112, 'longer lines, other line breaks and other words than the glossary\'s are told', warnings_only),
    (119, 'repeated and unknown ids, an edited original', ids_and_order),
    (122, 'equal texts in different places', equal_texts),
    (124, 'other encodings, half characters, half files', broken_encodings),
    (125, 'the game updated after the export; one mod for two versions', another_version),
    (126, 'a complete mod, never written over other files', complete_mod),
    (129, 'the report of what is done', coverage),
    (130, 'the game\'s texts stay out of the repository and of the language folder', the_players_texts_stay_private),
    (166, 'the settings of a language', settings_of_a_language),
    (167, 'damaged text tables', damaged_tables),
    (207, 'where the game\'s files may be written', places_for_the_games_files),
    (208, 'the tools started in another folder', from_another_folder),
    (209, 'missing manifests, inventories, images and games', missing_files),
    (210, 'a build that fails leaves the earlier mod and nothing else', failing_builds),
    (211, 'these tests at once, again, in other places', runs_of_these_tests),
    (216, 'what the launcher\'s tests are told', facts_for_the_launcher),
    (244, 'the letters of the Japanese and Asian editions', every_edition),
)


def new_folder(given):
    """A folder that is new or empty and may hold the game's files; a temporary one when none is given."""
    if given:
        folder = Path(given).resolve()
        localize.keep_private(folder, 'the folder of these tests')
        if folder.exists() and any(folder.iterdir()):
            raise localize.Failed('the folder of these tests is not empty')
        folder.mkdir(parents=True, exist_ok=True)
        return folder
    parent = Path(tempfile.gettempdir()).resolve()
    if localize.inside(parent, ROOT):
        parent = ROOT / 'cache' / 'tests'
        parent.mkdir(parents=True, exist_ok=True)
    return Path(tempfile.mkdtemp(prefix='tsr-localization-', dir=str(parent)))


def run_scenarios(folder, scenarios):
    global world
    told, tables = facts(), glyphs.TABLES  # of the game's own letters, not of the made-up ones
    write_lines(folder / 'facts.txt', told)
    world = World(folder)
    world.told, world.tables = told, tables
    shared_rules(folder)
    for number, name, scenario in scenarios:
        checks_before, failures_before = checks, failures
        try:
            scenario()
        except Exception:
            check(False, traceback.format_exc().strip().replace('\n', '\n  '))
        done = checks - checks_before
        if not done:
            check(False, 'the scenario checked nothing')
        print('%-7s %d %s (%d)' % ('failed' if failures != failures_before else 'ok', number, name, done))
        sys.stdout.flush()
    result = ['checks %d' % checks, 'failed %d' % failures]
    for name in FOR_THE_LAUNCHER:
        manifest = folder / name / 'manifest.json'
        if manifest.is_file():
            result.append('made %s %s' % (name, hashlib.sha256(manifest.read_bytes()).hexdigest()))
    write_lines(folder / 'result.txt', result)
    print('localization tools: %d checks, %d failed' % (checks, failures))
    return 1 if failures else 0


def main():
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(encoding='utf-8', errors='replace')
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('folder', nargs='?')
    parser.add_argument('--only', default='')
    args = parser.parse_args()
    parts = (part.partition('=') for part in os.environ.get('TSR_TEST_ONLY', '').split(';'))
    wanted = {number for number in (args.only or ','.join(value for name, _, value in parts if name == 'localization_tests')).split(',') if number}
    scenarios = [scenario for scenario in SCENARIOS if not wanted or str(scenario[0]) in wanted]
    if wanted - {str(number) for number, _, _ in scenarios}:
        parser.error('no such scenario')
    try:
        folder = new_folder(args.folder)
    except (localize.Failed, OSError) as error:
        print(without_paths(str(error)))
        return 2
    try:
        return run_scenarios(folder, scenarios)
    finally:
        if not args.folder:
            shutil.rmtree(str(folder), ignore_errors=True)


if __name__ == '__main__':
    sys.exit(main())
