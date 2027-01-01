#!/usr/bin/env python3
"""tools/localization/ptbr.py on made-up games of every region, and defects put into its sources that these tests must see:

    python -I -B tests/ptbr_tests.py [FOLDER] [--only 201,230]
    python -I -B tests/ptbr_tests.py --read-log LOG

FOLDER has to be new or empty and keeps what tests/ptbr_tools_tests.cpp compares with the port's own code. The second form
prints what the tool reads in a log. Python 3.8 or newer, standard library only."""
import argparse
import contextlib
import csv
import functools
import hashlib
import io
import json
import os
import re
import shutil
import struct
import sys
import tempfile
import traceback
import unicodedata
import zlib
from collections import Counter, defaultdict
from pathlib import Path

THIS = Path(__file__).resolve()
ROOT = THIS.parents[1]
sys.path[:0] = [str(THIS.parent)]
import localization_tests as made_up  # noqa: E402  also puts the tools on the path
import batches  # noqa: E402
import catalog as cat  # noqa: E402
import context  # noqa: E402
import fmsb  # noqa: E402
import fonts  # noqa: E402
import formats  # noqa: E402
import game as game_files  # noqa: E402
import cpk  # noqa: E402
import glyphs  # noqa: E402
import inventory as inv  # noqa: E402
import knowledge as kn  # noqa: E402
import links as lk  # noqa: E402
import markup  # noqa: E402
import memory  # noqa: E402
import people  # noqa: E402
import planner  # noqa: E402
import plans  # noqa: E402
import port_texts  # noqa: E402
import ptbr  # noqa: E402
import quality  # noqa: E402
import readings  # noqa: E402
import rsc  # noqa: E402
import session  # noqa: E402
import storage  # noqa: E402
import size_report  # noqa: E402
import telemetry  # noqa: E402
import text_widths  # noqa: E402
import picture_pack  # noqa: E402
import visual  # noqa: E402

USA, USA_UPDATE, JAPAN, JAPAN_UPDATE, ASIA = 'CUSA19610-1.00', 'CUSA19610-1.01', 'CUSA10602-1.00', 'CUSA10602-1.03', 'CUSA18093-1.00'
STORY, NAMES, MESSAGES, TIPS, ARCHIVE, WEAPONS = context.STORY, context.NAMES, 'fms/sysmsg.fms', 'fms/tips.fms', context.ARCHIVE, 'fms/weaponname.fms'
COUNT, SHARED = 560, 557  # story texts, and the ones Japan has too
LOW = 52  # the last row of the eastern letters, with no room below for a cedilla
EVERY_ACCENT = ''.join(chr(code) for code in range(0xa1, 0x100))
COMMAND_NAMES = ('end', 'amsg_id', 'select_id', 'aname_id', 'caption_id', 'wait')
END, SAY, CHOOSE, NAME, CAPTION, WAIT = range(6)
PEOPLE = ('Hero One', 'Hero Two', '', 'Somebody')
PLAYED = tuple(people.PROTAGONISTS)
ROUTES = PLAYED + (people.ENDING,)
FIRST_LINE, LINES, SHARED_LINE = 300, 10, 299  # where the routes' texts are, and one that two routes show

SETTINGS = cat.read_json(ROOT / 'localization' / 'pt-BR' / 'language.json')

checks = failures = 0
sound = set()  # rules that hold without a defect


class Broken(Exception):
    """A rule of the tool does not hold."""


def want(passed, what):
    global checks
    checks += 1
    if not passed:
        raise Broken('line %d: %s' % (traceback.extract_stack(limit=2)[0].lineno, what))


# ----------------------------------------------------------------- a made-up game

def japanese_place(index):
    """Where Japan's story table has an English text; its last three are of the west alone."""
    return (index * 7 + 3) % SHARED if index < SHARED else -1


def story(language):
    texts = ['%s line %d of the story.' % (language, index) for index in range(COUNT)]
    texts[10] = '@c(14)' + language + '@/c has %d of %s'
    texts[11] = language + ' says it\nin two lines'
    texts[20] = texts[21] = language + ' twice'
    texts[50] = ''
    texts[100], texts[101] = language + ' yes', language + ' no'
    return texts


def japanese_story():
    texts = [''] * (SHARED + 1)
    for index, text in enumerate(story('\u7269\u8a9e')):
        if japanese_place(index) >= 0:
            texts[japanese_place(index)] = text
    texts[SHARED] = '\u65e5\u672c\u3060\u3051'
    return texts


def messages(language):
    return [language + ' continue', '', language + ' has %d', '@#(2) ' + language + ' back', language + ' %05d and %s']


def tips(language):
    return ['%s advice %d with @#(%d)' % (language, index, index) for index in range(4)]


def archive_texts():
    return ['English archive %d, part %d.' % (index // 3, index % 3) for index in range(6)]


def weapons(language):
    return [language + ' ' + name for name in ('blade', 'spear', 'bow')]


class Whole(int):
    """A number of the other kind a script has."""


def script(functions):
    """A compiled script: [(name, [(command, arguments)])]; a pair is the least and the most of a chance wait."""
    head, code = bytearray(struct.pack('<II', len(functions), 1) + bytes(8)), bytearray()
    start = rsc.HEADER + rsc.FUNCTION * len(functions)
    for name, steps in functions:
        entry = bytearray(rsc.FUNCTION)
        entry[:len(name)] = name.encode('shift_jis')
        struct.pack_into('<I', entry, 0xA0, start + len(code))
        head += entry
        for line, (command, *arguments) in enumerate(steps):
            held = bytearray()
            for value in arguments:
                if isinstance(value, str):
                    text = value.encode('shift_jis') + b'\0'
                    held += struct.pack('<I', rsc.TEXT) + text + bytes(-len(text) % 4)
                elif isinstance(value, tuple):
                    held += struct.pack('<I2i', rsc.BETWEEN, *value)
                else:
                    held += struct.pack('<Ii', rsc.WHOLE if isinstance(value, Whole) else rsc.NUMBER, value)
            code += struct.pack('<4I', command, 0, len(held), line) + held
    return bytes(head + code)


def command_list():
    entries = b''.join(name.encode().ljust(rsc.COMMAND_NAME, b'\0') + bytes(rsc.COMMAND_ENTRY - rsc.COMMAND_NAME) for name in COMMAND_NAMES)
    return struct.pack('<I', len(COMMAND_NAMES)) + bytes(rsc.HEADER - 4) + entries


def line_of(route, which=0):
    return FIRST_LINE + ROUTES.index(route) * LINES + which


def route_scripts(place, wait=3):
    """Two events of each protagonist and of the ending."""
    out = {}
    for number, route in enumerate(ROUTES):
        at, other = line_of(route), PLAYED[(number + 1) % len(PLAYED)]
        lines = [(SAY, place(at), 'PLAYER'), (SAY, place(at + 1), other), (SAY, place(at + 2), 'PLAYER'), (SAY, place(at + 3), 'mob01'), (SAY, place(at + 4), 'PLAYER'), (CHOOSE, place(at + 5))]
        if route in ('kurabe', 'gouto'):
            lines.append((SAY, place(SHARED_LINE), 'PLAYER'))
        out['RoundScript/%s00_01.rsc' % route.upper()] = script([('main', lines)])
        out['RoundScript/%s00_02.rsc' % route.upper()] = script([('main', [(SAY, place(at + 6), 'PLAYER'), (WAIT, wait), (SAY, place(at + 7), other)])])
    return out


def scripts(place=lambda index: index, wait=3):
    """Two story scenes, an empty script, a battle with its own command numbers, and the routes."""
    return dict(route_scripts(place, wait), **{
        'RoundScript/R01_ONE.rsc': script([('start', [(SAY, place(index), 'PLAYER') for index in range(12)] + [(CHOOSE, place(100)), (CHOOSE, place(101)), (WAIT, 3)]),
                                           ('finish', [(SAY, place(index), 'OTHER') for index in range(12, 20)] + [(END,)])]),
        'RoundScript/R02_TWO.rsc': script([('start', [(SAY, place(index), 'PLAYER') for index in range(20, 30)] + [(NAME, place(30)), (CAPTION, place(31))])]),
        'RoundScript/R03_EMPTY.rsc': bytes(rsc.HEADER),
        'BattleScript/B01.rsc': script([('wave', [(200, index) for index in range(540, 546)] + [(201, 550, 7, 8)])]),
    })


def name_shown(index):
    return index % 2 if index < 30 and index != 25 else -1


def story_facts(columns):
    """The rows of each text: 2 columns as Japan's first version has them, 3 as the west, 4 as the updates."""
    west = [(japanese_place(index), index, name_shown(index)) for index in range(COUNT)]
    if columns == 2:
        own = {place: row for place, *row in west if place >= 0}
        own[SHARED] = [9000, -1]
        return b''.join(struct.pack('<2i', *own[place]) for place in range(SHARED + 1))
    return b''.join(struct.pack('<%di' % columns, *(row if columns == 3 else (row[0], row[1], 0, row[2]))) for row in west)


def sound_table(name, column, kind, values):
    data = made_up.cpk._utf(name, [(column, kind, made_up.cpk.STORAGE_PERROW)], [{column: value} for value in values])
    return data[:8] + b'\0\1' + data[10:]


def voice_file():
    """Recordings of the routes' texts, named after who speaks and how."""
    names = []
    for number, route in enumerate(ROUTES):
        own = route if route in PLAYED else PLAYED[0]
        names += ['%06d%s' % (line_of(route, which), name) for which, name in ((0, own), (2, own + '-MN'), (4, PLAYED[(number + 2) % len(PLAYED)] + '-otona_COMM'))]
    cues = sound_table('CueNameTable', 'CueName', made_up.cpk.TYPE_STRING, names)
    return sound_table('Header', 'CueNameTable', made_up.cpk.TYPE_DATA, [cues])


def event_files():
    """The year of each protagonist's first event, the place of both, and the year of the first archive entry."""
    places = b''
    for number, route in enumerate(ROUTES):
        rows = [(1, 5 + number), (2, 5 + number)] + [(-1, -1)] * (context.ROUTE_EVENTS - 2)
        places += struct.pack('<i', number) + ('ROUND/%s00.ORB' % route.upper()).encode().ljust(context.ROUTE_NAME, b'\0') + b''.join(struct.pack('<2i', *row) for row in rows)
    years = b''.join(struct.pack('<4i', number, 1, 1900 + number, 0) for number in range(len(ROUTES)))
    archive = b''.join(struct.pack('<10i', number, 0, year, *[0] * 7) for number, year in enumerate((1985, -1)))
    return {'Other/RoundList.bin': places, 'Other/SavePlaceList.bin': years, 'Other/HistoryList.bin': archive}


TREE = b'ORB\0' + '\u85ac\u5e2b\u5bfa\u306e\u6728'.encode('shift_jis') + b'\0'


def video(*tags):
    return b''.join(tag.encode() + (8).to_bytes(4, 'big') + bytes(8) for tag in ('CRID',) + tags)


def texture_file(seed):
    """A small file the tools take for a picture; nothing here decodes it."""
    return b'FTEX' + bytes([seed]) * 60


class World:
    def __init__(self, folder):
        self.folder, self.runs = folder, 0
        self.prepared, self.updates, self.images = folder / 'prepared', folder / 'updates', folder / 'images'
        self.told = glyphs.TABLES
        self._draw_fonts()
        west = {'FMS/scripttext.fms': fmsb.build(story('English')), 'FMS/charaname.fms': fmsb.build(PEOPLE), 'FMS/sysmsg.fms': fmsb.build(messages('English')),
                'FMS/tips.fms': fmsb.build(tips('English')), 'FMS/buffname.fms': fmsb.build(['\u5f37\u5316', '\u4fee\u7406']), 'FMS/newtable.fms': fmsb.build(['Something new']),
                'BattleStageData/one.fms': fmsb.build(['label'])[:-8], 'BattleStageData/two.fms': fmsb.build(['Some words of a stage'])[:-8], 'Other/ScriptText.bin': story_facts(3), 'DramaScript/ScriptFormat.rsf': command_list(),
                'FMS/historylist.fms': fmsb.build(archive_texts()), 'FMS/weaponname.fms': fmsb.build(weapons('English')), 'Sound/voice.acb': voice_file(),
                'GUI/menu.ftx': texture_file(1), 'GUI/title.ftx': texture_file(2), 'Stage/place.ftx': texture_file(3), 'Movie/opening.usm': video('@SFV', '@SFV'),
                'Round/tree.orb': TREE, 'GUI/plan.mpd': bytes(range(256))}
        west.update(event_files())
        west.update(scripts())
        west.update(self.fonts['west'])
        self.write(USA, 'ROBO_US.CPK', west)
        for suffix, language in (('FR', 'French'), ('GE', 'German'), ('IT', 'Italian'), ('SP', 'Spanish')):
            self.write(USA, 'ROBO_%s.CPK' % suffix, {'FMS/sysmsg.fms': fmsb.build(messages(language)), 'GUI/menu.ftx': texture_file(ord(suffix[0])), 'GUI/title.ftx': texture_file(2)})
        self.newer = messages('English')
        self.newer[0] = 'English resume'
        self.newer.append('English message of the update')
        self.loose(USA_UPDATE, 'ROBO_PATCH_US.CPK', dict({'FMS/sysmsg.fms': fmsb.build(self.newer)}, **route_scripts(lambda index: index, (3, 9))), {'Shader/big.bin': 5000})
        japan = {'FMS/scripttext.fms': fmsb.build(japanese_story()), 'FMS/charaname.fms': fmsb.build(['\u4e00', '\u4e8c', '', '\u4e09']), 'FMS/tips.fms': fmsb.build(tips('\u52a9\u8a00')),
                 'FMS/sysmsg.fms': fmsb.build(messages('\u65e5\u672c')[:-1]), 'Other/ScriptText.bin': story_facts(2), 'DramaScript/ScriptFormat.rsf': command_list()}
        japan.update({'Round/tree.orb': TREE + b'\0', 'Round/east.orb': TREE + b'\1'})
        japan.update(scripts(japanese_place))
        japan.update(self.fonts['east'])
        self.write(JAPAN, 'ROBO.CPK', japan)

        def asia(language):
            return {'FMS/scripttext.fms': fmsb.build(story(language)), 'FMS/charaname.fms': fmsb.build(['\u7532', '\u4e59', '', '\u4e19']), 'FMS/tips.fms': fmsb.build(tips(language)),
                    'FMS/sysmsg.fms': fmsb.build(messages(language)), 'FMS/weaponname.fms': fmsb.build(weapons(language)), 'Other/ScriptText.bin': story_facts(3),
                    'DramaScript/ScriptFormat.rsf': command_list()}
        self.write(ASIA, 'ROBO_CN.CPK', dict(asia('\u7b80\u4f53'), **dict(scripts(), **self.fonts['east'])))
        self.write(ASIA, 'ROBO_TW.CPK', asia('\u7e41\u9ad4'))
        self.kept = made_up.contents(self.prepared), made_up.contents(self.updates)

    def _draw_fonts(self):
        west = [made_up.font(made_up.ABSENT), made_up.font(made_up.ABSENT), made_up.font('')]
        east = [made_up.font(EVERY_ACCENT, LOW), made_up.font(EVERY_ACCENT, LOW)]
        names = ('Other/Font.ftx', 'Other/FontBt.ftx', 'Other/FontDigi.ftx')
        self.fonts = {'west': {name: texture for name, (texture, _) in zip(names, west)}, 'east': {name: texture for name, (texture, _) in zip(names, east)}}
        self.drawn = {'west': west, 'east': east}
        marks = {}  # as in the game, the east has a long bar in place of the dashes
        for drawn, codes in ((west, (0x13, 0x14)), (east, (0x15,))):
            marks[id(drawn)] = bytearray(glyphs.PAGE_SIZE)
            for code in codes + (0x18, 0x19, 0x1c, 0x1d, 0x26):
                struct.pack_into('<HB', marks[id(drawn)], code * glyphs.RECORD_SIZE, 200 + code, 44 if code == 0x15 else 12)
        after, stride, tables = glyphs.WESTERN.punctuation_offset, 0x3000, {}
        for drawn, builds in ((west, ((USA, None), (USA_UPDATE, None))), (east, ((JAPAN, None), (ASIA, 'tchinese'), (ASIA, 'schinese')))):
            punctuation = marks[id(drawn)]
            addresses, image = tuple(0x100 + index * stride for index in range(len(drawn))), bytearray(0x100 + len(drawn) * stride)
            for at, (_, page) in zip(addresses, drawn):
                image[at:at + glyphs.PAGE_SIZE] = page
                image[at + after:at + after + glyphs.PAGE_SIZE] = punctuation
            edition = glyphs.Edition(tuple(glyphs.Font(game_files.sha256(page), game_files.sha256(bytes(punctuation)) if index < 2 else None, 56)
                                           for index, (_, page) in enumerate(drawn)), after, made_up.FREE_ROW)
            for key, language in builds:
                tables[key, language] = edition, addresses
                file = self.images / key / 'boot.bin'
                file.parent.mkdir(parents=True, exist_ok=True)
                file.write_bytes(b'TSRBOOT1' + struct.pack('<Q', len(image)) + image)
        self.tables = tables

    def write(self, key, name, files):
        made_up.World.write(self.prepared / game_files.build_of(key)['folder'] / name, files)

    def loose(self, key, name, files, left=(), updates=None):
        """An update's archive as tests/text_packs.cpp takes it out of a package. The result is its pack's name."""
        folder, data, entries = updates or self.updates, bytearray(game_files.Pack.MAGIC), []
        for path, blob in files.items():
            entries.append([path, 0, len(blob), len(blob), len(data)])
            data += blob
        entries += [[path, 0, size, size, None] for path, size in dict(left).items()]
        digest = game_files.sha256(bytes(data))
        pack = '%s-%s' % (name[:-4], digest[:16])
        storage.write(folder / 'archives' / (pack + '.bin'), bytes(data))
        cat.write_json(folder / 'archives' / (pack + '.json'), {'format': game_files.Pack.FORMAT, 'archive': name, 'bytes': len(data), 'sha256': digest, 'entries': entries})
        cat.write_json(folder / key / (name + '.json'), {'format': game_files.Pack.FORMAT, 'pack': pack})
        return pack

    def new(self, name):
        self.runs += 1
        return self.folder / 'runs' / ('%s-%03d' % (name, self.runs))

    def language(self):
        folder = self.new('language')
        cat.write_json(folder / 'language.json', dict(SETTINGS, released=False))
        terms = [{'id': source, 'source': source, 'translation': translation, 'category': 'interface', 'state': 'approved', 'why': 'made up'} for source, translation in (('advice', 'conselho'), ('zebra', 'zebra'))]
        sheets = [{'id': name, 'name': shown, 'kind': 'protagonist' if name in PLAYED else 'secondary'} for name, shown in people.NAMES.items()]
        for name, held in ((kn.GLOSSARY, {'terms': terms}), (kn.CHARACTERS, {'characters': sheets, 'relationships': []}), (kn.DECISIONS, {'decisions': []}), (kn.STORY, {'events': {}})):
            cat.write_json(folder / 'context' / name, dict({'format': 1}, **held))
        return folder

    def intact(self):
        return self.kept == (made_up.contents(self.prepared), made_up.contents(self.updates))


world = None


class Bench:
    """One output and one language folder, and the tool run on the made-up games with them. A second bench on the language
    folder of a first one is another session: it shares nothing else."""

    def __init__(self, prepared=None, updates=None, language=None):
        self.out, self.language, self.prepared, self.updates = world.new('out'), language or world.language(), prepared or world.prepared, updates or world.updates
        self.code, self.text = 0, ''

    def tool(self, *arguments, out=None, workers=1):
        """What it printed; `code` has its exit code."""
        printed, tables = io.StringIO(), glyphs.TABLES
        glyphs.TABLES = world.tables
        try:
            with contextlib.redirect_stdout(printed), contextlib.redirect_stderr(printed):
                self.code = ptbr.main([str(argument) for argument in arguments] + [
                    '--out', str(out or self.out), '--language', str(self.language), '--prepared', str(self.prepared), '--updates', str(self.updates),
                    '--images', str(world.images), '--mods', str(world.folder / 'mods'), '--workers', str(workers)])
        finally:
            glyphs.TABLES = tables
        self.text = printed.getvalue()
        return self.text

    def good(self, *arguments, **options):
        text = self.tool(*arguments, **options)
        want(self.code == 0, '%s failed: %s' % (' '.join(map(str, arguments)), text))
        return text

    def bad(self, *arguments, says='', **options):
        text = self.tool(*arguments, **options)
        want(self.code == 1 and 'FAIL' in text and says in text, '%s was not refused with "%s": %s' % (' '.join(map(str, arguments)), says, text))
        return text

    def read(self, name):
        return cat.read_json(self.out / name)

    def records(self):
        return inv.read_records(self.out)

    def translate(self, table, texts, state='translated', **more):
        """Puts translations by the English text into the language folder."""
        entries = {id_of(table, source): dict(text=text, state=state, **more) for source, text in texts.items()}
        held = cat.read_translations(self.language).get(table, {})
        cat.write_translations(self.language, table, dict(held, **entries))
        return entries

    def import_(self, entries, *more, batch='made-up'):
        return self.tool('batch', 'import', self.sheet_file({'format': 1, 'batch': batch, 'glossary': [], 'entries': entries}), *more)

    @staticmethod
    def sheet_file(sheet):
        file = world.new('sheet').with_suffix('.json')
        cat.write_json(file, sheet)
        return file

    def take(self, *arguments):
        """The sheet of the next unit."""
        text = self.good('batch', 'next', *arguments)
        return self.read('batches/%s.json' % json.loads(text[text.index('{'):text.rindex('}') + 1])['id'])

    def held(self):
        """{id: translation} of the language folder."""
        return {name: entry for entries in cat.read_translations(self.language).values() for name, entry in entries.items()}


def id_of(table, text, which=0):
    return cat.ids(table, [text] * (which + 1))[which]


def tree(folder, without=()):
    """{name: SHA-256} of a folder's files."""
    return {path.relative_to(folder).as_posix(): game_files.sha256(data) for path, data in made_up.contents(folder).items()
            if not path.relative_to(folder).as_posix().startswith(tuple(without))}


@functools.lru_cache(maxsize=None)
def shared():
    """An inventory many tests read; none may write in it."""
    bench = Bench()
    bench.good('inventory')
    return bench


# --------------------------------------------------------------- rules of the tool

def inventory_fields():
    records, total = shared().records(), shared().read('inventory.json')
    names = cat.ids(STORY, story('English'))
    one = records[names[0]]
    want(one['table'] == STORY and one['archive'] == 'ROBO_US.CPK' and one['source'] == story('English')[0] and one['encoding'] == 'UTF-8', 'where a text is')
    want(one['category'] == context.REMEMBRANCE and one['subcategory'] == 'dialogue' and one['event'] == 'roundscript/r01_one.rsc', 'what a text is')
    want(one['character'] == PEOPLE[0] and records[names[1]]['character'] == PEOPLE[1] and one['actor'] == 'PLAYER' and records[names[12]]['actor'] == 'OTHER', 'who says it')
    marked = records[names[10]]
    want(marked['formats'] == ['%d', '%s'] and marked['markup'] == ['@c(14)', '@/c'] and records[names[11]]['lines'] == 2, 'what a text has to keep')
    want(one['words'] == 5 and one['characters'] == len(one['source']) and one['bytes'] == len(one['source']) and len(one['sha256']) == 64, 'the measures')
    want(records[names[100]]['subcategory'] == 'choice' and records[names[31]]['subcategory'] == 'caption' and records[names[30]]['subcategory'] == 'name shown', 'the kinds')
    want(not records[names[550]]['uses'], 'a number of another battle command taken for a text')
    want(records[names[541]]['category'] == context.DESTRUCTION and records[names[541]]['event'] == 'battlescript/b01.rsc', 'a battle\'s text')
    want({record['category'] for record in records.values()} >= {context.SYSTEM, context.REMEMBRANCE, context.DESTRUCTION, context.PORT, context.UNKNOWN}, 'the categories')
    want(total['left_in_japanese_by_the_game'] == ['fms/buffname.fms'] and total['tables_without_words'] == ['battlestagedata/one.fms'] and total['unknown_tables'] == ['battlestagedata/two.fms'] and not total['unread_scripts'], 'what has no text')


def nothing_is_invented():
    records = shared().records()
    lost = records[id_of(STORY, story('English')[200])]
    want(lost['event'] == 'unknown' and not lost['uses'] and lost['actor'] == '', 'a text no script shows has a scene')
    silent = records[id_of(STORY, story('English')[25])]
    want(silent['character'] == 'unknown', 'a voice without a name has one')
    want(records[id_of('fms/newtable.fms', 'Something new')]['category'] == context.UNKNOWN, 'an unknown table has a category')


def offsets_are_the_files():
    data = fmsb.build(messages('English'))
    for index, text in enumerate(messages('English')):
        if text:
            place = next(p for p in shared().records()[id_of(MESSAGES, text)]['places'] if p[0] == USA)
            want(place[1] == index and data[place[2]:].startswith(text.encode() + b'\0'), 'the offset of message %d' % index)


def counts_are_right():
    total, records = shared().read('inventory.json'), shared().records()
    ours = {name for texts, table in ((story('English'), STORY), (PEOPLE, NAMES), (messages('English'), MESSAGES), (world.newer, MESSAGES), (tips('English'), TIPS),
                                      (['Something new'], 'fms/newtable.fms'), (archive_texts(), ARCHIVE), (weapons('English'), WEAPONS)) for name, text in zip(cat.ids(table, texts), texts) if text}
    want({name for name, record in records.items() if record['table'] != 'port'} == ours, 'the texts of the game')
    texts = [record['source'] for record in records.values()]
    want(total['records'] == len(records) and total['unique_texts'] == len(set(texts)) and total['duplicate_records'] == len(texts) - len(set(texts)), 'the counts')
    want(total['words'] == sum(inv.words(text) for text in texts) and total['characters'] == sum(len(markup.visible(text)) if r['table'] != 'port' else len(text)
                                                                                               for r, text in ((r, r['source']) for r in records.values())), 'words and characters')
    want(sum(total['categories'].values()) == len(records) == sum(total['states'].values()), 'the sums')
    want(total['only_in_some_versions'] == 3, 'the texts of one version alone')  # one was changed, one is new


def ids_follow_the_text():
    want(cat.ids(TIPS, ['a', 'b', 'a']) == ['tips-ca978112ca-0', 'tips-3e23e81600-0', 'tips-ca978112ca-1'], 'the ids')
    record = shared().records()[id_of(MESSAGES, 'English has %d')]
    want([place[0] for place in record['places']] == [USA, USA_UPDATE] and [place[1] for place in record['places']] == [2, 2], 'the places in two versions')
    want(shared().records()[id_of(MESSAGES, 'English resume')]['places'][0][0] == USA_UPDATE, 'the text of the update')


def absent_versions_are_named():
    text = shared().text
    for key in inv.builds():
        want(('skipped: %s %s' % (inv.REGIONS[key.partition('-')[0]], key) in text) == (key not in (USA, USA_UPDATE, JAPAN, ASIA)), key)
    want(set(shared().read('inventory.json')['builds_absent']) == set(inv.builds()) - {USA, USA_UPDATE, JAPAN, ASIA}, 'the versions not read')
    nothing = Bench(world.new('nothing'))
    nothing.bad('inventory', says='no USA or European version')


def runs_are_the_same():
    first, second = Bench(), Bench()
    for bench in (first, second):
        for command in ('inventory', 'parity', 'coverage', 'missing', 'duplicates', 'batch', 'batches', 'characters', 'glossary', 'continuity'):
            bench.good(command)
    want(tree(first.out, ('scans',)) == tree(second.out, ('scans',)), 'two runs differ')
    before = tree(first.out)
    want('5 scans from the cache' in first.good('extract'), 'the second run reads everything again: ' + first.text)
    first.good('inventory')
    want(tree(first.out, ('scans',)) == {name: value for name, value in before.items() if not name.startswith('scans')}, 'the cache changes the inventory')


def together_or_one_by_one():
    alone, together = Bench(), Bench()
    alone.good('inventory')
    together.good('inventory', workers=3)
    want(tree(alone.out, ('scans',)) == tree(together.out, ('scans',)), 'several workers find something else')


def cache_follows_the_game():
    prepared = world.new('prepared')
    shutil.copytree(str(world.prepared), str(prepared))
    bench = Bench(prepared)
    bench.good('inventory')
    archive = prepared / USA / 'ROBO_US.CPK'
    archive.write_bytes(archive.read_bytes().replace(b'\0' + b'English continue\0', b'\0' + b'English begin   \0'))
    bench.good('inventory')
    want(any(record['source'].startswith('English begin') for record in bench.records().values()), 'the cache hides a changed game')
    scan = next((bench.out / 'scans').glob('*.json.gz'))
    scan.write_bytes(scan.read_bytes()[:100])
    before = tree(bench.out, ('scans',))
    bench.good('inventory')
    want(tree(bench.out, ('scans',)) == before, 'a cut cache is used')


def damaged_games_are_told():
    prepared = world.new('prepared')
    shutil.copytree(str(world.prepared), str(prepared))
    archive = prepared / USA / 'ROBO_US.CPK'
    made_up.World.write(archive, {'FMS/scripttext.fms': fmsb.build(story('English')), 'Other/ScriptText.bin': story_facts(3)[:-4], 'DramaScript/ScriptFormat.rsf': command_list(),
                                  'RoundScript/R01.rsc': scripts()['RoundScript/R01_ONE.rsc'][:-6]})
    bench = Bench(prepared)
    bench.bad('inventory', says='%s roundscript/r01.rsc cannot be read' % USA)
    archive.write_bytes(archive.read_bytes()[:0x900])
    want('skipped: USA %s' % USA in bench.tool('inventory'), 'a cut archive: ' + bench.text)


def round_trips():
    bench = Bench()
    bench.good('roundtrip')
    rows = bench.read('roundtrip.json')['tables']
    want(len(rows) >= 15 and all(row['identical'] and row['only_the_chosen_text_changed'] for row in rows), 'the tables')
    for table in (story('English'), tips('English'), ['', 'x', ''], ['a' * 5000]):
        data = fmsb.build(table)
        want(inv.round_trip(data, table) == (True, True) and fmsb.parse(data) == table, 'a table and back')
    want(inv.round_trip(fmsb.build(['a', 'b']) + b'x', ['a', 'b'])[0] is False, 'another file passes for the same')
    for share in (0.10, 0.25, 0.50, 1.00):
        longer = [batches.longer(text, share) if text else '' for text in story('English')]
        want(fmsb.parse(fmsb.build(longer)) == longer and all(markup.formats(a) == markup.formats(b) and markup.markup(a) == markup.markup(b)
                                                             for a, b in zip(story('English'), longer)), 'texts longer by %d %%' % (share * 100))


def regions_are_linked():
    bench = Bench()
    bench.translate(STORY, {story('English')[index]: 'T%d %s' % (index, ' '.join(markup.formats(story('English')[index]) + markup.markup(story('English')[index])))
                            for index in range(0, 12) if index != 11})
    bench.good('parity', '--write')
    everything = bench.read('sources/sources-japanese.json')['tables']
    english, japanese = cat.ids(STORY, story('English')), cat.ids(STORY, japanese_story())
    for index in (0, 7, 10, 21, 300, SHARED - 1):
        want(everything[STORY].get(japanese[japanese_place(index)]) == english[index], 'the Japanese text of story text %d' % index)
    want(japanese[SHARED] not in everything[STORY], 'a text Japan alone has was given an English one')
    want(all(english[index] not in everything[STORY].values() for index in range(SHARED, COUNT)), 'a text of the west alone was given a Japanese one')
    want(MESSAGES not in everything, 'tables of other sizes were linked by position')
    want(len(everything[TIPS]) == 4, 'tables that are the same in every way but the words')
    for language, prefix in (('tchinese', '\u7e41\u9ad4'), ('schinese', '\u7b80\u4f53')):
        linked, native = bench.read('sources/sources-%s.json' % language)['tables'][STORY], cat.ids(STORY, story(prefix))
        want(all(linked.get(native[index]) == english[index] for index in (0, 40, COUNT - 1)), 'the texts of ' + language)
    kept = cat.read_json(bench.language / 'sources' / 'sources-japanese.json')['tables']
    want(set(kept) == {STORY} and set(kept[STORY].values()) == {english[index] for index in range(11)}, 'the hashes the port needs')
    rows = {(row['build'], row['table']): row for row in bench.read('parity.json')['tables']}
    want(rows[JAPAN, MESSAGES]['linked'] == 0 and rows[JAPAN, STORY]['texts'] == rows[JAPAN, STORY]['linked'] + 1, 'the report')


def disputed_texts_are_left_out():
    english, native = ['A', 'B', 'C'], ['x', 'y', 'z']
    official = [(0, 10, None), (1, 11, None), (2, 12, None)]
    links, against = context.story_links(english, native, official, [(None, 10, None), (None, 11, None), (None, 12, None)], {0: 0, 1: 2})
    want(set(against) == {1} and links == {0: (0, context.OFFICIAL), 2: (2, context.OFFICIAL)}, 'two sources that disagree')
    want(context.story_links(english, native, None, None, {1: 1}) == ({1: (1, context.CONTEXT)}, {}), 'a scene alone')
    for other in (['x', 'y'], ['x', '', 'z'], ['x', 'y %d', 'z']):
        want(not context.table_links(english, other)[0], 'tables that differ were linked')
    want({how for _, how in context.table_links(english, native)[0].values()} == {context.CONTEXT}, 'the place alone was taken for a proof')
    want(context.table_links(['a %d', 'b', '@#(1) c'], ['x %d', 'y', '@#(1) z'])[0] == {index: (index, context.STRUCTURE) for index in range(3)}, 'marks that show another order')


def batches_are_whole():
    records = shared().records()
    held = {name: record for name, record in records.items() if record['table'] != 'port'}
    plan = batches.plan(held, 20, 2500)
    want(sorted(record['id'] for batch in plan for record in batch['records']) == sorted(held), 'texts in no batch or in two')
    want(all(len(batch['records']) <= 20 and len({(r['category'], r['table']) for r in batch['records']}) == 1 for batch in plan), 'the limits')
    scene = [record['id'] for batch in plan for record in batch['records'] if record['event'] == 'roundscript/r01_one.rsc' and record['uses'][0]['function'] == 'start']
    want(scene == [name for name in cat.ids(STORY, story('English'))[:12] + cat.ids(STORY, story('English'))[100:102]], 'a conversation is out of order')
    where = {record['id']: batch['id'] for batch in plan for record in batch['records']}
    want(len({where[name] for name in scene}) == 1, 'a conversation was split')
    want([batch['id'] for batch in batches.plan(held, 20, 2500)] == [batch['id'] for batch in plan], 'the plan changes')
    done = {name: dict(record, state='reviewed') for name, record in held.items()}
    want([[r['id'] for r in batch['records']] for batch in batches.plan(done, 20, 2500)] == [[r['id'] for r in batch['records']] for batch in plan], 'finished work moves batches')
    want(len(batches.plan(held, 1, 1)) == len(held) and max(len(b['records']) for b in batches.plan(held, 500, 100, 60)) < 20, 'small limits')
    want({r['event'] for r in batches.chosen(records, event='R02').values()} == {'roundscript/r02_two.rsc'}, 'by scene')
    want({r['character'] for r in batches.chosen(records, character=PEOPLE[1]).values()} == {PEOPLE[1]}, 'by character')
    want({r['category'] for r in batches.chosen(records, category='destruction').values()} == {context.DESTRUCTION}, 'by category')


def batches_go_on():
    bench = Bench()
    bench.good('batch', 'plan', '--table', 'tips')
    manifest = bench.read('batches/manifest.json')
    want(manifest['total'] == 1 and manifest['next'] == 'T01-system-tips-0001' and manifest['units'][0]['records'] == 4, 'the plan')
    one = manifest['units'][0]
    want(one['glossary'] == ['advice'] and one['estimated_input_tokens'] > 0 and one['pending'] == 4 and one['state'] == 'pending' and one['batch'] == 'PTBR-T01', 'the manifest')
    want('"id": "T01-system-tips-0001"' in bench.good('batch', 'next', '--table', 'tips'), 'the next batch')
    bench.bad('batch', 'next', '--table', 'tips', says='already taken')
    sheet = bench.read('batches/T01-system-tips-0001.json')
    want([entry['source'] for entry in sheet['entries']] == tips('English') and not any('state' in entry for entry in sheet['entries']) and sheet['left_out_when']['state'] == 'pending', 'the sheet')
    want(sheet['scenes'][0]['before'] == [] == sheet['scenes'][0]['after'], 'lines of the unit are told twice')
    small = Bench()
    small.good('batch', 'take', 'T01-system-tips-r2-0002', '--table', 'tips', '--records', '2')
    part = small.read('batches/T01-system-tips-r2-0002.json')
    want([line['source'] for line in part['scenes'][0]['before']] == tips('English')[:2] and part['scenes'][0]['after'] == [], 'what stands around the texts of a unit')
    for number, entry in enumerate(sheet['entries'][:3]):
        entry['translation'] = 'Orienta\u00e7\u00e3o %d com @#(%d)' % (number, number)
    file = world.new('sheet').with_suffix('.json')
    cat.write_json(file, sheet)
    bench.good('batch', 'import', file)
    bench.good('progress', '--table', 'tips')
    manifest = bench.read('batches/manifest.json')
    want(manifest['units'][0]['pending'] == 1 and manifest['units'][0]['state'] == 'started' and manifest['next'] == 'T01-system-tips-0001', 'a batch that was begun')
    sheet['entries'][3]['translation'] = 'Orienta\u00e7\u00e3o 3 com @#(3)'
    cat.write_json(file, sheet)
    bench.good('batch', 'import', file)
    bench.good('progress', '--table', 'tips')
    want(bench.read('progress.json')['done'] == 1 and bench.read('progress.json')['next'] is None, 'a finished batch')
    bench.bad('batch', 'next', '--table', 'tips', says='every unit is done')
    bench.bad('batch', 'take', 'T01-system-tips-0009', says='no unit')


def entry_for(source, text, table=TIPS, **more):
    return dict({'id': id_of(table, source), 'table': table, 'source': source, 'translation': text}, **more)


def errors_import_nothing():
    bench, good = Bench(), entry_for(tips('English')[0], 'Conselho @#(0)')
    for bad in (entry_for(tips('English')[1], 'Sem o bot\u00e3o'), entry_for(messages('English')[2], 'tem %s', MESSAGES), entry_for(messages('English')[4], '%s e %05d', MESSAGES),
                entry_for(tips('English')[1], 'Letra \u0416 @#(1)'), entry_for(tips('English')[1], 'x @#(1)', state='someday'), entry_for(tips('English')[1], '', state='reviewed'),
                dict(entry_for(tips('English')[1], 'x @#(1)'), source='another text'), dict(entry_for(tips('English')[1], 'x @#(1)'), id='tips-0000000000-0'),
                entry_for(tips('English')[1], 'a\tb @#(1)')):
        text = bench.import_([good, bad])
        want(bench.code == 1 and 'nothing was imported' in text, 'taken: %s' % bad)
        want(not cat.read_translations(bench.language), 'a refused sheet left a part of it')


def imports_keep_history():
    bench, source = Bench(), tips('English')[0]
    name = id_of(TIPS, source)
    bench.import_([entry_for(source, unicodedata.normalize('NFD', 'Orienta\u00e7\u00e3o @#(0)'))])
    want(bench.code == 0 and cat.read_translations(bench.language)[TIPS] == {name: {'text': 'Orienta\u00e7\u00e3o @#(0)', 'state': 'translated'}}, 'accents as the fonts have them')
    want(not (bench.language / 'history').exists(), 'a first translation has a history')
    bench.import_([entry_for(source, 'Conselho @#(0)', state='reviewed')])
    want((bench.language / 'history' / 'tips.json').is_file(), 'the earlier translation is gone')
    want(cat.read_json(bench.language / 'history' / 'tips.json')['entries'][name] == [{'text': 'Orienta\u00e7\u00e3o @#(0)', 'state': 'translated'}], 'the earlier translation')
    bench.import_([entry_for(source, 'Conselho @#(0)', state='approved')])
    want(bench.held()[name]['state'] == 'approved' and len(cat.read_json(bench.language / 'history' / 'tips.json')['entries'][name]) == 1, 'the same words are kept again for another state')
    bench.import_([entry_for(tips('English')[1], '', state='ignored')])
    held = cat.read_translations(bench.language)[TIPS]
    want(held[name]['text'] == 'Conselho @#(0)' and held[id_of(TIPS, tips('English')[1])]['state'] == 'ignored', 'the state of a text to leave alone')


def work_is_never_lost():
    bench = Bench()
    bench.translate(TIPS, {tips('English')[0]: 'Conselho @#(0)'}, 'validated', builds={USA_UPDATE: 'Dica @#(0)'})
    bench.translate(TIPS, {'A text no version has': 'Antigo'})
    before = tree(bench.language)
    for command in ('inventory', 'extract', 'validate', 'coverage', 'parity', 'batch', 'progress', 'missing', 'duplicates', 'roundtrip', 'conflicts', 'batches', 'characters', 'glossary'):
        bench.good(command, '--fresh')
    bench.good('quality')  # the text may be of a version that is not here
    every, inv.builds = inv.builds, lambda: [USA, USA_UPDATE]
    try:
        bench.bad('quality', says='broken rules')
    finally:
        inv.builds = every
    bench.good('review')
    want(tree(bench.language) == before, 'reading the game again changes the translations')
    bench.good('batch', 'next', '--table', 'tips')
    entry = bench.read('batches/T01-system-tips-0001.json')['entries'][0]
    want(entry['translation'] == 'Conselho @#(0)' and entry['state'] == 'validated', 'a sheet without the work there is')
    bench.import_([dict(entry, translation='Conselhos @#(0)')])
    want(cat.read_translations(bench.language)[TIPS][entry['id']]['builds'] == {USA_UPDATE: 'Dica @#(0)'}, 'the text of one version was lost')


def changed_sources_are_told():
    bench = Bench()
    entry = bench.translate(TIPS, {'A text the game had once': 'Antigo'})
    bench.good('validate')
    want([row[1] for row in bench.read('validation.json')['differences'] if row[0] in entry] == ['absent'], 'a text that is gone: ' + bench.text)
    bench.good('validate', '--mark-stale')
    want(next(iter(cat.read_translations(bench.language)[TIPS].values()))['state'] == 'translated', 'marked while versions are missing')
    bench.good('validate', '--mark-stale', '--build', USA)
    want(next(iter(cat.read_translations(bench.language)[TIPS].values()))['state'] == 'translated', 'marked after reading one version')
    every, inv.builds = inv.builds, lambda: [USA, USA_UPDATE]
    try:
        bench.good('validate', '--mark-stale')
    finally:
        inv.builds = every
    want(cat.read_translations(bench.language)[TIPS] == {next(iter(entry)): {'text': 'Antigo', 'state': 'stale'}}, 'a text no version has is kept and marked')


def translations_are_checked():
    bench = Bench()
    bench.translate(TIPS, {tips('English')[0]: 'Conselho @#(0)'})
    bench.good('validate')
    for source, text, table, code in ((messages('English')[2], 'tem %s', MESSAGES, 'format'), (tips('English')[1], 'Sem', TIPS, 'markup'), (tips('English')[1], '\u0416 @#(1)', TIPS, 'glyph'),
                                      (tips('English')[1], '@i x @#(1)', TIPS, 'markup'), (tips('English')[1], 'x@ @#(1)', TIPS, 'markup'), (tips('English')[1], 'a\x07 @#(1)', TIPS, 'control')):
        broken = Bench()
        broken.translate(table, {source: text})
        broken.bad('validate', says='[%s]' % code)
        want([row[1] for row in broken.read('validation.json')['proven']][0] == code, 'the proven problem')
        want(text not in broken.text, 'the text is printed')
    wide = Bench()
    wide.translate(TIPS, {tips('English')[0]: 'Um conselho muito, muito longo mesmo @#(0)'})
    wide.good('validate')
    want([row[1] for row in wide.read('validation.json')['estimated']] == ['width', 'bytes'], 'an estimate is not told as one')
    want(not wide.read('validation.json')['proven'] and [row[1] for row in wide.read('validation.json')['differences']] == [], 'an estimate is told as something else')
    own = tips('English')
    for text, codes in (('A\n' * (max(line.count('\n') for line in own) + 1) + '@#(0)', ['lines']), ('i' * max(map(len, own)) + ' @#(0)', ['width', 'bytes'])):
        large = Bench()
        large.translate(TIPS, {own[0]: text})
        large.good('validate')
        want([row[1] for row in large.read('validation.json')['estimated']] == codes, 'told of a large text: %s' % large.read('validation.json')['estimated'])
    growth = wide.read('growth.json')['tables'][TIPS]
    want(growth['+0%'] == 0 and growth['+100%'] == 4 and growth['+10%'] <= growth['+25%'] <= growth['+50%'] <= growth['+100%'], 'the growth')
    held = cat.read_translations(wide.language)[TIPS]
    want(next(iter(held.values()))['text'].endswith('longo mesmo @#(0)'), 'a long text was cut')


def reports_add_up():
    bench = Bench()
    bench.translate(TIPS, {tips('English')[0]: 'Conselho @#(0)'})
    bench.translate(STORY, {story('English')[20]: 'Duas'})
    second = cat.read_translations(bench.language)[STORY]
    second[id_of(STORY, story('English')[21], 1)] = {'text': 'Outra', 'state': 'translated'}
    cat.write_translations(bench.language, STORY, second)
    bench.good('coverage')
    tables = bench.read('coverage.json')['tables']
    rows = {row['table']: row for row in tables}
    want(rows[TIPS]['covered'] == 25.0 and rows[TIPS]['records'] == 4 and rows[TIPS]['states'] == {'translated': 1, 'pending': 3}, 'the coverage')
    bench.good('missing')
    missing = {row['id'] for row in bench.read('missing.json')['records']}
    want(id_of(TIPS, tips('English')[0]) not in missing and len(missing) == sum(row['records'] for row in tables) - 3, 'what is missing')
    bench.good('duplicates')
    groups = bench.read('duplicates.json')['groups']
    want([(group['count'], group['different_translations']) for group in groups if id_of(STORY, story('English')[20]) in group['ids']] == [(2, True)], 'equal texts')
    for name in ('coverage.json', 'missing.json', 'duplicates.json', 'coverage.md'):
        want('Conselho' not in (bench.out / name).read_text(encoding='utf-8') and 'of the story' not in (bench.out / name).read_text(encoding='utf-8'), 'a text in ' + name)


def fonts_are_completed():
    bench = Bench()
    bench.good('fonts')
    report = bench.read('fonts.json')
    rows = {(row['build'], row['language'], row['font']): row for row in report['fonts']}
    want(sorted(rows[USA, 'english', 'font']['missing']) == sorted(made_up.ABSENT) and not rows[USA, 'english', 'fontdigi']['missing'], 'what the western fonts lack')
    want(sorted(rows[JAPAN, 'japanese', 'font']['missing']) == sorted(fonts.LETTERS) and (ASIA, 'schinese', 'fontbt') in rows, 'what the eastern fonts lack')
    want(all(not row['blank_after'] and not row['problem'] and row['added'] == len(row['missing']) for row in rows.values()), 'letters are still missing')
    want(all(letter in fonts.LETTERS for letter in 'áàâãéêëíóôõúüçÁÀÂÃÉÊÍÓÔÕÚÜÇºª'), 'the letters of the language')
    pictures = sorted((bench.out / 'fonts').glob('*.png'))
    want(len(pictures) == 2 * 2 + 2 + 4, '%d pictures' % len(pictures))
    for picture in pictures:
        data = picture.read_bytes()
        width, height = struct.unpack_from('>II', data, 16)
        rows_of = zlib.decompress(data[data.index(b'IDAT') + 4:data.index(b'IEND') - 8])
        want(data[:8] == b'\x89PNG\r\n\x1a\n' and len(rows_of) == height * (width + 1) and max(rows_of) > 100, 'the picture ' + picture.name)


def letters_look_right():
    bench = Bench()
    bench.good('fonts')
    report = bench.read('fonts.json')
    want([row['looks_wrong'] for row in report['fonts']] == [[]] * len(report['fonts']), 'the pictures of the letters')
    want(report['punctuation_missing'] == {name: [] for name in report['punctuation_missing']} and len(report['punctuation_missing']) == 5, 'marks no font can write')
    want(report['punctuation_lent'][USA + ' english'] == [] and report['punctuation_lent'][JAPAN + ' japanese'] == ['\u2013', '\u2014'], 'the dashes the east borrows')
    image = world.images / JAPAN / 'boot.bin'
    tables, glyphs.TABLES = glyphs.TABLES, world.tables
    try:
        lent, own = (glyphs.punctuation(image, JAPAN, 'japanese', lent=given) for given in (True, False))
    finally:
        glyphs.TABLES = tables
    want('\u2013' not in own and '\u2014' not in own and (lent['\u2013'], lent['\u2014']) == (20, 44), 'a dash as wide as the mark it borrows')


def fonts_are_looked_at_once():
    bench = Bench()
    bench.good('fonts')
    report, looked, fonts.check = bench.read('fonts.json'), fonts.check, broken_disk
    try:
        bench.good('fonts')
        want(bench.read('fonts.json') == report, 'the same fonts give another report')
        next((bench.out / 'fonts').glob('%s-*.png' % JAPAN)).unlink()
        want(bench.tool('fonts') and bench.code == 1, 'a picture that is gone is not made again')
        bench.tool('fonts', '--fresh')
        want(bench.code == 1, 'nothing is looked at again')
    finally:
        fonts.check = looked
    bench.good('fonts')
    want(bench.read('fonts.json') == report and len(list((bench.out / 'fonts').glob('*.png'))) == 10, 'the pictures after that')


def letters_for_the_port():
    """The composed letters of both kinds of font, for the port to make the same bytes."""
    lines = []
    crowded = made_up.font(EVERY_ACCENT, 50, 6)  # neither below nor above
    for name, (blob, page) in (('west', world.drawn['west'][0]), ('east', world.drawn['east'][0]), ('crowded', crowded)):
        letters = sorted(set(fonts.LETTERS))
        texture, records = glyphs.compose(blob, page, letters, 56, made_up.FREE_ROW)
        want(set(records) == {letter for letter in letters if not glyphs.has(page, letter)}, 'the letters added to ' + name)
        for suffix, data in (('texture', blob), ('page', page), ('expected', texture)):
            (world.folder / 'port' / ('%s.%s' % (name, suffix))).write_bytes(data)
        lines += ['font %s 56 %d' % (name, made_up.FREE_ROW)]
        lines += ['letter %s %d %s' % (name, ord(letter), (records[letter].hex() if letter in records else '-')) for letter in letters]
    made_up.write_lines(world.folder / 'port' / 'letters.txt', lines)


def rules_for_the_port():
    """Translations with the verdict of these tools, for the port to reach the same one."""
    source = '@c(14)Take@/c %d of %s'
    pairs = [(source, text) for text in ('@c(14)Pegue@/c %d de %s', '@c(14)Pegue@/c %s de %d', 'Pegue %d de %s', '@c(14)Pegue %d de %s', '@c(14)Pegue@/c %d', '@i@c(14)Pegue@/c %d@/i de %s',
                                          '@c(15)Pegue@/c %d de %s', '@c(14)Pegue@/c %d de %s @', '@c(14)Pegue@/c %d de %s\x01', '@/c@c(14)Pegue %d de %s')]
    pairs += [('100%% of it', '100%% disso'), ('100%% of it', '100% disso'), ('@#(2) back', '@#(2) voltar'), ('@#(2) back', '@#(3) voltar'), ('Line', 'Uma\nlinha'), ('%05d', '%5d')]
    lines = ['%s %s %s' % ('refused' if any(level == markup.ERROR for level, _, _ in markup.check(a, b)) else 'taken', a.encode().hex(), b.encode().hex()) for a, b in pairs]
    want({line.split()[0] for line in lines} == {'refused', 'taken'}, 'the verdicts')
    texts = story('English')[:24] + ['', 'ação']
    lines += ['id %s %s' % (name, text.encode('utf-8').hex() or '-') for name, text in zip(cat.ids(STORY, texts), texts)]
    made_up.write_lines(world.folder / 'port' / 'rules.txt', lines)


def language_for_the_port():
    """A language folder as the tool leaves it, for the port to load."""
    bench = Bench()
    bench.import_([entry_for(text, 'Orienta\u00e7\u00e3o @#(%d)' % number) for number, text in enumerate(tips('English'))])
    want(bench.code == 0, bench.text)
    bench.good('parity', '--write')
    want({path.name for path in (bench.language / 'sources').iterdir()} == {'sources-japanese.json', 'sources-tchinese.json', 'sources-schinese.json', 'owners.json'}, 'the hashes of every language')
    cat.write_json(bench.language / 'language.json', SETTINGS)
    shutil.copytree(str(bench.language), str(world.folder / 'port' / 'language'))


def pictures_are_listed():
    bench = Bench()
    bench.good('visual')
    rows = {row['path']: row for row in bench.read('visual.json')['pictures'][USA]}
    want(rows['gui/menu.ftx']['evidence'] == visual.CERTAIN and rows['gui/title.ftx']['evidence'] == visual.LIKELY and rows['stage/place.ftx']['evidence'] == visual.UNKNOWN, 'the evidence')
    want(rows['gui/title.ftx']['letters_only'] and not rows['gui/menu.ftx']['letters_only'] and 'other/font.ftx' not in rows, 'what the port works on too')


def pictures_are_patched():
    folder = world.new('visual')
    old = bytes(range(256)) * 8
    new = old[:512] + bytes(16) + old[528:]
    file = folder / 'gui-menu.pic'
    visual.write_visual(file, 'GUI/Menu.ftx', [(picture_pack.OWN_ICONS, old, new)])
    data = file.read_bytes()
    path, targets = picture_pack.read(data)
    want(path == 'gui/menu.ftx' and [(t['size'], t['before'], t['after'], t['blocks']) for t in targets] == [(len(old), zlib.crc32(old), zlib.crc32(new), [(512, bytes(16))])], 'the pack')
    want(picture_pack.apply(targets[0], old) == new and len(data) < 110 and old[:64] not in data, 'the pack has the game\'s picture')
    other = old[::-1]
    visual.write_visual(file, 'gui/menu.ftx', [(picture_pack.OWN_ICONS, other, bytes(16) + other[16:]), (picture_pack.XBOX_ICONS, old, bytes(32) + old[32:])])
    held = picture_pack.read(file.read_bytes())[1]
    want([(t['icons'], t['before']) for t in held] == [(0, zlib.crc32(old)), (0, zlib.crc32(other)), (1, zlib.crc32(old))], 'the other versions stay')
    for wrong in (other, old[:-1], old + b'x'):
        with contextlib.suppress(picture_pack.PackError):
            picture_pack.apply(targets[0], wrong)
            want(False, 'a picture of another version was redrawn')
    for damaged in (data[:-1], b'x' + data[1:], data[:20] + bytes([data[20] ^ 255]) + data[21:], data[:12] + bytes(4) + data[16:]):
        with contextlib.suppress(picture_pack.PackError):
            picture_pack.read(damaged)
            want(False, 'a damaged pack was read')
    for path, other in (('gui/title.mbs', new), ('other/font.ftx', new), ('gui/menu.ftx', old), ('gui/menu.ftx', new + b'x')):
        with contextlib.suppress(game_files.GameError):
            visual.write_visual(folder / 'refused.pic', path, [(picture_pack.OWN_ICONS, old, other)])
            want(False, 'taken: ' + path)
    want(not (folder / 'refused.pic').exists(), 'a refused patch was written')


def pictures_are_decided():
    bench, empty = Bench(), {'why': {'letters': 'letters of the scenery'}, 'pictures': [], 'videos': []}
    places = [(build, folder) for build in inv.builds() for folder in inv.place_of(build, {}, world.updates, world.prepared)[0]]
    paths = sorted({path for build, folder in places for path in visual.undecided(empty, build, folder)})
    want(len(paths) > 1, 'the made-up games have no pictures')
    where = defaultdict(set)
    for build, folder in places:
        for name, held in visual.pictures_in(build, folder).items():
            for path in held:
                where[path].add('%s/%s' % (build, name))
    row = lambda path, **more: dict({'at': {path + '#0': sorted(where[path])}, 'state': 'no words'}, **more)
    file, packs = bench.language / 'context' / 'PICTURES.json', bench.language / 'visual'

    def listed(rows):
        cat.write_json(file, dict(empty, pictures=rows))
        return visual.inventory(bench.language)

    known = listed([row(path) for path in paths])
    want(not any(visual.undecided(known, build, folder) for build, folder in places), 'a decided picture is asked about')
    want('%d pictures and 0 videos decided' % len(paths) in bench.good('visual'), 'the decisions are not told')
    decided = Counter(build for held in where.values() for build in {name.partition('/')[0] for name in held})
    want(bench.read('visual.json')['decided'] == {build: {'no words': count} for build, count in decided.items()}, 'the decisions of each version')
    many = next((path for path in paths if len(where[path]) > 1), None)
    want(many, 'no made-up picture is in two archives')
    for name in sorted(where[many]):
        less = [dict(row(path), at={path + '#0': sorted(where[path] - ({name} if path == many else set()))}) for path in paths]
        build = name.partition('/')[0]
        want(any(visual.undecided(listed(less), one, folder) == [many] for one, folder in places if one == build), 'a picture of one archive decided by the one of another: ' + name)
    shown = next(path for path in paths if any(name.endswith('/ROBO_US.CPK') for name in where[path]))
    listed([row(path, state='other language' if path == shown else 'no words') for path in paths])
    bench.bad('visual', says='that Portuguese shows')
    far = {'at': {'gui/far.ftx#0': ['CUSA19610-1.00/ROBO_FR.CPK']}, 'state': 'other language'}
    signs = [{'at': {'bg/a.ftx#0': [name]}, 'sha': sha, 'state': 'kept', 'why': why} for name, sha, why in (('a', '1', 'scenery'), ('b', '2', 'scenery'), ('c', '3', 'letters'))]
    want(visual.contradicted({'pictures': signs}) == ['bg/a.ftx#0'] and not visual.contradicted({'pictures': signs[1:]}), 'a sign that one version redrew')
    want(not visual.foreign({'pictures': [far]}) and visual.foreign({'pictures': [dict(far, at={'gui/far.ftx#0': ['CUSA18093-1.00/ROBO_TW.CPK']})]}) == ['gui/far.ftx#0'], 'the languages Portuguese takes the place of')
    listed([row(path) for path in paths[1:]])
    bench.bad('visual', says='without a decision')
    known = listed([row(paths[0], state='redrawn')] + [row(path) for path in paths[1:]])
    want(visual.disagreements(known, []) == [paths[0]] and not visual.disagreements(known, [paths[0]]), 'a decision without its pack')
    bench.bad('visual', says='disagree')
    old = bytes(range(256)) * 4
    visual.write_visual(packs / 'made-up.pic', paths[0], [(picture_pack.OWN_ICONS, old, bytes(16) + old[16:])])
    bench.good('visual')
    for wrong in (dict(state='kept'), dict(state='kept', why='because'), dict(state='later')):
        with contextlib.suppress(game_files.GameError):
            listed([row(paths[0], **wrong)])
            want(False, 'taken for a decision: %s' % wrong)
    listed([row(paths[0], state='redrawn'), row(paths[1], state='kept', why='letters')])


def pictures_follow_the_spanish_ones():
    pictures = []
    for name, state, shown in (('gui/word.ftx', 'redrawn', {'US': 'a', 'SP': 'b'}), ('gui/sign.ftx', 'kept', {'US': 'c'}), ('gui/same.ftx', 'no words', {'US': 'd', 'SP': 'd'})):
        pictures += [{'at': {name + '#0': ['CUSA19610-1.00/ROBO_%s.CPK' % suffix]}, 'sha': sha, 'state': state if suffix == 'US' else 'other language'} for suffix, sha in shown.items()]
    known = {'pictures': pictures}
    word = {'decision': visual.TRANSLATED, 'why': 'words', 'function': 'menu', 'spanish': 'ROBO_SP.CPK', 'spanish_translates': True}
    sign = {'decision': visual.ORIGINAL, 'why': 'scenery', 'function': 'label', 'spanish': 'none', 'spanish_translates': False}
    decided, held = {'gui/word.ftx': word, 'gui/sign.ftx': sign}, ['gui/word.ftx']
    want(visual.spanish_places(known) == {'gui/word.ftx#0'}, 'the pictures Spanish has of its own: %s' % visual.spanish_places(known))
    want(visual.against_spanish(known, held, decided) == [], 'a sound comparison: %s' % visual.against_spanish(known, held, decided))
    for what, packs, rows in (('a sign that is redrawn', held + ['gui/sign.ftx'], decided), ('a word without its pack', [], decided), ('a pack nobody compared', held + ['gui/same.ftx'], decided),
                              ('a word called original art', [], dict(decided, **{'gui/word.ftx': dict(word, decision=visual.ORIGINAL)})), ('no reason', held, dict(decided, **{'gui/word.ftx': dict(word, why='')})),
                              ('a wrong word about Spanish', held, dict(decided, **{'gui/word.ftx': dict(word, spanish_translates=False)}))):
        want(len(visual.against_spanish(known, packs, rows)) == 1, '%s: %s' % (what, visual.against_spanish(known, packs, rows)))
    pictures[0]['state'] = 'no words'
    want(any('the official Spanish translates it' in line for line in visual.against_spanish(known, held, decided)), 'words that Spanish translates and Portuguese does not')


def records_are_one_to_a_line():
    held = {'format': 1, 'none': {}, 'entries': {'a-0': {'text': 'Ol\u00e1\n"voc\u00ea"', 'state': 'approved', 'marks': [1, {'b': None}]}, 'a-1': {'text': ''}}, 'rows': [{'id': 1}, [2, 3]], 'plain': [1, 2]}
    data = cat.as_bytes(held)
    want(json.loads(data.decode('utf-8')) == held and list(json.loads(data.decode('utf-8'))) == list(held), 'other content, or in another order')
    lines = data.decode('utf-8').splitlines()
    want(sum('"a-' in line for line in lines) == 2 and '  "a-1": {"text":""}' in lines and data.endswith(b'}\n') and cat.as_bytes(held) == data, 'not a record to a line: %s' % lines)
    want(len(data) < len(json.dumps(held, ensure_ascii=False, indent=1).encode('utf-8')), 'as long as with a value to a line')


def sizes_are_counted():
    folder = world.new('sizes')
    for path, data in (('language.json', b'{}'), ('texts/tips.json', b'"tips" ' * 2000), ('texts/small.json', b'{"a": 1}'), ('sources/sources-japanese.json', b'0123456789abcdef' * 1000), ('visual/gui-a.pic', bytes(range(256)) * 40),
                       ('context/NOTES.json', bytes(range(255, -1, -1)) * 20)):
        (folder / path).parent.mkdir(parents=True, exist_ok=True)
        (folder / path).write_bytes(data)
    held = {name: (key, raw, stored) for name, key, raw, stored in size_report.embedded_files(folder)}
    want(set(held) == {'language.json', 'tips.json', 'small.json', 'sources-japanese.json', 'gui-a.pic'}, 'what the program embeds: %s' % sorted(held))
    want(held['tips.json'][1] == 14000 and held['tips.json'][2] < 1000 and held['small.json'][1] == held['small.json'][2] and held['gui-a.pic'][1] == held['gui-a.pic'][2] == 10240, 'the sizes in the program: %s' % held)
    totals = size_report.embedded_totals(size_report.embedded_files(folder))
    want(totals['texts']['files'] == 3 and totals['graphics']['aligned'] == 10256, 'the sums: %s' % totals)
    files = {'tests/ptbr_defects/defects.h': 1, 'tests/a.py': 2, 'tools/localization/a.py': 4, 'localization/pt-BR/texts/tips.json': 8, 'localization/pt-BR/visual/a.pic': 16, 'localization/pt-BR/sources/a.json': 32,
             'localization/pt-BR/context/GLOSSARY.json': 64, 'localization/pt-BR/context/STORY.json': 128, 'launcher/a.cpp': 256, 'docs/A.md': 512, 'README.md': 1024, '.gitignore': 2048}
    by = {key: one['bytes'] for key, one in size_report.by_category(files).items() if one['files']}
    want(by == {'counterproofs': 1, 'tests': 2, 'python': 4, 'texts': 8, 'graphics': 16, 'metadata': 32, 'glossary': 64, 'context': 128, 'production': 256, 'docs': 1536, 'other': 2048}, 'the categories: %s' % by)
    own, picture = {'texts_sha256': 'a' * 64, 'pictures_sha256': 'b' * 64}, (folder / 'visual' / 'gui-a.pic').read_bytes()
    stamps = b'kPortugueseCorpusFiles ' + b'a' * 64 + b'\0kPortugueseVisualFiles ' + b'b' * 64 + b'\0'
    sound = size_report.program(stamps + picture, own, folder)
    want(not (sound['absent'] or sound['twice'] or sound['of_authoring']) and sound['bytes'] == len(stamps) + 10240, 'a sound program: %s' % sound)
    notes = (folder / 'context' / 'NOTES.json').read_bytes()
    want(size_report.program(stamps + picture * 2, own, folder)['twice'] and size_report.program(stamps, own, folder)['absent'] == ['gui-a.pic'] and
         size_report.program(stamps + picture + notes, own, folder)['of_authoring'] == ['NOTES.json'], 'a program with a picture two times, without one, and with notes')


def log(folder, name, *lines):
    file = folder / name
    file.parent.mkdir(parents=True, exist_ok=True)
    file.write_text('\n'.join(('something else',) + lines) + '\n', encoding='utf-8')
    return file


def begun(build=USA):
    return 'PTBR_INIT version=1 detail=off', 'PTBR_BUILD build=%s platform=test renderer=none' % build


def logs_are_read():
    bench, folder, name = Bench(), world.new('logs'), id_of(TIPS, tips('English')[1])
    first = log(folder, 'game-9.log', *begun(), 'PTBR_MISSING_GLYPH id=%s table=fms/tips.fms reason="U+0416 is in no font" count=1' % name,
                'PTBR_REPEATED event=PTBR_MISSING_GLYPH group=%s count=4' % name, 'PTBR SUMMARY State=ended Build=%s PreparedRecords=3' % USA)
    last = log(folder, 'game-10.log', *begun(), 'PTBR_RESOURCE_READ archive=ROBO_US.CPK path=roundscript/r02_two.rsc kind=script from=game records=0',
               'PTBR_INVALID_TOKEN id=%s table=fms/sysmsg.fms reason="other markup"' % id_of(MESSAGES, messages('English')[3]), 'PTBR SUMMARY State=running Build=%s' % USA)
    want([path.name for path in telemetry.logs_in(folder)] == ['game-9.log', 'game-10.log'], 'the order of the logs')
    text = bench.good('telemetry', first, last)
    report = bench.read('telemetry.json')
    want([session['complete'] for session in report['sessions']] == [True, False] and report['sessions'][0]['summary']['PreparedRecords'] == '3', 'the sessions')
    problems = {(row['event'], row['subject']): row for row in report['problems']}
    want(problems['PTBR_MISSING_GLYPH', name]['count'] == 4 and problems['PTBR_MISSING_GLYPH', name]['first_log'] == 'game-9.log', 'the repeats')
    want([row[0] for row in report['new_in_the_last']] == ['PTBR_INVALID_TOKEN'] and [row[0] for row in report['gone_in_the_last']] == ['PTBR_MISSING_GLYPH'], 'the regressions')
    work = {row['id']: row['why'] for row in report['work']}
    want(work[name] == 'refused by the game' and work[id_of(STORY, story('English')[22])].startswith('not translated') and id_of(STORY, story('English')[5]) not in work, 'the work list')
    want('2 sessions' in text and '1 sessions' in bench.good('telemetry', first, last, '--last', '1'), 'the last session alone')
    other = log(folder, 'game-11.log', *begun(JAPAN), 'PTBR_FALLBACK reason="no font"')
    bench.good('telemetry', first, last, other)
    want(not bench.read('telemetry.json')['new_in_the_last'], 'versions are compared with each other')
    drawn = log(folder, 'game-12.log', *begun(), *('PTBR_VISUAL_HIT path=gui/%s.ftx' % name for name in ('one', 'two', 'one')), 'PTBR_VISUAL_APPLIED path=gui/one.ftx icons=own',
                'PTBR_VISUAL_REJECTED path=gui/two.ftx reason="made for another picture"', 'PTBR SUMMARY State=ended Build=%s VisualReplacements=3' % USA)
    bench.good('telemetry', drawn)
    want(bench.read('telemetry.json')['sessions'][0]['pictures'] == {'ready': 3, 'read': 2, 'applied': 1, 'refused': 1}, 'the pictures of a session: %s' % bench.read('telemetry.json')['sessions'][0]['pictures'])


def logs_tell_kinds_of_pictures():
    bench, folder = Bench(), world.new('logs')
    decided = {'gui/word.ftx': 'kept in Portuguese', 'gui/left.ftx': 'added', 'gui/sign.ftx': telemetry.ORIGINAL, 'gui/again.ftx': telemetry.ORIGINAL}

    def kinds(language, *lines, decisions=decided):
        told = log(folder, 'game-1.log', *begun(), *lines, 'PTBR SUMMARY State=ended Build=%s EffectiveLanguage=%s' % (USA, language))
        return telemetry.kinds_of_pictures(telemetry.sessions(told)[0], decisions)

    def reads(*names):
        return ['PTBR_RESOURCE_READ archive=ROBO_US.CPK path=gui/%s.ftx kind=picture from=game records=0' % name for name in names]

    applied = 'PTBR_VISUAL_APPLIED path=gui/%s.ftx icons=own'
    want(kinds('portuguese_brazil', *reads('word', 'sign', 'plain'), applied % 'word', applied % 'word', 'PTBR_VISUAL_REJECTED path=gui/other.ftx reason="x"') ==
         {'in Portuguese': 1, 'original, as the official Spanish leaves it': 1, 'original, without words the player needs': 1, 'refused, the game has its own': 1}, 'the kinds of pictures')
    want(kinds('portuguese_brazil', *reads('left'), applied % 'again') == {'original in place of the Portuguese one': 1, 'redrawn without need': 1}, 'a picture that was forgotten and one that is redrawn again')
    want(kinds('spanish', *reads('word', 'left')) == {} and kinds('spanish', applied % 'word') == {'in Portuguese in another language': 1}, 'a Portuguese picture in another language')
    bench.good('telemetry', log(folder, 'game-2.log', *begun(), *reads('sign'), 'PTBR SUMMARY State=ended Build=%s EffectiveLanguage=portuguese_brazil' % USA))
    want('- original, without words the player needs: 1' in (bench.out / 'telemetry.md').read_text(encoding='utf-8'), 'the kinds of pictures are not in the report')


def logs_tell_fonts_and_the_translation():
    bench, folder = Bench(), world.new('logs')
    own = telemetry.stamps(bench.language)
    corpus = 'PTBR_CORPUS tables=1 texts=2 texts_sha256=%s pictures_sha256=%s'
    this = log(folder, 'game-1.log', *begun(), corpus % (own['texts_sha256'], own['pictures_sha256']), 'PTBR_FONT_OF_MOD font=other/font.ftx mod=a added=10',
               'PTBR_FONT_LEFT_OUT font=other/fontbt.ftx mod=b reason="it cannot be read or has another size" action="x"')
    older = log(folder, 'game-2.log', *begun(), corpus % (own['texts_sha256'], '0' * 64))
    silent = log(folder, 'game-3.log', *begun(), 'PTBR_CORPUS tables=1 texts=2')
    bench.good('telemetry', this, older, silent)
    report = bench.read('telemetry.json')
    want([session['translation'] for session in report['sessions']] == ['this one', 'another one', 'not told'], 'an old catalogue in the program: %s' % [session['translation'] for session in report['sessions']])
    fonts_told = report['sessions'][0]['fonts']
    want([(font['font'], font['mod'], font['used'], font['added']) for font in fonts_told] == [('other/font.ftx', 'a', True, '10'), ('other/fontbt.ftx', 'b', False, '')], 'whose fonts were used')
    want([row['event'] for row in report['problems']] == ['PTBR_FONT_LEFT_OUT'], 'a font that is used is no problem: %s' % report['problems'])
    bench.translate(TIPS, {tips('English')[0]: 'Conselho @#(0)'})
    want(telemetry.stamps(bench.language) != own, 'a text more is another translation')


def asked_texts_come_first():
    bench, folder, english = Bench(), world.new('logs'), cat.ids(STORY, story('English'))
    asked = log(folder, 'game-1.log', *begun(), 'PTBR_RESOURCE_READ archive=ROBO_US.CPK path=roundscript/r02_two.rsc kind=script from=game records=0',
                'PTBR_TEXT_REQUESTED table=%s asked="25-26,40" given=""' % STORY, 'PTBR_TEXT_REQUESTED table=%s asked="" given="41,9x,12-"' % STORY, 'PTBR SUMMARY State=ended Build=%s' % USA)
    bench.good('telemetry', asked)
    report = bench.read('telemetry.json')
    want([row['id'] for row in report['work'][:4] if 'asked for it' in row['why']] == sorted((english[number] for number in (25, 26, 40, 41)), key=[row['id'] for row in report['work']].index), 'the texts asked for')
    want(sum(count for reasons in report['batches'].values() for count in reasons.values()) == len(report['work']) and all(name.startswith('PTBR-T0') or name == 'unknown' for name in report['batches']),
         'the work of each batch: %s' % report['batches'])
    want(sum('asked for it' in row['why'] for row in report['work']) == 4 and len(report['work']) > 4 and report['sessions'][0]['requested'] == 4, 'and only those')
    bench.good('telemetry', log(folder, 'game-2.log', *begun(JAPAN), 'PTBR_TEXT_REQUESTED table=%s asked="25" given=""' % STORY))
    want(not bench.read('telemetry.json')['work'], 'numbers of another version taken for English ones')


def logs_tell_what_was_drawn():
    """What a session tells of its texts: ids with the category and the speaker of their records, never a text."""
    bench, folder, name = Bench(), world.new('logs'), id_of(STORY, story('English')[25])
    line = 'PTBR_TEXT_OBSERVED class=PT_BR_RENDERED_ORIGINAL stage=drawn id=%s table=%s index=25 asked=yes filled_in=no hash=00000000000000aa given=1 drawn=%d transparent=0 dropped=0 batch=PTBR-T03 first_frame=7 last_frame=9 first_scene=roundscript/r02_two.rsc last_scene=none'
    counts = 'PTBR_PRESENTED State=%s DrawnTexts=5 Translated=2 IntentionalOriginal=1 ProperName=2 Symbol=1 Technical=0 Dynamic=0 Untranslated=0 Fallback=0 RenderedOriginal=1 Refused=1 OtherVersion=0 Partial=1 ForeignScript=1 Unknown=1 OriginalLanguage=seen'
    told = log(folder, 'game-1.log', *begun(), line % (name, STORY, 1), counts % 'running', line % (name, STORY, 30),
               'PTBR_TEXT_OBSERVED class=PT_BR_INTENTIONAL_ORIGINAL stage=asked id=charaname-0000000000-0 table=fms/charaname.fms index=1 asked=yes',
               'PTBR_TEXT_OBSERVED more=3', 'PTBR_TEXT_UNKNOWN class=PT_BR_UNKNOWN stage=drawn letters=9 looks=english hash=00000000000000bb given=1 drawn=1',
               'PTBR_TEXT_UNKNOWN class=PT_BR_FOREIGN_SCRIPT stage=presented letters=9 looks=japanese hash=00000000000000cc given=1 drawn=1',
               'PTBR_REQUEST_UNKNOWN bytes=3488 records=386 caller=+0x1d4e75 requests=386 empty=386', counts % 'ended', 'PTBR SUMMARY State=ended Build=%s' % USA)
    silent = log(folder, 'game-2.log', *begun(), 'PTBR SUMMARY State=ended Build=%s ObservedRecords=0' % USA)
    bench.good('telemetry', told, silent)
    report, page = bench.read('telemetry.json'), (bench.out / 'telemetry.md').read_text(encoding='utf-8')
    shown, nothing = (session['presented'] for session in report['sessions'])
    want(len(shown['texts']) == 2 and shown['texts'][0]['drawn'] == '30' and shown['texts'][0]['subcategory'], 'the texts of a session: %s' % shown['texts'])
    want(len(shown['unknown_texts']) == 2 and shown['unknown_requests'][0]['caller'] == '+0x1d4e75', 'what no table explains')
    want('| game-1.log | seen | 5 | 2 | 4 | 0 | 4 | 1 | 386 |' in page and '| game-2.log | not-observed |' in page, 'the page: %s' % page)
    want('| PTBR-T03 | %s |' % name in page and '| PT_BR_FOREIGN_SCRIPT | presented | unknown | 00000000000000cc |' in page and '00000000000000bb' not in page, 'the problems of the page: %s' % page)
    want(name in page and 'charaname-0000000000-0' not in page and story('English')[25] not in page, 'only what was read in English is listed, by its id')
    want(telemetry.original_language(nothing) == 'not-observed', 'a session without the hooks claims nothing')


def sizes_in_a_text_count():
    """@s(..) makes letters smaller or larger; the program measures the same way."""
    widths = dict.fromkeys('ab ', 10)
    for text, wide in (('aaaa', 40), ('@s(0.5)aaaa@/s', 20), ('aa@s(2)bb@/saa', 80), ('@s(0.95)a@/s', 10), ('@s(0.5)aaaa\naaaa@/sa', 30), ('@c(1)aa@/c', 20), ('a\u2605\u2605', 98), ('\xe1', 10), ('', 0)):
        want(markup.width(text, widths) == wide, '%r is %s wide, not %d' % (text, markup.width(text, widths), wide))


def widths_are_those_of_the_place():
    """What the program holds a text against: the official texts of its place; an exception only where it can matter."""
    widths = dict.fromkeys('a', 10)
    records = {'t-%010x-0' % n: {'table': 'fms/t.fms', 'subcategory': kind} for n, kind in enumerate(('label',) * 3 + ('help',) * 2)}
    names = list(records)
    texts = {'fms/t.fms': {names[0]: {'text': 'a' * 50}, names[3]: {'text': 'a' * 50}, names[4]: {'text': 'a' * 2}}}
    found = text_widths.limits(records, texts, widths, {('fms/t.fms', 'label'): (520,), ('fms/t.fms', 'help'): (900,)})
    want(found == {'fms/t.fms': (520, {names[3]: 900})}, 'the limits: %s' % found)
    want(text_widths.key('t-00000000ff-2') == 0xff0002, 'the key of a record')
    want(text_widths.most_lines({('fms/t.fms', 'label'): (520, 1, 9), ('fms/t.fms', 'help'): (900, 3, 9)}) == {'fms/t.fms': 3}, 'the lines of a table')
    source = text_widths.as_source(found, {'fms/t.fms': 3})
    want('{"fms/t.fms", 520, 3},' in source and '{0x%x, 900},' % text_widths.key(names[3]) in source, 'the source: %s' % source)
    held = (ROOT / text_widths.FILE).read_text(encoding='utf-8')
    keys = [int(number, 16) for number in re.findall(r'\{0x([0-9a-f]+), \d+\}', held)]
    want(keys == sorted(set(keys)) and keys, 'the program looks its keys up in order')
    fits = cat.read_json(ROOT / 'localization' / 'pt-BR' / 'context' / 'FITS.json')
    # FITS.json has the French, German, Italian and Spanish texts; the program's list has the English ones besides.
    tables = {table: (int(width), int(lines)) for table, width, lines in re.findall(r'\{"([^"]+)", (\d+), (\d+)\}', held)}
    boxes = {'fms/stagename.fms': text_widths.PLACE_COLUMN, text_widths.CLOUDS: text_widths.CLOUD_BOX}
    want(set(tables) >= set(fits['places']) and {table: tables[table][0] for table in boxes} == boxes, 'the tables and the known boxes in the program')
    for table, kinds in fits['places'].items():
        want(tables[table][1] >= max(place[1] for place in kinds.values()), 'the lines of %s in the program' % table)
        if table not in boxes:
            common = kinds['dialogue'] if 'dialogue' in kinds else max(kinds.values()) if len(kinds) == 1 else min(kinds.values())
            want(tables[table][0] >= common[0], 'the width of %s in the program is less than an official text of FITS.json' % table)


def known_boxes_are_held():
    """The two places whose size the game's data gives: a place name has one line of 610, a line of a cloud 465."""
    widths, archive = dict.fromkeys('a ', 10), {'table': 'fms/historylist.fms', 'places': [[USA, 4, '']]}
    place, cloud = {'table': 'fms/stagename.fms', 'places': []}, {'table': text_widths.CLOUDS, 'places': []}
    fits = lambda record, text: text_widths.outside(record, text, widths) is None
    want(fits(place, 'a' * 61) and not fits(place, 'a' * 62) and not fits(archive, 'a' * 62), 'the column of the places')
    want(fits(dict(archive, places=[[USA, 3, '']]), 'a' * 90) and fits(dict(archive, places=[[USA, 5, '']]), 'a' * 90) and fits({'table': STORY, 'places': []}, 'a' * 200), 'a place without a known size')
    want(fits(cloud, 'a' * 46) and not fits(cloud, 'a' * 47), 'a cloud the game would shrink')
    want(fits(cloud, 'a' * 46 + '\n' + 'a' * 46) and not fits(cloud, 'a' * 47 + '\na') and not fits(cloud, 'a' * 30 + ' ' + 'a' * 30), 'the lines of a cloud as written')
    held = {'n-%010x-0' % 1: {'table': text_widths.CLOUDS, 'subcategory': 'Thought Cloud word', 'places': []}}
    official = {(text_widths.CLOUDS, 'Thought Cloud word'): (516,)}
    want(text_widths.limits(held, {text_widths.CLOUDS: {name: {'text': 'a' * 46} for name in held}}, widths, official) == {text_widths.CLOUDS: (465, {})}, 'the box before the widest official word')
    table = {'n-%010x-0' % n: {'table': 'fms/stagename.fms', 'subcategory': 'place name', 'places': []} for n in range(3)}
    texts = {'fms/stagename.fms': {name: {'text': 'a' * 60} for name in table}}
    want(text_widths.limits(table, texts, widths, {('fms/stagename.fms', 'place name'): (1197,)}) == {'fms/stagename.fms': (610, {})}, 'the size in the program')


def texts_have_their_owner():
    """owners.json: the batch of each text, in the order of the ids however the file has them, and why a text stays."""
    system = {'category': context.SYSTEM, 'table': TIPS, 'places': []}
    records = {'b': system, 'c': dict(system, category=context.ANALYSIS), 'a': system, 'd': system}  # not the same digits from the end
    entries = {name: {'text': 'x', 'state': 'reviewed'} for name in ('c', 'b', 'a')}
    kept = {'text': '', 'state': 'ignored'}
    folder = world.new('owners')
    cat.write_json(folder / 'KEPT.json', {'format': 1, 'records': {'d': 'name', 'a': 'symbol'}})

    class Run:
        context = folder
        game_records = staticmethod(lambda: records)
        translations = staticmethod(lambda: {STORY: entries, TIPS: {'d': kept}, MESSAGES: {'not here': kept}})

    want(ptbr._owners(Run) == {'format': 1, 'tables': {STORY: '115', TIPS: '1', MESSAGES: '5'}, 'kept': {'d': 'name'}}, 'the owners: %s' % ptbr._owners(Run))


def the_translation_is_whole_for_the_log():
    """The translation in this folder: every text has its batch and every kept one its reason, in each region, and no name is
    left in Japanese or Chinese letters."""
    language = ROOT / 'localization' / 'pt-BR'
    owners, texts = cat.read_json(language / 'sources' / 'owners.json'), cat.read_translations(language)
    want(set(owners['tables']) == set(texts), 'the tables with a batch')
    for table, entries in texts.items():
        want(len(owners['tables'][table]) in (1, len(entries)) and set(owners['tables'][table]) <= set('12345'), 'the batches of %s: run ptbr.py parity --write' % table)
        for name, entry in entries.items():
            want(entry['state'] != 'ignored' or name in owners['kept'], '%s stays without a reason' % name)
    letters = re.compile('[\u3041-\u3096\u30a1-\u30fa\u3400-\u9fff]')
    known = {name for entries in texts.values() for name, entry in entries.items() if entry['text'] or name in owners['kept']}
    for region in ('japanese', 'tchinese', 'schinese'):
        held = cat.read_json(language / 'sources' / ('sources-%s.json' % region))
        for table, entries in held['own'].items():
            for name, entry in entries.items():
                want(entry.get('batch') in (1, 2, 3, 4, 5), '%s of %s has no batch' % (name, region))
                want(not letters.search(entry['text']) or 'DESTRUI' in entry['text'], '%s of %s is in the letters of the game' % (name, region))
        want({'fms/charaname.fms', 'fms/sysmsg.fms', 'fms/cloudfixname.fms'} <= set(held['own']), 'the names of %s' % region)
    japan = cat.read_json(language / 'sources' / 'sources-japanese.json')
    clouds = {name for name, english in japan['tables']['fms/cloudthink.fms'].items() if english in known} | {name for name, entry in japan['own']['fms/cloudthink.fms'].items() if entry['text']}
    want(len(clouds) >= CLOUDS_OF_JAPAN, 'the clouds of Japan: %d' % len(clouds))
    want(all(entry['text'] for entry in japan['own']['roundscript/miura00_15.fms'].values()), 'the radio noise of the first Japanese version')


CLOUDS_OF_JAPAN = 306  # that its code can show; one is a screen name that stays


def mods_are_listed():
    folder = world.folder / 'mods'
    cat.write_json(folder / 'picture-mod' / 'manifest.json', {'id': 'picture-mod', 'type': 'files', 'resources': [{'path': 'other/font.ftx'}]})
    cat.write_json(folder / 'other-language' / 'manifest.json', {'id': 'other-language', 'type': 'translation', 'resources': []})
    cat.write_json(folder / 'apart' / 'manifest.json', {'id': 'apart', 'type': 'files', 'resources': [{'path': 'stage/place.ftx'}]})
    bench = Bench()
    bench.good('conflicts')
    want([(row['mod'], row['files']) for row in bench.read('conflicts.json')['mods']] == [('other-language', []), ('picture-mod', ['other/font.ftx'])], 'the conflicts')


def drawn_elsewhere(source=None):
    """The texts that sources outside of port_texts.PLACES give to the player."""
    if source is None:
        files = [ROOT / 'third_party' / 'trg-launcher' / 'src' / name for name in ('launcher.cpp', 'platform.cpp')] + sorted((ROOT / 'src').glob('cheat*.c'))
        source = '\n'.join(file.read_text(encoding='utf-8') for file in files)
    not_used = {'%d / %d unlocked', '%d / %d unlocked     %d / %d G'}  # of a list the port draws itself
    return (set(re.findall(r'(?:\bT|\bTranslate|\bAccentButton)\("([^"]+)"', source)) | set(re.findall(r'"((?:Not available|The game is still)[^"]*)"', source))) - not_used


def composed(expression):
    """A C++ sum of texts and values as a row of the port's table: "no " + path is "no %s"."""
    parts, depth, begin = [], 0, 0
    for match in re.finditer(port_texts.LITERAL + r'|[(\[{]|[)\]}]|\+', expression):
        sign = match.group(0)
        depth += (sign in '([{') - (sign in ')]}')
        if sign == '+' and not depth:
            parts.append(expression[begin:match.start()])
            begin = match.end()
    whole = [port_texts.JOINED.fullmatch(part.strip()) for part in parts + [expression[begin:]]]
    return ''.join(port_texts._unescaped(''.join(re.findall(port_texts.LITERAL, part.group(0)))) if part else '%s' for part in whole)


def reasons_of(source):
    """The reasons a source of the mods returns to be shown: whole sentences and those put together with values."""
    quoted = port_texts.LITERAL
    found = re.finditer(r'\breturn\s+((?:' + quoted + r'|[^";{}])*);|\bExclude\(\w+,\s*((?:' + quoted + r'|[^";{}])*)\);', port_texts._without_comments(source))
    texts = {composed(match.group(1) or match.group(3)) for match in found if '"' in (match.group(1) or match.group(3) or '')}
    return {text for text in texts if ' ' in text.replace('%s', '') and '\n' not in text}


def told_by_the_loader(source):
    """What src/loader.c says in the launcher's window about a processor that cannot run the game."""
    return set(re.findall(r'snprintf\((?:cause|advice),\w+,"([^"]+)"', source))


def nothing_of_the_port_stays_in_english(kept=port_texts.kept, reviewed=port_texts.reviewed):
    """With what was decided about the port itself: `main` leaves the made-up project without it."""
    have = set(port_texts.pairs())
    record = lambda text: 'port-%s-0' % hashlib.sha256(text.encode('utf-8')).hexdigest()[:10]
    undecided = lambda table: sorted(text for text in port_texts.collect() if text not in table and record(text) not in kept())
    want(not undecided(have), 'texts of the port nobody decided about: %s' % undecided(have))
    choice = 'You can also choose OpenGL under Display > Renderer; it does not use Vulkan.'
    want(undecided(have - {choice}) == [choice], 'a text with a sign that has no translation is noticed')
    want(sorted(have - reviewed()) == [], 'translations of the port nobody read: %s' % sorted(have - reviewed()))
    want(len(kept()) >= 144, 'texts of the log and of the reports are no longer kept: %d' % len(kept()))
    loader = told_by_the_loader((ROOT / 'src' / 'loader.c').read_text(encoding='utf-8'))
    want(len(loader) == 4 and loader <= have, 'what the loader tells of the processor: %s' % sorted(loader - have))
    mods = set().union(*(reasons_of(file.read_text(encoding='utf-8')) for file in (ROOT / 'launcher' / 'mods').glob('*.cpp')))
    want(len(mods) > 15 and mods <= have, 'reasons of the mods without a translation: %s' % sorted(mods - have))
    made = 'if (a) return "no " + name(b + "x") + " in " + c; // return "not this one"\nExclude(it, "it " \n "stops"); return "";'
    want(reasons_of(made) == {'no %s in %s', 'it stops'}, 'the reasons of a source: %s' % reasons_of(made))
    dialogs = set(re.findall(r'"(New save|Save game|Load game|Delete save)"', (ROOT / 'src' / 'runtime_services.c').read_text(encoding='utf-8')))
    want(len(dialogs) == 4 and dialogs <= have, 'the titles of the save list')


def port_texts_are_found():
    source = 'x = Tr("Open the door"); // Tr("not this one")\nRow("One " \n "text"); log("Something went wrong"); #include "a.h"\nid("no-text"); y = "a\\"b";'
    want(port_texts.texts_of(source) == {'Open the door': port_texts.SHOWN, 'One text': port_texts.SHOWN, 'Something went wrong': port_texts.CANDIDATE}, 'the texts of a source')
    want('Text Language' in port_texts.collect(), 'the texts of the port itself')
    missing = drawn_elsewhere() - set(port_texts.pairs())
    want(not missing, 'texts of the launcher library and of the cheats without a translation: %s' % sorted(missing))
    want({'PLAY', 'All files', 'Quit'} <= drawn_elsewhere() and drawn_elsewhere('x = T("A new button");') - set(port_texts.pairs()) == {'A new button'}, 'a text of the library that has no translation')


def the_game_stays_its_players():
    bench = Bench()
    bench.bad('inventory', out=ROOT / 'localization' / 'made-up', says='cannot be in the repository')
    want(not (ROOT / 'localization' / 'made-up').exists(), 'a folder in the repository')
    text = bench.good('all')
    want(all(name in text for name in ('extract:', 'inventory:', 'roundtrip:', 'fonts:', 'progress:', 'batches:', 'continuity:', 'quality:', 'review:', 'report:')) and str(world.folder) not in text, 'the whole run')
    want((bench.out / 'report.md').is_file() and set(bench.read('times.json')['seconds']) >= {'inventory', 'fonts'}, 'the reports')
    held = [path for path, data in made_up.contents(bench.out).items() if b'of the story' in data]
    want({path.name if path.parent == bench.out else path.parent.name for path in held} == {'records.jsonl'}, 'the game\'s texts in other files: %s' % [p.name for p in held])
    want(world.intact(), 'the game\'s files changed')


def scripts_are_refused():
    whole = scripts()['RoundScript/R01_ONE.rsc']
    want(len(list(rsc.steps(whole))) == 24, 'the steps')
    for data in (b'', whole[:40], whole[:-3], whole[:-20]):
        with contextlib.suppress(rsc.ScriptError):
            list(rsc.steps(data))
            want(False, 'a cut script was read')
    want(rsc.commands(command_list()) == list(COMMAND_NAMES), 'the commands')


# --------------------------------------------------------------- scripts and regions

def update_with(files):
    """A folder of updates in which the USA's has these files alone."""
    updates = world.new('updates')
    world.loose(USA_UPDATE, 'ROBO_PATCH_US.CPK', files, updates=updates)
    return updates


def chance_waits_are_read():
    whole = script([('main', [(WAIT, (3, 9)), (SAY, 7, 'PLAYER')])])
    steps = list(rsc.steps(whole))
    want([step.arguments for step in steps] == [[(3, 9)], [7, 'PLAYER']] and steps[0].kinds == [rsc.BETWEEN], 'a chance wait and the command after it')
    held = shared().read('scripts.json')
    first, update = held['scripts'][USA + ' english'], held['scripts'][USA_UPDATE + ' english']
    want(not held['unread'] and set(first) == set(update) and len(first) == 2 * len(ROUTES) + 3, 'the scripts of both versions')
    for route in ROUTES:
        path = 'roundscript/%s00_02.rsc' % route
        want(first[path] == [3, 0] and update[path] == [3, 1], 'the commands of ' + path)
    want(shared().records()[id_of(STORY, story('English')[line_of('kurabe', 7)])]['uses'][0]['order'] == 2, 'the text after a chance wait')


def unknown_arguments_are_told():
    good = script([('main', [(SAY, 7, 'PLAYER')])])
    at = rsc.HEADER + rsc.FUNCTION + 16
    for kind in (0, 5, 8, 99):
        bad = good[:at] + struct.pack('<I', kind) + good[at + 4:]
        with contextlib.suppress(rsc.ScriptError):
            list(rsc.steps(bad))
            want(False, 'an argument of the kind %d was read' % kind)
    bench = Bench(updates=update_with({'RoundScript/KURABE00_02.rsc': good[:at] + struct.pack('<I', 9) + good[at + 4:]}))
    text = bench.bad('inventory', says='%s roundscript/kurabe00_02.rsc cannot be read' % USA_UPDATE)
    want('unknown kind 9' in text and 'roundscript/kurabe00_02.rsc' not in bench.read('scripts.json')['scripts'][USA_UPDATE + ' english'], 'a script read in part is taken for a whole one')


def maps_are_proven():
    count = 2000
    english, native = ['E%d' % index for index in range(count)], ['N%d' % index for index in range(count)]
    right = [(index * 3 + 1) % count for index in range(count)]
    japan = [None] * count
    for index, place in enumerate(right):
        japan[place] = None, 5000 + index, None

    def linked(numbers, scenes=None):
        return context.story_links(english, native, [(number, 5000 + index, None) for index, number in enumerate(numbers)], japan, scenes)
    links, against = linked(right)
    want(not against and links == {place: (index, context.OFFICIAL) for index, place in enumerate(right)}, 'the right map')
    for name, wrong in (('shifted', right[1:] + right[:1]), ('inverted', right[::-1]), ('obsolete', list(range(count)))):
        links, against = linked(wrong)
        want(not links and len(against) == count, 'a %s map' % name)
    plausible = right[1:20] + right[:1] + right[20:]
    want(not linked(plausible)[0], 'a map that is wrong in one text of a hundred')
    links, against = linked([right[1], right[0]] + right[2:])
    want(set(against) == {right[0], right[1]} and all(right[index] == place for place, (index, _) in links.items()) and len(links) == count - 2, 'two texts that contradict their voices')
    links, against = linked(right, {right[5]: 6, right[7]: 7})
    want(set(against) == {right[5]} and right[5] not in links and links[right[7]] == (7, context.OFFICIAL), 'a scene that shows another text')


def japanese_update():
    """The updates' story table has the west's numbers in Japan too, and rows of four."""
    updates, texts = world.new('updates'), story('\u66f4\u65b0')
    texts[5] = story('\u7269\u8a9e')[7]  # the words that the first version has for another text
    world.loose(JAPAN_UPDATE, 'ROBO_PATCH.CPK', {'FMS/tips.fms': fmsb.build(tips('\u52a9\u8a00'))}, updates=updates)
    world.loose(JAPAN_UPDATE, 'ROBO_PATCH2.CPK', dict(scripts(wait=(3, 9)), **{'FMS/scripttext.fms': fmsb.build(texts), 'Other/ScriptText.bin': story_facts(4)}), updates=updates)
    return updates, texts


def updates_have_western_numbers():
    updates, texts = japanese_update()
    bench = Bench(updates=updates)
    bench.good('parity')
    linked, english, native = bench.read('sources/sources-japanese.json')['tables'][STORY], cat.ids(STORY, story('English')), cat.ids(STORY, texts)
    want(all(linked.get(native[index]) == english[index] for index in range(COUNT) if texts[index] and index != 5), 'a text of the update has another English one or none')
    report = bench.read('parity.json')
    want([row[2:] for row in report['left_out']] == [[STORY, native[5], context.AMBIGUOUS]] and native[5] not in linked, 'words that two versions have for different texts')
    row = next(row for row in report['tables'] if (row['build'], row['table']) == (JAPAN_UPDATE, STORY))
    want(row['texts'] == sum(map(bool, texts)) == row['linked'] and row['how'][context.OFFICIAL] == SHARED - 1, 'the classes of the update: %s' % row['how'])


def own_battle_tables_are_linked():
    """Japan's first version has battle texts beside the scripts; the same function shows as many in the west."""
    texts = ['\u6575%d @#(2)' % index for index in range(6)] + ['', '\u4f59\u308a']
    shown = [(context.OWN_TEXT_COMMANDS[index % 2], Whole(index)) for index in range(6)]
    for shows, linked in ((shown, 6), (shown[:5], 0), (shown + shown[:1], 0)):
        updates = world.new('updates')
        world.loose(JAPAN_UPDATE, 'ROBO_PATCH.CPK', {'BattleScript/B01.fms': fmsb.build(texts), 'BattleScript/B01.rsc': script([('wave', [(3, Whole(1))] + shows)])}, updates=updates)
        world.loose(JAPAN_UPDATE, 'ROBO_PATCH2.CPK', {'FMS/tips.fms': fmsb.build(tips('\u52a9\u8a00'))}, updates=updates)
        bench = Bench(updates=updates)
        bench.good('parity')
        found, table = bench.read('sources/sources-japanese.json')['tables'].get('battlescript/b01.fms', {}), 'battlescript/b01.fms'
        native, english = cat.ids(table, texts), cat.ids(STORY, story('English'))
        want(found == {native[index]: english[540 + index] for index in range(linked)}, '%d texts shown, %d linked' % (len(shows), len(found)))
        row = next(row for row in bench.read('parity.json')['tables'] if row['table'] == table)
        want(row['texts'] == 7 and row['linked'] == linked and row['how'][context.NONE] == 7 - linked, 'the classes of its own table: %s' % row['how'])


def the_radio_says_who_speaks():
    """A battle script and a battle voice name people by number."""
    def shown(command, *arguments):
        step = rsc.Step('wave', command, 1, [rsc.NUMBER] * len(arguments), list(arguments))
        return context._shown_by('battlescript/b01.rsc', step, 0, '', True)
    for number, who in ((0, 'ogata'), (12, 'hijiyama'), (104, 'ogata'), (113, 'takamiya'), (129, 'hijiyama'), (100, 'okino'), (101, 'inaba'), (102, 'morimura')):
        (text, use), = shown(34, 22800, number)
        said = people.speaker([use], None, '')
        want((text, said['person'], said['by'], said['manner'], said['differs']) == (22800, who, 'actor', 'radio', False), 'speaker %d of the radio: %s' % (number, said))
    (_, use), = shown(34, 22800, 99)
    want(use['actor'] == '' and people.speaker([use], None, '')['confidence'] == people.UNKNOWN, 'a number nobody has')
    (_, use), = shown(181, 550, 3)
    want(use['actor'] == '' and people.speaker([use], None, '')['manner'] == '', 'an objective is said by nobody')
    for number, who in ((160001, 'ogata'), (170270, 'takamiya'), (172270, 'yakushiji'), (150100, ''), (None, '')):
        want(people.of_battle_voice(number)['person'] == who, 'the voice %s' % number)

    class Files:
        def __init__(self, data):
            self.data = data

        def read(self, path):
            if self.data is None:
                raise context.GameError(path)
            return self.data
    for size in context.SUBTITLE_ROWS:
        rows = b''.join(struct.pack('<2i', *row) + bytes(size - 8) for row in ((1, 160000), (0, 163000), (2, 171000)))
        want(context.battle_voices(Files(rows), 3) == [163000, 160000, 171000], 'rows of %d bytes' % size)
        want(context.battle_voices(Files(rows), 4) == [] == context.battle_voices(Files(None), 3), 'a file of another version')


def readings_hold_for_what_was_read():
    """Whether somebody read each text whole as it is now; what only looks read is told."""
    bench, texts = Bench(), tips('English')
    names = bench.translate(TIPS, {text: 'Conselho %d com @#(%d)' % (index, index) for index, text in enumerate(texts)}, state='reviewed')
    listed = world.new('read').with_suffix('.txt')

    def standing():
        with (bench.out / 'readings.csv').open(encoding='utf-8', newline='') as file:
            return {row['id']: row for row in csv.DictReader(file)}
    bench.tool('readings')
    want(all(standing()[name]['needs'] == readings.UNREAD and standing()[name]['language'] == 'no' for name in names), 'a reviewed text nobody read is told as read')
    listed.write_text('\n'.join(names), encoding='utf-8')
    bench.tool('readings', 'read', listed)
    want(all(standing()[name]['needs'] == '' and standing()[name]['after_the_last_change'] == 'yes' for name in names), 'a reading is lost')
    one = next(iter(names))
    bench.translate(TIPS, {texts[0]: 'Outro conselho @#(0)'}, state='reviewed')
    bench.tool('readings')
    want(bench.code == 1 and standing()[one]['needs'] == readings.CHANGED and sum(standing()[name]['needs'] == '' for name in names) == len(names) - 1, 'a text that changed after its reading')
    bench.translate(TIPS, {texts[0]: names[one]['text']}, state='reviewed', builds={USA: 'Outra @#(0)'})
    bench.tool('readings')
    want(standing()[one]['needs'] == readings.CHANGED, 'a text of one version that nobody read')
    bench.translate(TIPS, {texts[1]: '@#(1) 12?'}, state='reviewed')
    bench.tool('readings')
    marks = standing()[list(names)[1]]
    want(marks['language'] == 'no' and marks['structure'] == 'yes' and marks['needs'] == '', 'marks and numbers are told as read')
    bench.translate(TIPS, {texts[2]: ''}, state='ignored')
    bench.tool('readings')
    want(standing()[list(names)[2]]['needs'] == readings.UNEXPLAINED, 'a text kept without a reason')
    cat.write_json(bench.language / 'context' / 'KEPT.json', {'format': 1, 'reasons': {'symbol': 'only marks'}, 'records': {list(names)[2]: 'symbol'}})
    bench.tool('readings')
    want(standing()[list(names)[2]]['needs'] == '' and standing()[list(names)[2]]['kept_because'] == 'only marks', 'the reason of a kept text')
    listed.write_text('tips-nothing-0', encoding='utf-8')
    bench.bad('readings', 'read', listed, says='no translation of')


def missing_versions_lose_nothing():
    """What belongs to a version that is not on this computer is neither blamed nor dropped when files are written again."""
    folder, (name, record), away = world.language() / 'context', said(1, "I don't know."), 'scripttext-00000000aa-0'
    batch = planner.owner(record)
    cat.write_bytes(folder / readings.FOLDER / (batch + '.txt'), ('%s 0123456789\nscripttext-00000000bb-0 0123456789\n' % away).encode())
    readings.save(folder, dict(readings.load(folder), **{name: 'abcdefabcd'}), {name: record}, {name, away})
    want(readings.load(folder) == {away: '0123456789', name: 'abcdefabcd'}, 'the reading of a text of another version: %s' % readings.load(folder))

    held, made = kn.Knowledge(folder), {STORY: {name: {'text': 'Eu nao sei.', 'state': 'reviewed'}}}
    first = quality.queue(None, quality.findings({name: record}, made, held), made, {name: record})
    quality.settle(first, name, 'accent', 'the way they write')
    want([one['code'] for one in quality.findings({}, made, held)] == ['orphan'] and not quality.findings({}, made, held, everything=False), 'a text of another version is blamed')
    want(quality.queue(first, [], made, {})['items'] == first['items'], 'the answer about a text of another version is dropped')
    other = {STORY: {name: {'text': 'Outra coisa.', 'state': 'reviewed'}}}
    want(not quality.queue(first, [], other, {})['items'] and not quality.queue(first, [], {}, {})['items'], 'an answer about other words is kept')

    bench = Bench()
    bench.translate(TIPS, {source: 'Conselho %d @#(%d)' % (index, index) for index, source in enumerate(tips('English'))})
    bench.good('parity', '--write')
    file = bench.language / 'sources' / 'sources-japanese.json'
    links = cat.read_json(file)
    links['tables'][TIPS]['tips-00000000aa-0'] = id_of(TIPS, tips('English')[0])  # of a Japanese version that is not here
    cat.write_json(file, links)
    kept = file.read_bytes()
    bench.bad('parity', '--write', says='1 proven links of japanese come from versions that are not here')
    want(file.read_bytes() == kept, 'the links were written again')
    links['tables'][TIPS]['tips-00000000aa-0'] = 'tips-00000000bb-0'  # nothing is translated there
    cat.write_json(file, links)
    bench.good('parity', '--write')
    want('tips-00000000aa-0' not in cat.read_json(file)['tables'][TIPS], 'a link to nothing is kept')


def damaged_files_are_told():
    for error in (struct.error('unpack requires a buffer of 4 bytes'), KeyError('links'), IndexError('list index out of range')):
        def broken(run, error=error):
            raise error
        bench, sound = Bench(), ptbr.COMMANDS['formats']
        ptbr.COMMANDS['formats'] = broken
        try:
            bench.bad('formats', says='a file is damaged: ' + type(error).__name__)
        finally:
            ptbr.COMMANDS['formats'] = sound
    raw = bytes(range(256))
    want(cpk.crilayla_decompress(b'CRILAYLA' + struct.pack('<II', 0, 0) + raw) == raw, 'a file of 256 bytes')
    for what, block in (('no sizes', b''), ('a short start', struct.pack('<II', 0, 0) + raw[:-1]), ('a size nothing gives', struct.pack('<II', 0xFFFFFFF0, 0) + raw)):
        with contextlib.suppress(ValueError):
            cpk.crilayla_decompress(b'CRILAYLA' + block)
            want(False, 'a block with %s is read' % what)


def only_a_finished_translation_is_whole():
    bench = Bench()
    want('readings: ' in bench.good('readings') and readings.OPEN in bench.text, 'texts that are still to be translated are not told')
    cat.write_json(bench.language / 'language.json', SETTINGS)
    bench.bad('readings', says=readings.OPEN)


def layouts_are_compared_with_the_game():
    """The game breaks lines and cuts none: a translation is looked at when it is larger than all the game shows there."""
    widths = dict.fromkeys('abcdefghij ', 10)
    records = {name: {'id': name, 'table': STORY, 'subcategory': kind, 'source': text} for name, kind, text in (
        ('one', 'dialogue', 'a' * 20), ('two', 'dialogue', 'a' * 10 + '\n' + 'a' * 12), ('three', 'choice', 'a' * 5))}
    seen = quality.shapes(records, widths)
    want(seen[STORY, 'dialogue'] == [200, 120] and seen[STORY, 'choice'] == [50], 'what the game shows: %s' % seen)
    want(quality.shapes(records, widths, {'shapes': {STORY: {'choice': [40, 90]}}})[STORY, 'choice'] == [50, 90], 'the official texts')
    for name, text, how in (('one', 'b' * 20, quality.SAME_LINES), ('two', 'b' * 20, quality.FEWER_LINES), ('one', 'b' * 12 + '\n' + 'b' * 8, quality.SEEN_LINES), ('one', 'b' * 12 + '\n' + 'b' * 13, quality.UNSEEN_LINES),
                            ('one', 'b' * 21, quality.UNSEEN_LINES), ('one', 'b\nb\nb', quality.UNSEEN_LINES), ('three', 'b\nb', quality.UNSEEN_LINES)):
        want(quality.layout(records[name], text, widths, seen) == how, '%r is told as %s' % (text, quality.layout(records[name], text, widths, seen)))
    made = {STORY: {'one': {'text': 'b' * 12 + '\n' + 'b' * 8, 'state': 'reviewed'}, 'three': {'text': 'b\nb', 'state': 'reviewed'}, 'two': {'text': 'b\nb\nb', 'state': 'pending'}}}
    want(quality.layouts(records, made, widths, seen) == {quality.SEEN_LINES: {'dialogue': ['one']}, quality.UNSEEN_LINES: {'choice': ['three']}}, 'the classes of what is shown')


def own_texts_of_two_meanings():
    uses = {number: [{'script': 'battlescript/x.rsc', 'function': name, 'order': 1, 'kind': context.BATTLE_RANGES[0][2]}] for number, name in ((5, 'a'), (6, 'b'))}
    shown = [['a', 1, 0], ['b', 1, 0]]
    links, against = context.own_links('battlescript/x.fms', shown, uses, ['t'] * 9, ['n'])
    want(not links and list(against) == [0], 'one text for two different ones')
    links, against = context.own_links('battlescript/x.fms', shown[:1], uses, ['t'] * 9, ['n'])
    want(links == {0: (5, context.STRUCTURE)} and not against, 'one text for one')


def other_formats_are_looked_into():
    want(formats.words_in(b'\x01 Select the pilot you want \x00') [0] and not any(formats.words_in(bytes(range(256)) * 40)), 'words, and bytes that are none')
    want(formats.words_in('Select the pilot you want'.encode('utf-16-le'))[0] and formats.words_in('\u305d\u308c\u3067\u3082'.encode('utf-8'))[1], 'words in other encodings')
    want(not any(formats.words_in(b'\x82\xa4' * 9)), 'one value over and over is no word')
    want(formats.streams(video('@SFV', '@SFA', '@SBT', '@SBT')) == {'sound': 1, 'subtitles': 2, 'video': 1}, 'the streams of a video')
    want('broken' in formats.streams(video('@SFV')[:-3]) and 'unknown' in formats.streams(video('@NEW')), 'a cut video and a stream of no known kind')
    bench = Bench()
    bench.good('formats')
    held = bench.read('formats.json')
    want(held['with_words'] == ['battlestagedata/two.fms', 'round/east.orb'], 'the files with words: %s' % held['with_words'])
    kinds = {(ending, holds): number for ending, holds, number in held['kinds']}
    want(kinds['orb', formats.OWN_NAMES] == 1 and kinds['mpd', formats.WORDLESS] == 1 and kinds['fms', formats.WORDLESS] == 1, 'the kinds: %s' % kinds)
    want(held['videos'] == {'movie/opening.usm': {'video': 2}} and held['left_in_packages'] == {USA_UPDATE + ' english': 1}, 'the videos and what was not looked into')


def every_text_has_one_class():
    bench = Bench()
    cat.write_json(bench.out / 'parity.json', {'format': 1, 'tables': [{'build': JAPAN, 'language': 'japanese', 'texts': 9, 'linked': 4}], 'disputed': [[JAPAN, 'japanese', STORY, 'x']] * 3})
    bench.good('parity', '--write')
    report = bench.read('parity.json')
    want(all(sum(row['how'].values()) == row['texts'] for row in report['tables']), 'texts in no class or in two')
    want(report['before'] == {JAPAN + ' japanese': {'texts': 9, 'linked': 4, 'disputed': 3}}, 'what was known before')
    rows = {(row['build'], row['language'], row['table']): row for row in report['tables']}
    want(rows[JAPAN, 'japanese', STORY]['how'].get(context.REGIONAL) == 1, 'the text Japan alone has')
    want(rows[ASIA, 'tchinese', WEAPONS]['how'] == {context.CONTEXT: 3} and rows[ASIA, 'tchinese', WEAPONS]['linked'] == 0, 'what the place alone suggests')
    want(WEAPONS not in bench.read('sources/sources-tchinese.json')['tables'] and len(bench.read('sources/suggested-tchinese.json')['tables'][WEAPONS]) == 3, 'a suggestion is used as a proof')
    bench.good('parity')
    want(bench.read('parity.json')['before'] == report['before'], 'the comparison is lost in the next report')


# ------------------------------------------------------------ who, when and where

def speakers_are_known():
    records, names = shared().records(), cat.ids(STORY, story('English'))

    def who(route, which):
        one = records[names[line_of(route, which)]]
        return one['speaker'], one['character']
    for number, route in enumerate(PLAYED):
        speaker, shown = who(route, 0)
        want((speaker['person'], speaker['by'], speaker['confidence'], speaker['differs'], shown) == (route, 'voice', people.PROVEN, False, people.NAMES[route]), 'the voice of ' + route)
        other = PLAYED[(number + 1) % len(PLAYED)]
        want((who(route, 1)[0]['person'], who(route, 1)[0]['confidence']) == (other, people.LIKELY), 'the other actor of ' + route)
        want(who(route, 2)[0]['manner'] == 'thought' and who(route, 0)[0]['manner'] == 'speech', 'a thought of ' + route)
        speaker, shown = who(route, 3)
        want((speaker['person'], speaker['confidence'], shown) == ('', people.UNKNOWN, 'unknown'), 'nobody knows who this is, and it is not ' + route)
        speaker, _ = who(route, 4)
        want((speaker['person'], speaker['actors'], speaker['differs'], speaker['manner'], speaker['form']) == (PLAYED[(number + 2) % len(PLAYED)], [route], True, 'radio', 'adult'), 'a voice that is not the actor')
    shared_line = records[names[SHARED_LINE]]
    want(shared_line['speaker']['confidence'] == people.AMBIGUOUS and not shared_line['speaker']['person'] and shared_line['speaker']['actors'] == ['gouto', 'kurabe'], 'one of two people was chosen')
    want(shared_line['routes'] == ['kurabe', 'gouto'] and who(people.ENDING, 6)[0]['person'] == '', 'the routes')
    bench = Bench()
    bench.good('characters')
    held, spoken = bench.read('characters.json'), [r for r in records.values() if r['character'] or r['speaker']['actors'] or r['speaker']['voice']]
    want(held['texts'] == len(spoken) == sum(held['confidence'].values()) == sum(held['person'].values()), 'the counts')
    want(sum(held['unknown_by_event'].values()) == held['person']['unknown'] and held['by_event']['roundscript/miura00_01.rsc']['miura'] == 2 and held['actor_and_voice_differ'] == len(PLAYED), 'who speaks in each event')


def events_have_their_year():
    records, names = shared().records(), cat.ids(STORY, story('English'))
    for number, route in enumerate(ROUTES):
        first, second = records[names[line_of(route, 0)]], records[names[line_of(route, 6)]]
        want((first['year'], first['stage']) == (1900 + number if route in PLAYED else None, 5 + number), 'the first event of ' + route)
        want((second['year'], second['stage']) == (None, 5 + number), 'a year nobody told')
    want([records[name]['year'] for name in cat.ids(ARCHIVE, archive_texts())] == [1985] * 3 + [None] * 3, 'the years of the archive')
    want(records[names[0]]['year'] is None and records[names[200]]['stage'] is None, 'an event the lists lack')
    bench = Bench()
    bench.good('continuity', '--write')
    want('| Juro Kurabe | kurabe00_01 | 1900 | 5 |' in (bench.language / 'context' / 'TIMELINE.md').read_text(encoding='utf-8'), 'the timeline')


# ---------------------------------------------------------------- the five batches

def batch_of_route(route):
    return next(batch.id for batch in planner.BATCHES if route in batch.sections)


def five_batches_hold_everything():
    records = shared().records()
    made = planner.units(records)
    want(planner.problems(made, records) == [] and len(planner.BATCHES) == 5, 'the plan: %s' % planner.problems(made, records)[:3])
    where = {record['id']: unit for unit in made for record in unit['records']}
    want(len(where) == sum(len(unit['records']) for unit in made) == len(records), 'texts in no batch or in two')
    names = cat.ids(STORY, story('English'))
    for route in PLAYED + (people.ENDING,):
        want({where[names[line_of(route, which)]]['batch'] for which in range(8)} == {batch_of_route(route)}, 'the story of ' + route)
        want(len({where[names[line_of(route, which)]]['id'] for which in range(6)}) == 1, 'a conversation of %s was split' % route)
    shared_line = records[names[SHARED_LINE]]
    want(where[shared_line['id']]['batch'] == 'PTBR-T04' and planner.also_in(shared_line) == ['PTBR-T02'], 'a scene of two routes')
    for table, text, batch in ((NAMES, PEOPLE[0], 'PTBR-T01'), (WEAPONS, 'English bow', 'PTBR-T01'), (TIPS, tips('English')[0], 'PTBR-T01'), (ARCHIVE, archive_texts()[0], 'PTBR-T05'),
                               (STORY, story('English')[200], 'PTBR-T05'), ('fms/newtable.fms', 'Something new', 'PTBR-T05'), (STORY, story('English')[541], 'PTBR-T01')):
        want(where[id_of(table, text)]['batch'] == batch, '%s is not in %s' % (table, batch))
    want({where[name]['batch'] for name, record in records.items() if record['table'] == 'port'} == {'PTBR-T01'}, 'the texts of the port')
    turned = planner.units(dict(reversed(list(records.items()))))
    want([[r['id'] for r in unit['records']] for unit in turned] == [[r['id'] for r in unit['records']] for unit in made], 'the plan follows the order of the files')
    done = {name: dict(record, state='approved') for name, record in records.items()}
    want([[r['id'] for r in unit['records']] for unit in planner.units(done)] == [[r['id'] for r in unit['records']] for unit in made], 'finished work moves the plan')
    for most in (1, 4, 1000):
        small = planner.units(records, most, 100000)
        want(planner.problems(small, records) == [] and all(len(unit['records']) <= most for unit in small), 'units of %d' % most)
    name, new = said(1, 'A new line.', event='unknown')
    want({unit['batch'] for unit in planner.units(dict(records, **{name: new})) for r in unit['records'] if r['id'] == name} == {'PTBR-T05'}, 'a new text has no batch')
    want(planner.corpus_identity(dict(records, **{name: new})) != planner.corpus_identity(records), 'a new text is not noticed')


def five_batches_are_written():
    bench, records = Bench(), shared().records()
    bench.good('batches')
    want(not (bench.language / 'context' / 'BATCHES.json').exists(), 'written without being asked')
    bench.good('batches', '--write')
    folder = bench.language / 'context'
    total = cat.read_json(folder / 'BATCHES.json')
    want([row['id'] for row in total['batches']] == ['PTBR-T0%d' % number for number in range(1, 6)], 'five batches')
    want(total['records'] == len(records) == sum(row['records'] for row in total['batches']) and total['words'] == sum(r['words'] for r in records.values()), 'the sums')
    want(sorted(name for row in total['batches'] for name in row['protagonists']) == sorted(people.PROTAGONISTS.values()), 'the thirteen protagonists')
    want(all(row['records'] == sum(part['records'] for part in row['sections'].values()) and row['units'] == sum(part['units'] for part in row['sections'].values()) for row in total['batches']), 'the parts')
    want(all(row['estimated_input_tokens'] > 0 and row['state'] == 'pending' and row['next_unit'] for row in total['batches']) and total['next']['unit'] == 'T01-names-0001', 'where the work starts')
    want({path.name for path in (folder / 'batches').iterdir()} == {'PTBR-T0%d.md' % number for number in range(1, 6)} == set(plans.documents(total)), 'the five planning documents')
    want(not any('of the story' in path.read_text(encoding='utf-8') for path in [folder / 'BATCHES.json', folder / 'BATCHES.md'] + list((folder / 'batches').iterdir())), 'a text of the game in the plan')


def wrong_plans_are_seen():
    records = {name: record for name, record in shared().records().items() if record['table'] == STORY}
    made, plan = planner.units(records, 4), planner.BATCHES

    def told(what, units=made, batches_=plan):
        found = planner.problems(units, records, batches_)
        want(any(what in one for one in found), '"%s" is not told: %s' % (what, found[:3]))
    want(planner.problems(made, records) == [], 'a sound plan')
    told('not five', batches_=plan + (plan[4]._replace(id='PTBR-T06'),))
    told('not five', batches_=plan[:4])
    told('Juro Kurabe is in 0 batches', batches_=(plan[0], plan[1]._replace(protagonists=plan[1].protagonists[1:])) + plan[2:])
    told('Juro Kurabe is in 2 batches', batches_=plan[:2] + (plan[2]._replace(protagonists=plan[2].protagonists + ('kurabe',)),) + plan[3:])
    told('waits for itself', batches_=(plan[0]._replace(needs=('PTBR-T05',)),) + plan[1:])
    told('waits for the unknown', batches_=(plan[0]._replace(needs=('PTBR-T09',)),) + plan[1:])
    told('has no batch', units=made[1:])
    told('is in 2 units', units=made + [dict(made[0], id='another')])
    told('two units have one id', units=[dict(made[0], id=made[1]['id'])] + made[1:])
    told('is not in the inventory', units=made + [dict(made[-1], id='another', records=[dict(made[-1]['records'][0], id='nobody')])])
    moved = next(index for index, unit in enumerate(made) if unit['section'] == 'kurabe')
    told('the story of kurabe is split', units=made[:moved] + [dict(made[moved], batch='PTBR-T05')] + made[moved + 1:])
    told('not in the order', units=made[::-1])


# ------------------------------------------------------------------- the sessions

def said(number, source, who='kurabe', year=1985, event='roundscript/kurabe00_01.rsc', function='main', **more):
    """(id, record) of a made-up line."""
    name = 'scripttext-%010d-0' % number
    speaker = dict(people.speaker([], None, ''), person=who, name=people.NAMES.get(who, ''), confidence=people.PROVEN if who else people.UNKNOWN, manner='speech')
    speaker.update(more.pop('speaker', {}))
    record = {'id': name, 'table': STORY, 'category': context.REMEMBRANCE, 'subcategory': 'dialogue', 'source': source, 'characters': len(source), 'words': inv.words(source),
              'character': speaker['name'] or 'unknown', 'actor': '', 'speaker': speaker, 'routes': [people.route(event)] if people.route(event) else [], 'event': event, 'year': year, 'stage': None,
              'uses': [{'script': event, 'function': function, 'order': number, 'command': 'amsg_id', 'kind': 'dialogue', 'actor': ''}], 'formats': markup.formats(source),
              'markup': markup.markup(source), 'lines': source.count('\n') + 1, 'places': [[USA, number, 0]], 'state': 'pending', 'review': ''}
    return name, dict(record, **more)


def translated(sheet, upto=None, state='reviewed'):
    """The sheet with its first texts translated."""
    for entry in sheet['entries'][:upto]:
        entry.update(translation='Linha %s da hist\u00f3ria.' % entry['source'].split()[2], state=state)
    return sheet


def another_session_goes_on():
    first = Bench()
    first.good('glossary', 'approve', 'zebra', '--why', 'the animal')
    sheet = translated(first.take('--batch', 'PTBR-T02'), 3)
    want(sheet['unit'] == 'T02-kurabe-0001' and len(sheet['entries']) == 8, 'the first unit of the second batch')
    first.good('batch', 'import', first.sheet_file(sheet))
    first.good('handoff', 'decisions', 'Keep the tone of the first scene.')
    first.good('handoff', 'next', 'The choice at the end.')
    kept = first.held()

    second = Bench(language=first.language)  # nothing but the language folder
    text = second.good('resume')
    want('next T02-kurabe-0001 of PTBR-T02, 5 texts left' in text and '0 disagreements' in text, 'where the second session starts: ' + text)
    handoff = (second.language / 'context' / 'SESSION_HANDOFF.md').read_text(encoding='utf-8')
    want(all(part in handoff for part in ('T02-kurabe-0001', 'Faltam 5 de 8', 'Keep the tone', 'The choice at the end', 'Juro Kurabe', 'kurabe00_01', 'TRANSLATION_GUIDE.md')), 'the handoff: ' + handoff)
    want('of the story' not in handoff, 'a text of the game in the handoff')
    again = second.take()
    want(again['unit'] == sheet['unit'] and [e['translation'] for e in again['entries']] == [e['translation'] for e in sheet['entries']], 'the work of the first session is asked for again')
    want('advice' not in json.dumps(again['glossary']) and len(again['context']['people']) < 6, 'more context than the unit needs')
    second.good('batch', 'import', second.sheet_file(translated(again)))
    want('next T02-yakushiji-0001 of PTBR-T02' in second.good('resume') and '1 units done' in second.text, 'the unit after it: ' + second.text)
    want(all(second.held()[name] == entry for name, entry in kept.items()) and not (second.language / 'history').exists(), 'finished texts were made again')
    # The shortened view of a session is the same command again: nothing depends on what was said in it.
    told = [[line for line in second.good('resume').splitlines() if not line.startswith('note:')] for _ in range(2)]
    want(told[0] == told[1], 'resuming twice changes something')


def cut_sessions_are_repaired():
    bench = Bench()
    progress = bench.language / 'context' / session.PROGRESS
    bench.good('batch', 'import', bench.sheet_file(translated(bench.take('--batch', 'PTBR-T02'))))
    bench.good('handoff', 'doubts', 'Who calls?')
    left = translated(bench.take(), 2)
    cat.write_json(bench.out / 'batches' / (left['unit'] + '.json'), left)
    want('the sheet %s has 2 texts that were not brought in' % left['unit'] in bench.good('resume') and 'next ' + left['unit'] in bench.text, 'a unit that was cut in the middle: ' + bench.text)
    whole = cat.read_json(progress)
    want(whole['done'] == ['T02-kurabe-0001'] and whole['active']['unit'] == left['unit'], 'the journal')
    for broken in (progress.read_bytes()[:60], b'', b'{"format": 9}'):
        progress.write_bytes(broken)
        want('the one before it is used' in bench.good('resume') and '1 units done' in bench.text and cat.read_json(progress)['done'] == whole['done'], 'a journal that was cut: ' + bench.text)
    want(cat.read_json(progress)['notes']['doubts'] == ['Who calls?'], 'the notes are gone')
    progress.write_bytes(b'{')
    (progress.parent / kn.KEPT / session.PROGRESS).write_bytes(b'{')
    want('counted again' in bench.good('resume') and '1 units done' in bench.text and cat.read_json(progress)['done'] == whole['done'], 'the work is lost with its journal: ' + bench.text)

    def wrong(**changes):
        cat.write_json(progress, dict(cat.read_json(progress), **changes))
        return bench.good('resume')
    want('T02-fuyusaka-0001 is marked as done and 8 of its texts are not' in wrong(done=whole['done'] + ['T02-fuyusaka-0001']), 'done without a translation: ' + bench.text)
    want('T02-kurabe-0001 is done and was not recorded' in wrong(done=[]), 'translated and not recorded: ' + bench.text)
    want('T02-kurabe-0999 was done and is no unit' in wrong(done=['T02-kurabe-0001', 'T02-kurabe-0999']), 'a unit of another plan: ' + bench.text)
    want('T09-x-0001 was being worked on' in wrong(active={'unit': 'T09-x-0001'}), 'an unknown open unit: ' + bench.text)
    want('the texts of the game changed' in wrong(corpus='0' * 16), 'the plan of another inventory: ' + bench.text)
    want('0 disagreements' in bench.good('resume') and cat.read_json(progress)['done'] == whole['done'], 'what was wrong was not repaired')


def writes_are_whole_or_nothing():
    folder = world.new('kept')
    kn.write_kept(folder, 'X.json', {'format': 1, 'value': 1})
    replace, os.replace = os.replace, broken_disk
    try:
        with contextlib.suppress(OSError):
            kn.write_kept(folder, 'X.json', {'format': 1, 'value': 2})
            want(False, 'the disk did not break')
    finally:
        os.replace = replace
    want(kn.read_kept(folder, 'X.json') == ({'format': 1, 'value': 1}, 'whole'), 'a write that was cut short')
    want(not [path for path in made_up.contents(folder) if path.name.endswith('.part')], 'a part is left')
    kn.write_kept(folder, 'X.json', {'format': 1, 'value': 2})
    (folder / 'X.json').write_bytes(b'{"format": 1, "val')
    want(kn.read_kept(folder, 'X.json') == ({'format': 1, 'value': 1}, 'recovered') and kn.read_kept(folder, 'Y.json') == (None, 'absent'), 'the last file that was whole')
    (folder / kn.KEPT / 'X.json').unlink()
    with contextlib.suppress(kn.KnowledgeError):
        kn.read_kept(folder, 'X.json')
        want(False, 'a broken file was taken for an empty one')


def broken_disk(*_):
    raise OSError('the disk is gone')


def broken_histories_stop_an_import():
    source = tips('English')[0]
    name = id_of(TIPS, source)
    other = {'format': 1, 'table': MESSAGES, 'entries': {}}
    for what, contents in (('empty', b''), ('cut', b'{"format": 1, "ent'), ('of another format', b'{"format": 2}'), ('no history', b'[]'), ('of another table', json.dumps(other).encode())):
        bench = Bench()
        bench.import_([entry_for(source, 'Conselho @#(0)')])
        file = bench.language / 'history' / 'tips.json'
        file.parent.mkdir()
        file.write_bytes(contents)
        bench.import_([entry_for(source, 'Outro conselho @#(0)')])
        want(bench.code == 1 and bench.held()[name]['text'] == 'Conselho @#(0)' and file.read_bytes() == contents, 'a history that is %s: %s' % (what, bench.text))


def cut_imports_lose_nothing():
    bench, source = Bench(), tips('English')[0]
    name, history = id_of(TIPS, source), bench.language / 'history' / 'tips.json'
    bench.import_([entry_for(source, 'Conselho @#(0)')])
    write, cat.write_translations = cat.write_translations, broken_disk
    try:
        bench.import_([entry_for(source, 'Outro conselho @#(0)')])
    finally:
        cat.write_translations = write
    want(bench.code == 1 and bench.held()[name]['text'] == 'Conselho @#(0)', 'an import that was cut short')
    want(history.is_file() and [one['text'] for one in cat.read_json(history)['entries'][name]] == ['Conselho @#(0)'], 'the earlier translation was not kept first')
    bench.import_([entry_for(source, 'Outro conselho @#(0)')])
    want(bench.code == 0 and bench.held()[name]['text'] == 'Outro conselho @#(0)' and len(cat.read_json(history)['entries'][name]) == 1, 'the same import again')


# ------------------------------------------------------------- what was decided

def glossary_changes_are_followed():
    bench, sources = Bench(), tips('English')
    ids_ = [id_of(TIPS, source) for source in sources]
    bench.import_([entry_for(sources[0], 'Conselho @#(0)', state='reviewed'), entry_for(sources[1], 'Conselho @#(1)', state='approved')])
    bench.good('resume')
    bench.bad('glossary', 'revise', 'advice', 'dica', says='say why it changes')
    want(kn.Knowledge(bench.language / 'context').terms[0]['translation'] == 'conselho', 'a term changed without a reason')
    text = bench.good('glossary', 'revise', 'advice', 'dica', '--why', 'shorter')
    want('4 texts mention it, 2 translations wait' in text, 'who has the term: ' + text)
    held = bench.held()
    want(held[ids_[0]] == {'text': 'Conselho @#(0)', 'state': 'needs_review'} and held[ids_[1]] == {'text': 'Conselho @#(1)', 'state': 'approved'}, 'the translations with the old term: %s' % held)
    waiting = [(one['id'], one['code']) for one in cat.read_json(bench.language / 'context' / quality.REVIEW)['items']]
    want(waiting == [(ids_[1], quality.BY_HAND)], 'an approved translation waits for a person')
    term = kn.Knowledge(bench.language / 'context').terms[0]
    want(term['revisions'] == [{'was': 'conselho', 'why_then': 'made up', 'why_changed': 'shorter', 'batch': 'PTBR-T01'}], 'the reason of the change')
    want('the glossary changed since the last session' in bench.good('resume') and 'next T01-system' not in bench.text, 'the next session is not told: ' + bench.text)
    want('| advice | dica |' in (bench.language / 'context' / 'GLOSSARY.md').read_text(encoding='utf-8'), 'the glossary for people')


def decision(name, text, topic='Address', state='approved', **more):
    one = dict(json.loads(json.dumps(kn.DECISION)), id=name, topic=topic, decision=text, why='made up', batch='PTBR-T02', state=state, **more)
    one['seal'] = kn.seal(one) if state == 'approved' else ''
    return one


def decisions_are_kept():
    bench = Bench()
    folder = bench.language / 'context'

    def write(*held):
        cat.write_json(folder / kn.DECISIONS, {'format': 1, 'decisions': list(held)})
    write(decision('d1', 'voc\u00ea', state='proposed'))
    bench.good('continuity', 'approve', 'd1', '--why', 'they are friends')
    want(kn.Knowledge(folder).decisions[0]['state'] == 'approved' and 'd1' in bench.good('continuity', 'show', 'address'), 'an approved decision')
    write(dict(cat.read_json(folder / kn.DECISIONS)['decisions'][0], decision='senhor'))
    bench.bad('continuity', says='d1 was changed without a reason')
    write(decision('d1', 'voc\u00ea'))
    bench.bad('continuity', 'revise', 'd1', 'senhor', says='say why it changes')
    bench.good('continuity', 'revise', 'd1', 'senhor', '--why', 'the Japanese is formal', '--batch', 'PTBR-T03')
    one = kn.Knowledge(folder).decisions[0]
    want(one['decision'] == 'senhor' and one['revisions'] == [{'was': 'voc\u00ea', 'why_then': 'made up', 'why_changed': 'the Japanese is formal', 'batch': 'PTBR-T03'}], 'what was decided before')
    bench.good('continuity')
    write(decision('d1', 'voc\u00ea'), decision('d2', 'senhor'))
    bench.bad('continuity', says='d1 and d2 decide "Address" in different ways')
    write(decision('d1', 'voc\u00ea', characters=['kurabe']), decision('d2', 'senhor', characters=['miura']))
    bench.good('continuity')


def claims_need_evidence():
    folder = world.language() / 'context'
    events = {'roundscript/kurabe00_01.rsc', 'roundscript/kurabe00_02.rsc'}

    def told(what, change):
        held = kn.Knowledge(folder)
        change(held)
        found = kn.problems(held, events)
        want(any(what in one for one in found), '"%s" is not told: %s' % (what, found[:3]))
    relation = dict(json.loads(json.dumps(kn.RELATION)), **{'from': 'kurabe', 'to': 'miura', 'kind': 'friendship', 'evidence': ['x']})
    event = json.loads(json.dumps(kn.EVENT))
    want(kn.problems(kn.Knowledge(folder), events) == [], 'a sound folder')
    told('personality without evidence', lambda held: held.characters[0]['personality'].append({'text': 'calm', 'evidence': []}))
    told('has no sheet', lambda held: held.characters.pop(0))
    told('has 2 sheets', lambda held: held.characters.append(held.characters[0]))
    told('a hidden fact needs', lambda held: held.characters[0]['spoilers'].append({'words': ['x']}))
    told('a relation without evidence', lambda held: held.relations.append(dict(relation, evidence=[])))
    told('somebody without a sheet', lambda held: held.relations.append(dict(relation, to='nobody')))
    told('2 relations from the same event', lambda held: held.relations.extend([relation, relation]))
    told('told without evidence', lambda held: held.events.update({'roundscript/kurabe00_01.rsc': dict(event, summary='x')}))
    told('is no event of the game', lambda held: held.events.update({'roundscript/x00_01.rsc': dict(event, evidence=['x'])}))
    told('requires itself', lambda held: held.events.update({'roundscript/kurabe00_01.rsc': dict(event, requires=['roundscript/kurabe00_02.rsc'], evidence=['x']),
                                                            'roundscript/kurabe00_02.rsc': dict(event, requires=['roundscript/kurabe00_01.rsc'], evidence=['x'])}))
    told('depends on itself', lambda held: (held.terms[0].update(depends_on=['zebra']), held.terms[1].update(depends_on=['advice'])))
    told('is decided 2 times', lambda held: held.terms.append(dict(held.terms[0], id='again')))
    told('its translation is forbidden', lambda held: held.terms[0].update(forbidden=['conselho']))


def repository_context_is_sound():
    folder = ROOT / 'localization' / 'pt-BR' / 'context'
    held = kn.Knowledge(folder)
    want(kn.problems(held) == [] and not held.recovered, 'the files of the repository: %s' % kn.problems(held)[:3])
    want(all((folder / name).is_file() for name in kn.WRITTEN + kn.GENERATED + tuple(kn.LISTS) + (session.PROGRESS, quality.REVIEW, 'BATCHES.json', 'BATCHES.md', 'CONTEXT.md', 'SESSION_HANDOFF.md')), 'a file is missing')
    made = kn.markdown(held)
    stale = [name for name in kn.GENERATED if name != 'TIMELINE.md' and (folder / name).read_text(encoding='utf-8') != made[name]]
    want(not stale, 'generated files that differ from their sources: %s' % stale)
    total = cat.read_json(folder / 'BATCHES.json')
    want([row['id'] for row in total['batches']] == list(planner.IDS) and all((folder / 'batches' / name).read_text(encoding='utf-8') == text for name, text in plans.documents(total).items()), 'the plan')
    want((folder / 'BATCHES.md').read_text(encoding='utf-8') == planner.as_markdown(total), 'the plan for people')
    want(not (ROOT / 'localization' / 'pt-BR' / 'glossary.json').exists(), 'two glossaries')


# ------------------------------------------------------- the context of one unit

def units_get_what_they_need():
    folder = world.language() / 'context'
    held = kn.Knowledge(folder)
    first, second = 'roundscript/kurabe00_01.rsc', 'roundscript/kurabe00_02.rsc'
    records = dict([said(1, 'Good morning.', event=first), said(2, 'You are late.', 'fuyusaka', event=first), said(3, 'Who is there?', '', event=first),
                    said(4, 'It is me.', event=second, function='call'), said(5, 'I know that voice.', 'miura', event=second, function='call', speaker={'differs': True})])
    sheet_of = {one['id']: one for one in held.characters}
    sheet_of['miura']['spoilers'].append({'words': ['irm\u00e3o'], 'events': [second], 'why': 'told later'})
    sheet_of['ogata']['spoilers'].append({'words': ['x'], 'events': ['roundscript/ogata00_01.rsc']})
    relation = dict(json.loads(json.dumps(kn.RELATION)), evidence=['x'], kind='friendship')
    held.relations += [dict(relation, **{'from': 'kurabe', 'to': 'fuyusaka'}), dict(relation, **{'from': 'ogata', 'to': 'kurabe'})]
    held.decisions += [decision('d1', 'a', characters=['fuyusaka']), decision('d2', 'b', characters=['ogata']), decision('d3', 'c', state='proposed', characters=['kurabe'])]
    unit = planner.units(records)[0]
    out = session.package(unit, records, {}, held, memory.Memory(records, {}), {})
    about = out['context']
    want([one['id'] for one in about['people']] == ['kurabe', 'fuyusaka', 'miura'] and [(one['from'], one['to']) for one in about['relations']] == [('kurabe', 'fuyusaka')], 'the people of a unit')
    want([one['id'] for one in about['decisions']] == ['d1'], 'the decisions of a unit')
    want([(one['about'], one['words']) for one in about['must_not_reveal']] == [('miura', ['irm\u00e3o'])], 'what must not be told')
    want([(scene['event'], scene['speakers']) for scene in out['scenes']] == [(first, ['fuyusaka', 'kurabe']), (second, ['kurabe', 'miura'])], 'who is in each scene')
    want(out['entries'][2]['confidence'] == people.UNKNOWN and out['entries'][2]['character'] == 'unknown' and 'confidence' not in out['entries'][0], 'a speaker nobody knows')
    want(about['route_of'] == 'Juro Kurabe' and 'the files do not prove it' in about['who_speaks_to_whom'] and out['estimated_tokens'] > 100, 'the rest')


def memory_offers_and_never_decides():
    records = dict([said(1, 'I remember that summer day.'), said(2, 'I remember that summer day.', 'miura'), said(3, 'I remember that summer day.', year=1944), said(4, 'I remember that summer day.'),
                    said(5, 'I remember that summer night.', 'ogata'), said(6, 'Something else entirely, friend.')])
    names = list(records)
    done = {STORY: {names[0]: {'text': 'Eu me lembro daquele dia.', 'state': 'approved'}}}
    held = memory.Memory(records, done)

    def offer(number):
        return [(one['id'], one['how'], one['differs_in']) for one in held.find(records[names[number]])]
    want(offer(3) == [(names[0], memory.SAME, [])], 'the same words in the same context')
    want(offer(1) == [(names[0], memory.ELSEWHERE, ['speaker'])], 'the same words of somebody else')
    want(offer(2) == [(names[0], memory.ELSEWHERE, ['year'])], 'the same words of the same person in another year')
    want([one[1] for one in offer(4)] == [memory.SIMILAR] and offer(5) == [] and offer(0) == [], 'words that are alike')
    unknown = said(7, 'I remember that summer day.', '')[1]
    want(held.find(unknown)[0]['how'] == memory.ELSEWHERE, 'a speaker nobody knows is not the same one')
    unit = planner.units(records)[0]
    out = session.package(unit, records, done, kn.Knowledge(world.language() / 'context'), held, {})
    want([entry['translation'] for entry in out['entries']] == ['Eu me lembro daquele dia.'] + [''] * 5, 'an earlier translation was put in by itself')
    want(names[1] in out['context']['translated_before'], 'an earlier translation is not offered')
    several = memory.Memory(records, {STORY: {names[0]: {'text': 'A', 'state': 'translated'}, names[1]: {'text': 'B', 'state': 'translated'}, names[2]: {'text': 'C', 'state': 'blocked'}}}).several_senses()
    want(list(several.values()) == [{'A': [names[0]], 'B': [names[1]]}], 'the words with several translations')


def inconsistencies_are_seen():
    held = kn.Knowledge(world.language() / 'context')
    held.terms.append(dict(json.loads(json.dumps(kn.TERM)), id='sentinel', source='Sentinel', translation='Sentinela', plural='Sentinelas', gender='f', forbidden=['Vigia'], category='sentinel', state='approved',
                           why='x'))
    held.decisions.append(decision('d1', 'no slang', avoid=['bagulho'], characters=['kurabe']))
    held.relations.append(dict(json.loads(json.dumps(kn.RELATION)), **{'from': 'kurabe', 'to': 'fuyusaka', 'kind': 'friendship', 'avoid': ['senhora'], 'evidence': ['x']}))
    next(one for one in held.characters if one['id'] == 'miura')['spoilers'].append({'words': ['irm\u00e3o'], 'events': ['roundscript/kurabe00_01.rsc']})

    def codes(*pairs, state='translated'):
        records = dict(said(number, *pair[0]) if isinstance(pair[0], tuple) else said(number, pair[0]) for number, pair in enumerate(pairs, 1))
        records.update([said(90, 'Hello.', 'fuyusaka')])
        made = {STORY: {name: {'text': pair[1], 'state': state} for name, pair in zip(records, pairs)}}
        return {(one['level'], one['code']) for one in quality.findings(records, made, held)}
    fails, alerts = quality.FAILURE, quality.ALERT
    want(codes(("I don't know.", 'Eu n\u00e3o sei.'), ('The Sentinel fell.', 'A Sentinela caiu.'), ('Wait here with me now, please.', 'Espere aqui comigo, por favor.')) == set(), 'sound translations are blamed')
    for pairs, expected in ((((('Where did you go yesterday evening?'), 'Where did you go yesterday evening?'),), (fails, 'untranslated')),
                            ((("I don't know.", 'Eu nao sei.'),), (alerts, 'accent')), ((('The user left.', 'O utilizador saiu.'),), (alerts, 'european')),
                            ((('I never thought that we would see each other here again.', 'Nunca.'),), (alerts, 'cut')), ((('The Sentinel fell.', 'A Vigia caiu.'),), (fails, 'forbidden')),
                            ((('The Sentinel fell.', 'Ela caiu.'),), (alerts, 'term')), ((('The Sentinel fell.', 'O Sentinela caiu.'),), (alerts, 'gender')),
                            ((('The Sentinels fell.', 'A Sentinela caiu.'),), (alerts, 'number')), ((('That thing fell.', 'Aquele bagulho caiu.'),), (fails, 'decision')),
                            ((('He is here.', 'Meu irm\u00e3o chegou.'),), (fails, 'spoiler')), ((('Good night.', 'Boa noite, senhora.'),), (alerts, 'treatment')),
                            ((('Good night.', 'Boa noite.'), ('Good night.', 'Tenha uma boa noite.')), (alerts, 'contradictory')),
                            ((('Close the door.', 'Feche agora essa porta.'), ('Open the door.', 'Feche agora essa porta.')), (alerts, 'same text')), ((('It has %d.', 'Tem.'),), (fails, 'format')),
                            ((('Go...\n\uff1eHome\n\uff1eNot yet', 'Ir...\n\uff1ePara casa'),), (fails, 'choices')), ((('<<School>> <Roof>', '<<Escola >>Terra\u00e7o'),), (fails, 'caption'))):
        want(expected in codes(*pairs), '%s is not seen: %s' % (expected[1], codes(*pairs)))
    broken = '<<Sector *3>> Destroyed City>'  # as the game has it, without the mark that opens the second part
    want((fails, 'caption') not in codes((broken, '<<Setor *3>> <Cidade destru\u00edda>')), 'a mark the game forgot may be put back')
    want((fails, 'caption') in codes((broken, '<<Setor *3>> Cidade destru\u00edda>')), 'and has to be')
    want((alerts, 'contradictory') not in codes((('Good night.', 'kurabe'), 'Boa noite.'), (('Good night.', 'miura'), 'Durma bem.')), 'two people may say it in two ways')
    want((alerts, 'contradictory') not in codes((('Good night.', 'kurabe', 1985), 'Boa noite.'), (('Good night.', 'kurabe', 1944), 'Durma bem.')), 'and one person in two times')
    want(codes(('Text.', 'Eu nao sei.'), state='stale') == {(fails, 'stale')}, 'a text whose original changed')
    want([one['code'] for one in quality.findings({}, {STORY: {'scripttext-x-0': {'text': 'a', 'state': 'translated'}}}, held)] == ['orphan'], 'a translation of nothing')


def questions_stay_answered():
    held = kn.Knowledge(world.language() / 'context')
    name, record = said(1, "I don't know.")
    records = {name: record}

    def asked(text, former=None):
        made = {STORY: {name: {'text': text, 'state': 'reviewed'}}}
        return quality.queue(former, quality.findings(records, made, held), made, records)
    first = asked('Eu nao sei.')
    want([(one['state'], one['code'], one['batch']) for one in first['items']] == [('open', 'accent', 'PTBR-T02')], 'an open question')
    with contextlib.suppress(kn.KnowledgeError):
        quality.settle(first, name, 'accent', ' ')
        want(False, 'settled without an answer')
    want(quality.settle(first, name, 'accent', 'the way they write') == 1, 'an answer')
    again = asked('Eu nao sei.', first)
    want([(one['state'], one.get('answer')) for one in again['items']] == [('settled', 'the way they write')], 'an answered question is asked again')
    want([one['state'] for one in asked('Eu nao sei nada.', again)['items']] == ['open'], 'the answer to another text is kept')
    broken = asked("I don't know.", None)
    quality.ask(broken, name, 'Is it a joke?', 'PTBR-T02')
    want([one['code'] for one in asked('Eu n\u00e3o sei.', broken)['items']] == [quality.BY_HAND], 'what a person asked is forgotten')
    failed = quality.queue(None, [{'id': name, 'level': quality.FAILURE, 'code': 'format', 'detail': 'x'}], {}, records)
    with contextlib.suppress(kn.KnowledgeError):
        quality.settle(failed, name, 'format', 'it is fine')
        want(False, 'a broken rule was talked away')


def reviewed_work_is_protected():
    bench, line = Bench(), story('English')[SHARED_LINE]
    name = id_of(STORY, line)
    bench.import_([entry_for(line, 'Linha dos dois.', STORY, state='reviewed')], batch='PTBR-T04')
    want(bench.code == 0, bench.text)
    other = [entry_for(line, 'Outra linha.', STORY, state='translated')]
    text = bench.import_(other, batch='PTBR-T02')
    want(bench.code == 1 and 'needs a reason' in text and bench.held()[name] == {'text': 'Linha dos dois.', 'state': 'reviewed'}, 'another batch changed a reviewed text: ' + text)
    bench.import_([entry_for(line, 'Linha dos dois.', STORY, state='approved')], batch='PTBR-T04')
    text = bench.import_(other, batch='PTBR-T04')
    want(bench.code == 1 and 'is approved' in text, 'an approved text was changed: ' + text)
    bench.import_(other, '--why', 'the scene in the other route', batch='PTBR-T02')
    history = cat.read_json(bench.language / 'history' / 'scripttext.json')['entries'][name]
    want(bench.code == 0 and bench.held()[name]['text'] == 'Outra linha.' and history[-1] == {'text': 'Linha dos dois.', 'state': 'approved', 'why_changed': 'the scene in the other route'}, 'a change with its reason')


def new_versions_keep_the_work():
    before = Bench(updates=world.new('updates'))
    before.import_([entry_for(tips('English')[0], 'Conselho @#(0)', state='approved'), entry_for(messages('English')[0], 'Continuar', MESSAGES, state='reviewed')])
    before.good('batches', '--write')
    kept, total = before.held(), cat.read_json(before.language / 'context' / 'BATCHES.json')
    after = Bench(language=before.language)
    want('the texts of the game changed' in after.good('resume') and after.held() == kept, 'another inventory: ' + after.text)
    after.good('batches', '--write')
    now = cat.read_json(after.language / 'context' / 'BATCHES.json')
    want(now['records'] == total['records'] + 2 and now['corpus'] != total['corpus'], 'the two texts of the update')
    want(now['batches'][0]['records'] == total['batches'][0]['records'] + 2 and [row['records'] for row in now['batches'][1:]] == [row['records'] for row in total['batches'][1:]], 'the batch of the new texts')
    want((now['batches'][0]['validated'], now['batches'][0]['reviewed']) == (1, 2) and after.held() == kept, 'the translations after a new version')


# ------------------------------------------------------- what is kept on the disk

def refused(what, attempt):
    try:
        attempt()
    except storage.StorageError as error:
        return str(error)
    raise Broken('%s was not refused' % what)


@contextlib.contextmanager
def guarded(*roots, **limits):
    try:
        yield storage.start(roots, **limits)
    finally:
        storage.stop()


def link_folder(target, link):
    try:
        os.symlink(str(target), str(link), target_is_directory=True)
    except OSError:  # Windows, without the right to make symbolic links
        import _winapi
        _winapi.CreateJunction(str(target), str(link))


def large_copies_are_refused():
    folder = world.new('guard')
    archive = 'ROBO_US.CPK'
    with guarded(folder, most_file=1000, most_run=1500) as guard:
        told = refused('a copy of an archive', lambda: guard.allow(folder / 'updates' / archive, 3860292400, 'taking texts'))
        want(all(part in told for part in (archive, '3860292400', 'taking texts', 'localization tools')), 'what the refusal tells: ' + told)
        for start in (b'CPK \0', b'\x7fCNT\0'):
            for name in (archive, 'texts.bin', 'picture.png', 'none'):
                refused('a whole archive called ' + name, lambda: storage.write(folder / name, start))
        refused('a large file', lambda: storage.write(folder / 'large.json', bytes(1001)))
        refused('a copy among the games', lambda: storage.write(folder / 'games' / USA / 'small.txt', b'x'))
        refused('a file in another place', lambda: storage.write(folder.parent / 'elsewhere.txt', b'x'))
        refused('a file in another place', lambda: storage.write(folder / '..' / 'elsewhere.txt', b'x'))
        want(not folder.exists(), 'something was left by a refusal')
        storage.write(folder / 'one.json', bytes(1000))
        refused('a run that grows', lambda: storage.write(folder / 'two.json', bytes(501)))
        want(guard.written == 1000 and guard.files == 1 and [path.name for path in made_up.contents(folder)] == ['one.json'], 'what was written')


def unannounced_writes_are_refused():
    folder, player = world.new('guard'), world.new('player')
    for one in (folder, player):
        one.mkdir(parents=True)
        (one / 'held.bin').write_bytes(b'held')
    before = made_up.contents(folder), made_up.contents(player)
    ours, theirs = folder / 'held.bin', player / 'held.bin'
    with guarded(folder):
        for what, attempt in (('open', lambda: open(str(folder / 'new.bin'), 'wb')), ('append', lambda: open(str(ours), 'ab')), ('update', lambda: open(str(theirs), 'r+b')),
                              ('os.open', lambda: os.open(str(folder / 'new.bin'), os.O_CREAT | os.O_WRONLY)), ('write_bytes', lambda: (folder / 'new.bin').write_bytes(b'x')),
                              ('copyfile', lambda: shutil.copyfile(str(theirs), str(folder / 'copy.bin'))), ('copytree', lambda: shutil.copytree(str(player), str(folder / 'copies'))),
                              ('truncate', lambda: os.truncate(str(theirs), 1 << 32)), ('link', lambda: os.link(str(theirs), str(folder / 'second.bin'))),
                              ('symlink', lambda: os.symlink(str(theirs), str(folder / 'link.bin')))):
            refused(what, attempt)
        want(ours.read_bytes() == b'held', 'reading is refused')
    want((made_up.contents(folder), made_up.contents(player)) == before, 'a refused write changed something')
    (folder / 'new.bin').write_bytes(b'x')  # the guard ends with the tool


def links_keep_the_players_files():
    folder, player = world.new('guard'), world.new('player')
    for one in (folder, player):
        one.mkdir(parents=True)
    (player / 'save.dat').write_bytes(b'{"identity": the player\'s')
    link_folder(player, folder / 'updates')
    os.link(str(player / 'save.dat'), str(folder / 'known.json'))
    with guarded(folder):
        refused('a write through a link', lambda: storage.write(folder / 'updates' / 'save.dat', b'x'))
        refused('a new file behind a link', lambda: storage.write(folder / 'updates' / 'new.dat', b'x'))
        refused('a second name', lambda: storage.write(folder / 'known.json', b'x'))
    want(not storage.forget(folder / 'known.json', b'{"identity"') and not storage.forget(folder / 'updates', b''), 'something of the player was deleted')
    want([path.name for path in player.iterdir()] == ['save.dat'] and (player / 'save.dat').read_bytes().startswith(b'{"identity"'), 'the player\'s files')


def what_is_kept_is_on_the_drive():
    folder, synced, before = world.new('kept'), [], storage.sync
    bench = Bench()  # before the count: making its language folder is durable work
    storage.sync = synced.append
    try:
        cat.write_json(folder / 'kept.json', {'a': 1})
        want(len(synced) == 1, 'work of a person that a power cut could take')
        cat.write_json(folder / 'report.json', {'a': 1}, durable=False)
        bench.good('coverage')
        want(len(synced) == 1, 'reports wait for the drive')
    finally:
        storage.sync = before


def packs_are_whole():
    updates = world.new('updates')
    name = world.loose(USA_UPDATE, 'ROBO_PATCH_US.CPK', {'FMS/sysmsg.fms': fmsb.build(world.newer)}, {'Shader/big.bin': 5000}, updates=updates)
    place, data, index, reference = updates / USA_UPDATE / 'ROBO_PATCH_US.CPK', *(updates / part for part in ('archives/%s.bin' % name, 'archives/%s.json' % name, USA_UPDATE + '/ROBO_PATCH_US.CPK.json'))
    pack, held = game_files.Pack(place), {file: file.read_bytes() for file in (data, index, reference)}
    want(pack.read(pack.by_path['fms/sysmsg.fms']) == fmsb.build(world.newer) and pack.where(pack.by_path['shader/big.bin']) is None, 'what a pack has')
    with contextlib.suppress(game_files.GameError):
        pack.read(pack.by_path['shader/big.bin'])
        want(False, 'a file that is not here was read')
    bench, changed = Bench(updates=updates), bytearray(held[data])
    changed[20] ^= 1
    want('skipped: USA ' + USA_UPDATE not in bench.good('extract'), 'a whole pack')
    for what, file, contents in (('changed', data, bytes(changed)), ('cut', data, held[data][:-1]), ('of another archive', index, held[index].replace(b'ROBO_PATCH_US', b'ROBO_PATCH_FR')),
                                 ('without its bytes', data, None), ('without its list', index, None), ('of an older format', reference, held[reference].replace(b'3', b'2', 1)),
                                 ('cut in its reference', reference, held[reference][:9]), ('that leads elsewhere', reference, b'{"format": 3, "pack": "../../x"}')):
        if contents is None:
            file.unlink()
        else:
            file.write_bytes(contents)
        text = bench.good('extract')
        want('skipped: USA ' + USA_UPDATE in text and '3 versions read' in text, 'a pack %s: %s' % (what, text))
        file.write_bytes(held[file])
    want('skipped: USA ' + USA_UPDATE not in bench.good('extract'), 'the pack made whole again')


def nothing_is_read_twice():
    prepared = world.new('prepared')
    shutil.copytree(str(world.prepared), str(prepared))
    bench = Bench(prepared, updates=world.new('updates'))
    world.loose(USA_UPDATE, 'ROBO_PATCH_US.CPK', {'FMS/sysmsg.fms': fmsb.build(world.newer)}, updates=bench.updates)

    def counted(*command):
        bench.good(*command)
        return dict(storage.counts)
    first = [counted('extract'), counted('formats'), counted('fonts')]
    want(first[0]['scans made'] == 5 and all(one['bytes read from the game'] > 0 for one in first), 'the first run: %s' % first)
    size = {path: len(data) for path, data in made_up.contents(bench.out).items()}
    again = [counted('extract'), counted('formats'), counted('fonts')]
    want([one.get('bytes read from the game', 0) for one in again] == [0, 0, 0] and again[0]['scans used again'] == 5 and again[1]['archives not read again'] > 0, 'the second run: %s' % again)
    want({path: len(data) for path, data in made_up.contents(bench.out).items()} == size, 'a run that finds nothing new makes the folder grow')
    world.loose(USA_UPDATE, 'ROBO_PATCH_US.CPK', {'FMS/sysmsg.fms': fmsb.build(world.newer + ['one more'])}, updates=bench.updates)
    changed = counted('extract')
    want(changed['scans made'] == 1 and changed['scans used again'] == 4, 'one version changed: %s' % changed)


def caches_are_made_whole_again():
    first = Bench()
    first.good('extract')
    scans = first.out / 'scans'
    old, foreign = scans / (USA + '-english.json'), scans / (JAPAN + '-japanese.json')
    old.write_bytes(b'{"identity": "x", "scan": {}}')
    foreign.write_bytes(b'notes of somebody')
    broken = scans / (USA + '-english.json.gz')
    broken.write_bytes(broken.read_bytes()[:200])
    first.good('extract')
    want(storage.counts['scans that were broken'] == 1 and storage.counts['scans used again'] == 4, 'a cut scan: %s' % dict(storage.counts))
    want(not old.exists() and foreign.read_bytes() == b'notes of somebody', 'the scans of the version before')
    second = Bench()
    second.good('extract', '--cache', first.out)
    want(storage.counts['scans used again'] == 5 and not (second.out / 'scans').exists(), 'two outputs with one cache')
    text = second.tool('extract', '--cache', ROOT / 'localization' / 'made-up')
    want(second.code == 1 and 'cannot be in the repository' in text, 'a cache in the repository')


def reports_to_share():
    bench = Bench()
    bench.good('all')
    names, held = ptbr.shared_names(), bench.read('shared.json')
    want(set(held['files']) == set(names) and not held['left_out'] and len(held['builds']) == 4, 'the reports: %s' % held['left_out'])
    want(all(game_files.sha256((bench.out / name).read_bytes()) == digest for name, digest in held['files'].items()), 'other files than the ones looked through')
    want(all(name.endswith(('.md', '.json')) for name in names) and not {'records.jsonl', 'missing.json', 'shared.json'} & set(names), 'what may be shared at all')
    want((bench.out / 'readings.csv').is_file() and 'readings.csv' not in names, 'the rows of each text stay on this computer')
    size = bench.read('storage.json')
    want(size['folders']['reports']['all'] < 20 << 20 and size['written'] < size['most_a_run'] and size['refused'] == 0, 'the measures')
    phrases = ptbr._phrases('one two three four five six seven eight')
    for text, why in (('It says Two three, four: five six seven eight.', 'words of the game'), ('two three four five six seven nine', ''), ('\u6f22' * 8, 'words of the game'),
                      (json.dumps({'x': str(ROOT / 'cache')}), 'a folder of this computer'), (Path.home().as_posix() + '/x', 'a folder of this computer')):
        want(ptbr._why_private(text, phrases) == why, 'a report that is %s' % (why or 'fine'))
    formats_, ptbr.COMMANDS['formats'] = ptbr.COMMANDS['formats'], broken_disk
    try:
        bench.bad('all', says='the disk is gone')
    finally:
        ptbr.COMMANDS['formats'] = formats_
    after = bench.read('shared.json')
    want('formats.json' in after['left_out'] and 'inventory.md' in after['files'] and (bench.out / 'formats.json').is_file(), 'a report of an earlier run is told as this one\'s')


def names_shown_in_one_region_alone():
    english, native = ['Hero One', 'Hero Two', 'Somebody', 'Another'], ['\u4e00', '\u4e8c', '\u4e09']
    own, reference = [(0, 1, 0), (1, 1, None), (2, 1, 2), (3, 1, 1)], [(0, 1, 0), (1, 1, 1), (2, 1, None), (3, 1, 9)]
    story_ = {index: (index, context.OFFICIAL) for index in range(4)}
    links, against = context.name_links(english, native, own, reference, story_)
    want(links == {0: (0, context.OFFICIAL)} and not against, 'a name that one side does not show: %s' % links)
    want(context.name_links(english, native, own, reference, {}) == ({}, {}), 'names without a story')


def official_tables_are_told():
    want([formats.kind_of(path) for path in ('fr/fms/tips.fms', 'sp/fms/x.fms', 'fms/tips.fms', 'other/fms/tips.fms', 'gui/x.fms')] ==
         [formats.ELSEWHERE, formats.ELSEWHERE, 'text table', formats.OTHER, formats.OTHER], 'the kinds')
    words = b'Some words that nobody wrote a table around'
    bench = Bench(updates=update_with({'FMS/sysmsg.fms': fmsb.build(world.newer), 'FR/FMS/tips.fms': fmsb.build(tips('French')), 'GE/FMS/tips.fms': words}))
    for _ in range(2):
        bench.good('formats')
        held = bench.read('formats.json')
        want(held['official_translations'] == ['fr/fms/tips.fms'] and 'ge/fms/tips.fms' in held['with_words'], 'the tables: %s' % held)


def plans_have_whole_numbers():
    bench = Bench()
    bench.translate(TIPS, {tips('English')[0]: 'Conselho @#(0)'}, state='reviewed')
    bench.good('batches', '--write')
    total = cat.read_json(bench.language / 'context' / 'BATCHES.json')

    def fractions(value):
        return [value] if isinstance(value, float) else [one for part in (value.values() if isinstance(value, dict) else value if isinstance(value, list) else ()) for one in fractions(part)]
    want(not fractions(total), 'numbers the port\'s own reader refuses: %s' % fractions(total))
    first = total['batches'][0]
    want((first['translated'], first['reviewed'], first['validated']) == (1, 1, 0) and planner.percent(first, 'translated') == 100.0 / first['records'], 'the progress')
    want(' %.2f%% |' % (100.0 / first['records']) in (bench.language / 'context' / 'BATCHES.md').read_text(encoding='utf-8'), 'the progress for people')


def unlinked_texts_have_a_reason():
    updates = world.new('updates')
    world.loose(JAPAN_UPDATE, 'ROBO_PATCH.CPK', {'FMS/sysmsg.fms': fmsb.build(messages('\u65e5\u672c'))}, updates=updates)
    world.loose(JAPAN_UPDATE, 'ROBO_PATCH2.CPK', {'FMS/tips.fms': fmsb.build(tips('\u52a9\u8a00'))}, updates=updates)
    bench = Bench(updates=updates)
    bench.good('parity')
    rows = {row['build']: row for row in bench.read('parity.json')['tables'] if row['table'] == MESSAGES}
    want(rows[JAPAN_UPDATE]['linked'] == 4 and rows[JAPAN]['linked'] == 0 and rows[JAPAN]['how'] == {context.SIBLING: 3}, 'texts proven in the update: %s' % rows[JAPAN])
    want(rows[JAPAN]['rows'] == 4 and rows[JAPAN]['english_rows'] == [5], 'why a place proves nothing')
    text = (bench.out / 'parity.md').read_text(encoding='utf-8')
    want('| %s | 3 |' % context.SIBLING in text and '\u65e5' not in text, 'the report for people')
    scans = inv.scan_all(bench.out, None, updates, None, False, 1, world.prepared)[0]
    found, several = inv.regional_records(scans), inv._different
    inv._different = lambda references: {None: references}
    try:
        want(inv.regional_records(scans) == found, 'leaving equal versions out changes the links')
    finally:
        inv._different = several


def read_links_join_the_proven():
    """LINKS.json: what somebody read is used, never against a proof, and a text of one edition alone has its own translation."""
    bench = Bench()
    english, japanese, chinese = cat.ids(STORY, story('English')), cat.ids(STORY, japanese_story()), cat.ids(WEAPONS, weapons('\u7e41\u9ad4'))
    blades = cat.ids(WEAPONS, weapons('English'))
    bench.translate(STORY, {story('English')[0]: 'Zero'})
    bench.translate(WEAPONS, {weapons('English')[0]: 'L\u00e2mina'})
    alone = japanese[SHARED]
    held = {'japanese': {'links': {STORY: {}}, 'own': {STORY: {alone: {'text': 'S\u00f3 no Jap\u00e3o', 'batch': 'PTBR-T01', 'why': 'only Japan has it'}}}},
            'tchinese': {'links': {WEAPONS: {chinese[0]: blades[0]}}, 'own': {}}}
    cat.write_json(bench.language / 'context' / lk.FILE, {'format': 1, 'languages': held})
    bench.good('parity', '--write')
    mine = {language: cat.read_json(bench.language / 'sources' / ('sources-%s.json' % language)) for language in ('japanese', 'tchinese')}
    want(mine['japanese']['own'][STORY] == {alone: {'text': 'S\u00f3 no Jap\u00e3o', 'state': 'reviewed', 'batch': 1}}, 'the text of Japan alone')
    want(alone not in mine['japanese']['tables'][STORY] and alone not in mine['japanese'].get('unlinked', ()), 'a text of its own that is linked or lost too')
    want(mine['tchinese']['tables'][WEAPONS] == {chinese[0]: blades[0]}, 'the link somebody read')
    want(chinese[0] not in mine['tchinese']['unlinked'] and chinese[1] in mine['tchinese']['unlinked'], 'the texts without a link')
    rows = bench.read('editions.json')['rows']
    want(all(row['texts'] == sum(row[state] for state in lk.STATES) for row in rows), 'a text in two states or in none')
    for edition in ((JAPAN, 'japanese'), (ASIA, 'tchinese')):
        shown = sum(row[lk.APPLIED] for row in rows if (row['build'], row['language']) == edition)
        want(shown == 2, '%s shows %d texts' % (edition[0], shown))
    held['japanese'] = {'links': {STORY: {japanese[japanese_place(0)]: english[1]}}, 'own': {}}
    cat.write_json(bench.language / 'context' / lk.FILE, {'format': 1, 'languages': held})
    bench.bad('parity', says='another text than the proven one')


def each_edition_is_asked_for_its_letters():
    """What one edition cannot draw is refused there alone, and a text of its own puts it right."""
    bench, source = Bench(), tips('English')[1]
    west, asia, japan = {(USA, 'english'), (USA_UPDATE, 'english')}, {(ASIA, 'tchinese'), (ASIA, 'schinese')}, {(JAPAN, 'japanese')}
    for letter, where in (('\u52a9', west | asia), ('\u00f1', asia | japan), ('\u2103', west | asia | japan)):
        bench.translate(TIPS, {source: 'Conselho %s @#(1)' % letter})
        bench.bad('parity', says='the port refuses')
        refused = bench.read('editions.json')['refused']
        want({(key, language) for key, language, _, _ in refused} == where and all('U+%04X' % ord(letter) in why for *_, why in refused), 'U+%04X is refused by %s' % (ord(letter), refused))
        bench.translate(TIPS, {source: 'Conselho %s @#(1)' % letter}, builds={key: 'Conselho @#(1)' for key, _ in where})
        bench.good('parity')
        want(not bench.read('editions.json')['refused'], 'the text of single versions is not used')


def broken_links_are_refused():
    file, whole = world.new('links').with_suffix('.json'), {'text': 'x', 'batch': 'PTBR-T01', 'why': 'y'}
    for what, one in (('linked and translated by itself', {'links': {STORY: {'a': 'b'}}, 'own': {STORY: {'a': whole}}}),
                      ('without a reason', {'links': {}, 'own': {STORY: {'a': dict(whole, why='')}}}), ('without a batch', {'links': {}, 'own': {STORY: {'a': {'text': 'x', 'why': 'y'}}}})):
        cat.write_json(file, {'format': 1, 'languages': {'japanese': one}})
        try:
            lk.read(file)
            refused = False
        except cat.CatalogError:
            refused = True
        want(refused, 'read: a text ' + what)
    want(lk.read(file.with_name('none.json')) == {} and lk.table_of_version(STORY, 7) == STORY + '@7', 'no links, and the name of a version')
    want(lk.takes('x %d 100%%', 'y %d') and not lk.takes('x %d', 'y') and not lk.takes('x', 'y %s'), 'the values the port asks for')
    want(lk.takes('a %s %d', 'b %s %d') and not lk.takes('a %s %d', 'b %d %s'), 'the values in the port\'s order')


SCENARIOS = (
    (201, 'what the inventory tells of each text', inventory_fields),
    (202, 'what the game does not tell stays unknown', nothing_is_invented),
    (203, 'the offset of every text', offsets_are_the_files),
    (204, 'the counts of the inventory', counts_are_right),
    (205, 'ids that follow the text and not its place', ids_follow_the_text),
    (206, 'versions that are not here are named', absent_versions_are_named),
    (207, 'two runs are the same, byte for byte', runs_are_the_same),
    (208, 'several workers find what one finds', together_or_one_by_one),
    (209, 'the cache follows the game\'s files', cache_follows_the_game),
    (210, 'damaged archives and scripts', damaged_games_are_told),
    (211, 'text tables written back, with longer texts too', round_trips),
    (212, 'the same text in every region', regions_are_linked),
    (213, 'texts two sources disagree on', disputed_texts_are_left_out),
    (214, 'batches with whole conversations', batches_are_whole),
    (215, 'a batch from the plan to its end', batches_go_on),
    (216, 'a sheet with an error changes nothing', errors_import_nothing),
    (217, 'earlier translations are kept', imports_keep_history),
    (787, 'versions that are not here', missing_versions_lose_nothing),
    (788, 'a damaged file', damaged_files_are_told),
    (218, 'no command loses a translation', work_is_never_lost),
    (219, 'texts the game no longer has', changed_sources_are_told),
    (220, 'proven problems and estimates', translations_are_checked),
    (221, 'coverage, what is missing and equal texts', reports_add_up),
    (222, 'the letters of every font, with pictures', fonts_are_completed),
    (223, 'letters for the port to compare', letters_for_the_port),
    (224, 'verdicts for the port to compare', rules_for_the_port),
    (225, 'a language folder for the port to load', language_for_the_port),
    (226, 'pictures that may have words', pictures_are_listed),
    (227, 'patches of pictures', pictures_are_patched),
    (731, 'every picture and video of a game decided', pictures_are_decided),
    (228, 'the logs, their regressions and the work list', logs_are_read),
    (229, 'mods with the translation\'s files', mods_are_listed),
    (230, 'the port\'s own texts', port_texts_are_found),
    (233, 'no text of the port is left in English', nothing_of_the_port_stays_in_english),
    (231, 'the whole run, and the game\'s files as they were', the_game_stays_its_players),
    (232, 'compiled scripts', scripts_are_refused),
    (601, 'waits of a random length, in every route of an update', chance_waits_are_read),
    (602, 'arguments of an unknown kind', unknown_arguments_are_told),
    (603, 'maps that are shifted, inverted, old or almost right', maps_are_proven),
    (604, 'an update of Japan with the west\'s numbers', updates_have_western_numbers),
    (605, 'one class for each text of another region', every_text_has_one_class),
    (606, 'who speaks, and who is not known', speakers_are_known),
    (607, 'the year and the place of each event', events_have_their_year),
    (608, 'five batches with every text once', five_batches_hold_everything),
    (609, 'the five batches as files', five_batches_are_written),
    (610, 'plans that are wrong', wrong_plans_are_seen),
    (611, 'one session begins and another goes on', another_session_goes_on),
    (612, 'sessions that were cut, and journals that are wrong', cut_sessions_are_repaired),
    (613, 'files that are whole or as they were', writes_are_whole_or_nothing),
    (614, 'histories that are broken', broken_histories_stop_an_import),
    (615, 'an import that is cut short', cut_imports_lose_nothing),
    (616, 'a term that changes', glossary_changes_are_followed),
    (617, 'decisions, their reasons and contradictions', decisions_are_kept),
    (618, 'claims without evidence', claims_need_evidence),
    (619, 'the context in this repository', repository_context_is_sound),
    (620, 'the context of one unit', units_get_what_they_need),
    (621, 'equal words of other people and times', memory_offers_and_never_decides),
    (622, 'translations made wrong on purpose', inconsistencies_are_seen),
    (623, 'questions and their answers', questions_stay_answered),
    (624, 'reviewed work of another batch', reviewed_work_is_protected),
    (625, 'a new version of the game', new_versions_keep_the_work),
    (626, 'the added letters, looked at as pictures', letters_look_right),
    (627, 'fonts that did not change', fonts_are_looked_at_once),
    (628, 'battle texts only one version keeps by themselves', own_battle_tables_are_linked),
    (629, 'one of them shown for two texts', own_texts_of_two_meanings),
    (630, 'files of other formats', other_formats_are_looked_into),
    (631, 'the texts the game asked for', asked_texts_come_first),
    (632, 'large copies, refused before they exist', large_copies_are_refused),
    (633, 'writes that nobody announced', unannounced_writes_are_refused),
    (634, 'links and second names of the player\'s files', links_keep_the_players_files),
    (635, 'what is written through to the drive', what_is_kept_is_on_the_drive),
    (636, 'packs that are whole, broken or old', packs_are_whole),
    (637, 'a second run, and one with one change', nothing_is_read_twice),
    (638, 'broken, old and shared caches', caches_are_made_whole_again),
    (639, 'the reports that may leave this computer', reports_to_share),
    (640, 'names that only one region shows', names_shown_in_one_region_alone),
    (641, 'text tables of other official languages', official_tables_are_told),
    (642, 'plans with whole numbers', plans_have_whole_numbers),
    (643, 'why a text of another region has no link', unlinked_texts_have_a_reason),
    (644, 'links somebody read and texts of one edition alone', read_links_join_the_proven),
    (645, 'links that contradict themselves', broken_links_are_refused),
    (646, 'who is on the radio of a battle', the_radio_says_who_speaks),
    (647, 'what was read, as it was read', readings_hold_for_what_was_read),
    (649, 'the fonts and the translation a log tells of', logs_tell_fonts_and_the_translation),
    (648, 'lines beside the lines of the game', layouts_are_compared_with_the_game),
    (777, 'the kinds of pictures a log tells of', logs_tell_kinds_of_pictures),
    (778, 'the pictures beside the official Spanish ones', pictures_follow_the_spanish_ones),
    (779, 'files with a record to a line', records_are_one_to_a_line),
    (780, 'what the translation adds in bytes', sizes_are_counted),
    (781, 'a translation that has to be whole', only_a_finished_translation_is_whole),
    (782, 'what each edition can draw', each_edition_is_asked_for_its_letters),
    (795, 'the texts a session drew', logs_tell_what_was_drawn),
    (796, 'letters of another size', sizes_in_a_text_count),
    (797, 'how wide a place is', widths_are_those_of_the_place),
    (802, 'places whose size is known', known_boxes_are_held),
    (803, 'the batch of a text and why one stays', texts_have_their_owner),
    (804, 'what the log needs of the translation, in every region', the_translation_is_whole_for_the_log),
)

# (number, what is wrong, module, place in its source, the same with the defect, the rule that has to break)
DEFECTS = (
    (798, 'a text read in English left out of the page', telemetry, "'PT_BR_FALLBACK', 'PT_BR_RENDERED_ORIGINAL')", "'PT_BR_FALLBACK')", logs_tell_what_was_drawn),
    (799, 'a session without hooks told as clean', telemetry, "'OriginalLanguage', 'not-observed'", "'OriginalLanguage', 'none-seen'", logs_tell_what_was_drawn),
    (800, 'the size of letters ignored', markup, 'line + of(letter) * scale', 'line + of(letter)', sizes_in_a_text_count),
    (801, 'one width for a whole table', text_widths, 'if texts and limit != common', 'if False and limit != common', widths_are_those_of_the_place),
    (805, 'a kept name left out of the count', telemetry, "'ProperName', 'Symbol'", "'Symbol'", logs_tell_what_was_drawn),
    (806, 'a column without an end', text_widths, 'if limit and markup.width(text, widths) > limit', 'if False and limit', known_boxes_are_held),
    (807, 'a cloud the game shrinks', text_widths, 'if wide > CLOUD_BOX else None', 'if wide > 500 else None', known_boxes_are_held),
    (808, 'the batches in the order of the file', ptbr, 'for name in sorted(entries))', 'for name in entries)', texts_have_their_owner),
    (789, 'readings of other versions dropped', readings, 'if name not in records and name in known}', 'if False}', missing_versions_lose_nothing),
    (790, 'answers about other versions dropped', quality, "one['state'] == 'settled' and one['id'] not in records", "False and one['id'] not in records", missing_versions_lose_nothing),
    (791, 'texts of other versions blamed', quality, '                if everything:\n', '                if True:\n', missing_versions_lose_nothing),
    (792, 'links of other versions dropped', ptbr, 'if lost and (absent or run.args.build):', 'if False:', missing_versions_lose_nothing),
    (794, 'a cut block of an archive read', cpk, 'if len(data) < 0x110 + header_off or', 'if', damaged_files_are_told),
    (793, 'the same words kept again', ptbr, "if name in old and old[name]['text'] != entry['text']}", "if name in old and old[name] != entry}", imports_keep_history),
    (251, 'ids moved by one', cat, 'digest, seen[digest]))', 'digest, seen[digest] + 1))', ids_follow_the_text),
    (252, 'a table with a text too few', fmsb, 'len(body), HEADER)', 'len(body), HEADER)\n    records = records[:-1] or records', round_trips),
    (253, 'texts cut at a length', fmsb, "encoded = record.encode('utf-8')", "encoded = record.encode('utf-8')[:40]", round_trips),
    (254, 'the wrong map between regions', context, 'links = {number: (index, OFFICIAL) for', 'links = {number: (index + 1, OFFICIAL) for', regions_are_linked),
    (255, 'regions linked by position alone', context, 'if len(english) != len(native) or len(different)', 'if False and len(different)', disputed_texts_are_left_out),
    (256, 'disagreeing sources ignored', context, "against[number] = 'another voice or name'", 'links[number] = index', maps_are_proven),
    (257, 'a scene given to every text', inv, "event = event or 'unknown'", "event = event or 'roundscript/r01_one.rsc'", nothing_is_invented),
    (258, 'a name given to every voice', inv, "who['name'] or ('unknown' if spoken", "who['name'] or (names[0] if spoken", nothing_is_invented),
    (259, 'offsets one byte off', inv, "at += len(text.encode('utf-8')) + 1", "at += len(text.encode('utf-8'))", offsets_are_the_files),
    (260, 'counts of something else', inv, "'unique_texts': len(texts)", "'unique_texts': len(records)", counts_are_right),
    (261, 'an old cache used for a changed game', inv, "if held.get('identity') == own:", 'if True:', cache_follows_the_game),
    (262, 'a missing version told as read', inv, 'absent[key] = why\n            continue\n        tasks', 'continue\n        tasks', absent_versions_are_named),
    (263, 'batches that leave texts out', batches, 'close()\n            current.append(record)\n    close()', 'close()\n            current.append(record)', batches_are_whole),
    (264, 'conversations split', batches, 'if full(current + group):\n            close()', 'if False:\n            close()', batches_are_whole),
    (265, 'progress forgotten', inv, "record['state'] = entry.get('state', 'pending')", "record['state'] = 'pending'", batches_go_on),
    (266, 'errors ignored on import', ptbr, "    if errors:\n        print('\\n'.join(errors[:SHOWN]))", "    if False:\n        print('\\n'.join(errors[:SHOWN]))", errors_import_nothing),
    (267, 'the earlier translation dropped', ptbr, 'if not changed:', 'if True:', imports_keep_history),
    (268, 'an import that starts the table over', ptbr, 'merged = dict(translations.get(table, {}))', 'merged = {}', work_is_never_lost),
    (269, 'marked as stale while versions are missing', ptbr, 'if everything and run.args.mark_stale', 'if run.args.mark_stale', changed_sources_are_told),
    (270, 'values the game fills in not compared', markup, 'if wanted != got:', 'if len(wanted) != len(got):', translations_are_checked),
    (271, 'markup not compared', markup, 'if kept_before != kept_after:', 'if False:', translations_are_checked),
    (272, 'letters no font has', markup, 'if absent:', 'if False:', translations_are_checked),
    (273, 'a letter left out of a font', glyphs, 'if has(page, letter):\n            continue', "if has(page, letter) or letter == '\u00f5':\n            continue", fonts_are_completed),
    (274, 'accents saved in two pieces', fonts, "return unicodedata.normalize('NFC', text)", 'return text', imports_keep_history),
    (275, 'the title given to a translation', visual, 'if path in HELD_BY_THE_PORT or', 'if', pictures_are_patched),
    (276, 'regressions missed', telemetry, 'sorted(now - before)', 'sorted(before - now)', logs_are_read),
    (277, 'repeats counted once', telemetry, "max(count, session['repeated'].get(problem, 0))", 'count', logs_are_read),
    (278, 'the game\'s texts let into the repository', ptbr, 'if ROOT in inside.parents and not any(', 'if False and not any(', None),
    (279, 'a report that shows the texts', ptbr, "'event': record['event'], 'state': record['state']}\n            for record", "'event': record['source'], 'state': record['state']}\n            for record", reports_add_up),
    (280, 'cut scripts taken for whole ones', rsc, "raise ScriptError('a command is cut off at %#x' % at)\n        try:", 'return\n        try:', scripts_are_refused),
    (651, 'a chance wait taken for four bytes', rsc, 'BETWEEN: 8}', 'BETWEEN: 4}', chance_waits_are_read),
    (652, 'unknown arguments skipped', rsc, "raise ScriptError('an argument of the unknown kind %d at %#x' % (kind, at - 4))", 'at = stop', unknown_arguments_are_told),
    (653, 'a script read in part taken for a whole one', context, "            unread[path] = str(error)\n            continue\n", '            pass\n', unknown_arguments_are_told),
    (654, 'a map that is almost right taken whole', context, 'if len(against) > compared * MOST_BREAKS:', 'if False:', maps_are_proven),
    (655, 'the west\'s numbers read with the old map', context, 'places.get(row[0] if western else number)', 'places.get(number)', updates_have_western_numbers),
    (656, 'a scene that disagrees ignored', context, "against[number] = 'the scene shows another text'\n            del links[number]", 'pass', maps_are_proven),
    (657, 'the first of two answers taken', inv, 'several.add((language, table, ids[number]))', 'pass', updates_have_western_numbers),
    (658, 'suggestions written as proofs', ptbr, "if how in context.APPLIED and how != context.OWN}", "if how != context.OWN}", every_text_has_one_class),
    (659, 'the voice ignored', people, '    if voiced:\n', '    if False:\n', speakers_are_known),
    (660, 'the first of two actors taken', people, "elif len(actors) == 1 and '' not in acting:", 'elif actors:', speakers_are_known),
    (661, 'the protagonist taken for whoever speaks', people, "out = {'person': '', 'by': ''", "out = {'person': route(uses[0]['script']) if uses else '', 'by': ''", speakers_are_known),
    (662, 'the year of another event', context, "% (routes[route], number), {})['year']", "% (routes[route], number + 1), {})['year']", events_have_their_year),
    (663, 'texts of no known place left out', planner, 'held[section_of(record)][name] = record\n', 'held[section_of(record)][name] = record\n        held[UNKNOWN].clear()\n', five_batches_hold_everything),
    (664, 'texts in every batch', planner, 'for section in batch.sections:\n            for number', 'for section in batch.sections + (UNKNOWN,):\n            for number', five_batches_hold_everything),
    (665, 'batches that wait for each other', planner, '    if _circle(needs):\n', '    if False:\n', wrong_plans_are_seen),
    (666, 'a story split over two batches', planner, 'if len(held) > 1]\n    if len({unit', 'if False]\n    if len({unit', wrong_plans_are_seen),
    (667, 'the journal believed', session, "done = [unit['id'] for unit in units if planner.unit_state(unit) == 'done']", "done = list(journal['done'])", cut_sessions_are_repaired),
    (668, 'a cut file taken for an empty one', kn, "return _whole(last, name), 'recovered'", "return None, 'absent'", writes_are_whole_or_nothing),
    (669, 'the file before not kept', kn, 'cat.write_bytes(Path(folder) / KEPT / name, file.read_bytes())', 'pass', writes_are_whole_or_nothing),
    (670, 'a file written over in place', storage, 'part = path.with_name(path.name + PART)', 'part = path', writes_are_whole_or_nothing),
    (671, 'a sheet that was left not told', session, '        if waiting:\n', '        if False:\n', cut_sessions_are_repaired),
    (672, 'a broken history started over', ptbr, "raise cat.CatalogError('history/%s is not the history of its table; nothing was imported' % file.name)", "held = {'format': 1, 'table': table, 'entries': {}}", broken_histories_stop_an_import),
    (673, 'the history written last', ptbr, "    for file, kept in histories:  # before the translations: an import that is cut short loses none\n        cat.write_json(file, kept)\n", '', cut_imports_lose_nothing),
    (674, 'a changed term not followed', ptbr, "entries[name]['state'] = 'needs_review'", 'pass', glossary_changes_are_followed),
    (675, 'an approved text opened again', ptbr, "if entries[name]['state'] == 'approved':", 'if False:', glossary_changes_are_followed),
    (676, 'a decision changed by hand', kn, "if one['state'] == 'approved' and one['seal'] != seal(one):", 'if False:', decisions_are_kept),
    (677, 'a decision changed without a reason', kn, "if not (why or '').strip():", 'if False:', decisions_are_kept),
    (678, 'decisions that contradict each other', kn, "and one['decision'] != other['decision'] and", 'and False and', decisions_are_kept),
    (679, 'claims without evidence', kn, "or not claim.get('evidence'):", 'or False:', claims_need_evidence),
    (680, 'every sheet in every unit', session, "for one in held.characters if one['id'] in present]", 'for one in held.characters]', units_get_what_they_need),
    (681, 'what must not be told left out', session, "for hidden in one['spoilers'] if set(hidden['events']) & events]", "for hidden in one['spoilers'] if False]", units_get_what_they_need),
    (682, 'the speaker left out of the memory', memory, "('speaker', record['speaker']['person'], other['speaker']['person']), ", '', memory_offers_and_never_decides),
    (683, 'the year left out of the memory', memory, "('year', record['year'], other['year']),", '', memory_offers_and_never_decides),
    (684, 'a hidden identity told', quality, "if record['event'] in hidden['events']:", 'if False:', inconsistencies_are_seen),
    (685, 'forbidden words let through', quality, "for word in term['forbidden']:", 'for word in ():', inconsistencies_are_seen),
    (686, 'equal words of two people taken for a contradiction', quality, "same_source[record['source'], record['speaker']['person'], record['subcategory'], record['year']]", "same_source[record['source']]", inconsistencies_are_seen),
    (687, 'an answer kept for another text', quality, "old.get('state') == 'settled' and old.get('basis') == basis", "old.get('state') == 'settled'", questions_stay_answered),
    (688, 'the reviewed work of another batch written over', ptbr, "if before.get('text', text) != text and not run.args.why and (", 'if False and (', reviewed_work_is_protected),
    (689, 'a letter drawn from another one', glyphs, 'base = record(page, parts[0])\n', "base = record(page, {'a': 'o', 'O': 'E'}.get(parts[0], parts[0]))\n", letters_look_right),
    (690, 'a cedilla above its letter', glyphs, "    if mark == '\\u0327':\n", '    if False:\n', letters_look_right),
    (691, 'letters below the line', glyphs, 'atlas.write(cell, drawn)\n', 'atlas.write(cell, {(x, y + 3): value for (x, y), value in drawn.items()})\n', letters_look_right),
    (692, 'letters of another width', glyphs, "pack('<HBbbBBB', cell, width,", "pack('<HBbbBBB', cell, width // 2,", letters_look_right),
    (747, 'a letter pressed flat over its cedilla', glyphs, 'moved = max(0, min(bottom - room, top - 1))', 'moved = 0', letters_look_right),
    (748, 'a letter that moved in its cell and stays there on the screen', glyphs, 'lowered(page, parts[0]) + moved, *rows', 'lowered(page, parts[0]), *rows', letters_look_right),
    (693, 'a letter of the font drawn over', glyphs, 'atlas.write(cell, drawn)\n', 'atlas.write(cell, drawn)\n        atlas.write(5, drawn)\n', letters_look_right),
    (694, 'the dashes not borrowed', glyphs, "LENT_DASHES = {'\\u2013': '-', '\\u2014': '\\u2015'}", 'LENT_DASHES = {}', letters_look_right),
    (695, 'texts paired where the scenes show other numbers of them', context, '        if len(held) == len(other):\n', '        if other:\n', own_battle_tables_are_linked),
    (700, 'any number of a battle command taken for a text', context, 'if step.kinds in BATTLE_SHAPES else None', 'if step.kinds else None', inventory_fields),
    (701, 'too many lines passed over', quality, "text.count('\\n') + 1, len(", '1, len(', translations_are_checked),
    (696, 'the first of two meanings taken', context, "        del links[number]\n    return {number: (next(iter(found)), STRUCTURE)", "    return {number: (min(found), STRUCTURE)", own_texts_of_two_meanings),
    (697, 'the battle texts of their own not read', inv, "    out['own_texts'] = context.own_texts(game)\n", "    out['own_texts'] = {}\n", own_battle_tables_are_linked),
    (698, 'words in a file passed over', formats, 'WORDS if latin or japanese and not elsewhere else', 'WORDS if latin else', other_formats_are_looked_into),
    (702, 'every version given the same numbers', telemetry, "any((key, record['table'], number) in asked for", "any(any(one[1:] == (record['table'], number) for one in asked) for", asked_texts_come_first),
    (703, 'given texts not counted as asked for', telemetry, " | _numbers(held.get('given'))", '', asked_texts_come_first),
    (704, 'no name taken for the first one', context, 'pairs = {own[number][2]: reference[index][2] for', 'pairs = {own[number][2] or 0: reference[index][2] or 0 for', names_shown_in_one_region_alone),
    (705, 'the bytes of a pack believed', game_files, " or sha256(data) != held.get('sha256')", '', packs_are_whole),
    (706, 'writes nobody announced let through', storage, 'and _absolute(path) not in _active.announced:', 'and False:', unannounced_writes_are_refused),
    (707, 'an archive copied under another name', storage, 'if bytes(start[:4]) in ARCHIVES:', 'if False:', large_copies_are_refused),
    (708, 'links followed', storage, 'if is_link(root.joinpath(*inside[:count])):', 'if False:', links_keep_the_players_files),
    (709, 'a second name written through', storage, 'if path.is_file() and os.stat(str(path)).st_nlink > 1:', 'if False:', links_keep_the_players_files),
    (710, 'the size of a file not looked at', storage, 'if size > self.most_file:', 'if False:', large_copies_are_refused),
    (711, 'the growth of a run not looked at', storage, 'if size > self.most_run - self.written:', 'if False:', large_copies_are_refused),
    (712, 'the games folder made again', storage, "if inside[0] == 'games':", 'if False:', large_copies_are_refused),
    (713, 'copies in another folder', storage, 'if root is None:\n            self.refuse(', 'if root is None:\n            return None\n            self.refuse(', large_copies_are_refused),
    (714, 'the archives read again each time', formats, 'if not archive.identity or len(digests) != len(held):', 'if True:', nothing_is_read_twice),
    (715, 'a report of an earlier run told as new', ptbr, 'if name not in run.made:', 'if False:', reports_to_share),
    (716, 'a report with words of the game', ptbr, "return 'words of the game' if", "return '' if", reports_to_share),
    (717, 'fractions in the plan', planner, "sum(record['state'] in states for record in held) for name", "sum(record['state'] in states for record in held) / 1 for name", plans_have_whole_numbers),
    (718, 'official tables not told', formats, 'if _LANGUAGE_FOLDER.match(path):', 'if False:', official_tables_are_told),
    (719, 'texts without a reason', inv, 'if how in context.APPLIED or name not in applied else', 'if True else', unlinked_texts_have_a_reason),
    (720, 'estimates mixed with differences', ptbr, 'estimates += [(', 'found += [(', translations_are_checked),
    (721, 'work that stays in the memory of the drive', storage, 'if durable:', 'if False:', what_is_kept_is_on_the_drive),
    (722, 'a broken scan that ends the run', inv, "storage.counts['scans that were broken'] += 1", "raise GameError('cut')", caches_are_made_whole_again),
    (723, 'a read link against a proven one', lk, 'if proven and proven[1] in context.PROVEN and proven[0] != english:', 'if False:', read_links_join_the_proven),
    (724, 'texts of one edition left out', lk, 'links[language][table][name] = name, context.OWN', 'pass', read_links_join_the_proven),
    (725, 'texts without a link not told', lk, 'not in context.APPLIED}', 'is None}', read_links_join_the_proven),
    (726, 'links and own texts of the same id', lk, "if name in one['links'].get(table, {}):", 'if False:', broken_links_are_refused),
    (727, 'values not compared', lk, 'if filled(native) == filled(text):', 'if True:', broken_links_are_refused),
    (728, 'a choice of a menu lost', quality, 'if source.count(CHOICE) != text.count(CHOICE):', 'if False:', inconsistencies_are_seen),
    (729, 'the marks of a caption changed', quality, "if CAPTION.match(source) and _caption_marks(source) != re.findall('[<>*]', text):", 'if False:', inconsistencies_are_seen),
    (730, 'the work of a batch counted for another', telemetry, "planner.owner(records[one['id']]) if one['id'] in records else 'unknown'", "one['id']", asked_texts_come_first),
    (732, 'a picture nobody decided about', ptbr, "run.check(not new, 'pictures or videos", "run.check(True, 'pictures or videos", pictures_are_decided),
    (733, 'a decision without its pack', visual, 'return sorted(redrawn ^ set(held))', 'return []', pictures_are_decided),
    (749, 'a picture of an update decided by the one of the base', visual, "places[own if own in places else '%s-1.00/%s' % (key.partition('-')[0], name)]", 'set().union(*places.values())', pictures_are_decided),
    (750, 'the picture of another language shown in Portuguese', visual, "if row['state'] == OTHER for at", "if False for at", pictures_are_decided),
    (751, 'a redrawn sign taken for one that every version leaves alone', visual, 'if len(pictures) > 1})', 'if len(pictures) > 9})', pictures_are_decided),
    (734, 'a picture kept for no reason', visual, "or (row['state'] == KEPT and row.get('why') not in data['why'])", '', pictures_are_decided),
    (736, 'another person on the radio', people, 'for first in (0, 104, 117)', 'for first in (1, 104, 117)', the_radio_says_who_speaks),
    (737, 'an objective given to somebody', context, "if kind == people.RADIO and len", 'if len', the_radio_says_who_speaks),
    (738, 'a battle voice of another text', context, 'rows.get(number) for number', 'rows.get(number + 1) for number', the_radio_says_who_speaks),
    (739, 'a text that changed after its reading', readings, 'READ if held[name] == digest(entry) else CHANGED', 'READ', readings_hold_for_what_was_read),
    (740, 'a text nobody read counted as read', readings, 'return UNREAD if name not in held', "return READ if name not in held and entry['state'] == 'reviewed'", readings_hold_for_what_was_read),
    (741, 'marks and numbers counted as read', readings, '        return MARKS\n', '        return READ\n', readings_hold_for_what_was_read),
    (742, 'a kept text without its reason', readings, 'return KEPT if reasons.get(name) else UNEXPLAINED', 'return KEPT', readings_hold_for_what_was_read),
    (743, 'a text of one version read with the other', readings, "for one in sorted(entry.get('builds', {}).items())]", 'for one in ()]', readings_hold_for_what_was_read),
    (744, 'more lines than the game told as fitting', quality, 'if len(known) < lines or ', 'if len(known) >= lines and ', layouts_are_compared_with_the_game),
    (745, 'a line wider than all of the game told as fitting', quality, 'known[lines - 1] < markup.width(text, widths)', 'False', layouts_are_compared_with_the_game),
    (746, 'an old catalogue taken for this one', telemetry, "'this one' if all(", "'this one' if any(", logs_tell_fonts_and_the_translation),
    (770, 'a Portuguese picture in another language told as right', telemetry, "== 'portuguese_brazil'", "!= ''", logs_tell_kinds_of_pictures),
    (771, 'original art told as forgotten', telemetry, 'decisions.get(path) == ORIGINAL', 'False', logs_tell_kinds_of_pictures),
    (772, 'the English pictures taken for the Spanish ones', visual, "if held['SP'] - held['US']", "if held['US']", pictures_follow_the_spanish_ones),
    (773, 'a sign that is redrawn against the Spanish one', visual, "elif (row['decision'] == ORIGINAL) == (path in held):", 'elif False:', pictures_follow_the_spanish_ones),
    (774, 'records on one line', cat, 'if level == 2 or not held', 'if level == 1 or not held', records_are_one_to_a_line),
    (775, 'texts counted as if they were not compressed', size_report, "packed = maker.compress(data) + maker.flush()", 'packed = data', sizes_are_counted),
    (776, 'a picture that is in the program two times', size_report, 'if count > 1)', 'if count > 2)', sizes_are_counted),
    (783, 'a finished translation with texts nobody translated', ptbr, "waits = how == readings.OPEN and not run.settings().get('released')", 'waits = how == readings.OPEN', only_a_finished_translation_is_whole),
    (784, 'the fonts of an edition not asked', lk, 'refusal(native, text, drawable.get(pair), pair[1] == reference)', 'refusal(native, text, None, pair[1] == reference)', each_edition_is_asked_for_its_letters),
    (785, 'a letter only the game\'s texts have taken for a drawn one', fonts, "return letter in (marks if '\\u2000' <= letter < '\\u2100' else shown)", 'return True', each_edition_is_asked_for_its_letters),
    (786, 'a generated file that fell behind its source', kn, "'## ' + one['name']", "'### ' + one['name']", repository_context_is_sound),
    (735, 'a picture asked for told as drawn', telemetry, "'applied': told('PTBR_VISUAL_APPLIED')", "'applied': told('PTBR_VISUAL_HIT')", logs_are_read),
    (699, 'a cut video taken for a whole one', formats, "    if at != len(data):\n", '    if False:\n', other_formats_are_looked_into),
)


def outside_the_repository():
    """The check alone, so that the defect leaves nothing in the repository."""
    arguments = ptbr.parser().parse_args(['inventory', '--out', str(ROOT / 'localization' / 'made-up')])
    with contextlib.suppress(ptbr.Failed):
        ptbr.Run(arguments)
        want(False, 'the output may be in the repository')


@contextlib.contextmanager
def with_defect(module, before, after):
    """The module with one place of its source changed; its names are as they were when this ends."""
    source, held = Path(module.__file__).read_text(encoding='utf-8'), dict(module.__dict__)
    if source.count(before) != 1:
        raise RuntimeError('the place of the defect is in the source %d times: %s' % (source.count(before), before))
    try:
        exec(compile(source.replace(before, after), module.__file__, 'exec'), module.__dict__)
        shared.cache_clear()
        yield
    finally:
        shared.cache_clear()
        module.__dict__.clear()
        module.__dict__.update(held)


def seen(module, before, after, rule):
    rule = rule or outside_the_repository
    if rule not in sound:
        rule()
        sound.add(rule)
    try:
        with with_defect(module, before, after):
            rule()
    except Broken:
        return True
    except (cat.CatalogError, fmsb.TableError, game_files.GameError, rsc.ScriptError, ptbr.Failed, LookupError, ValueError, struct.error):
        return True  # the rule could not even be asked
    return False


def run_scenarios(folder, wanted):
    global world, checks, failures
    (folder / 'port').mkdir()
    port_texts.translated = port_texts.reviewed = port_texts.kept = frozenset  # nothing of the made-up project is done
    port_texts.collect = functools.lru_cache(maxsize=None)(port_texts.collect)
    telemetry.LOGS = ()  # not the logs of this computer
    storage.sync = lambda _: None  # these files are for this run alone
    world = World(folder)
    held = [(number, name, scenario) for number, name, scenario in SCENARIOS] + \
        [(number, 'defect: ' + name, functools.partial(defect_is_seen, *rest)) for number, name, *rest in DEFECTS]
    for number, name, scenario in held:
        if wanted and number not in wanted:
            continue
        before, problem = checks, ''
        try:
            scenario()
            sound.add(scenario)
        except Exception as error:
            problem = str(error) if isinstance(error, Broken) else traceback.format_exc().strip()
        if not problem and checks == before:
            problem = 'the scenario checked nothing'
        if problem:
            failures += 1
            print('FAIL %d %s' % (number, without_paths(problem).replace('\n', '\n  ')))
        print('%-7s %d %s (%d)' % ('failed' if problem else 'ok', number, name, checks - before))
        sys.stdout.flush()
    made_up.write_lines(folder / 'result.txt', ['checks %d' % checks, 'failed %d' % failures])
    print('translation tools: %d checks, %d failed' % (checks, failures))
    return 1 if failures else 0


def defect_is_seen(module, before, after, rule):
    want(seen(module, before, after, rule), 'nothing sees the defect')


def without_paths(text):
    for folder, name in ((world.folder if world else None, '<work>'), (ROOT, '<repository>'), (Path.home(), '<home>')):
        for shown in ((str(folder), repr(str(folder))[1:-1], folder.as_posix()) if folder else ()):
            text = text.replace(shown, name)
    return text


def only_for(program):
    """The scenarios TSR_TEST_ONLY, "program=1,2;other=3", names for this program."""
    parts = (part.partition('=') for part in os.environ.get('TSR_TEST_ONLY', '').split(';'))
    return ','.join(numbers for name, _, numbers in parts if name == program)


def main():
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(encoding='utf-8', errors='replace')
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('folder', nargs='?')
    parser.add_argument('--only', default='')
    parser.add_argument('--read-log')
    args = parser.parse_args()
    if args.read_log:
        print(json.dumps(telemetry.analyse(telemetry.sessions(args.read_log))))
        return 0
    folder = Path(args.folder).resolve() if args.folder else Path(tempfile.mkdtemp(prefix='tsr-ptbr-')).resolve()
    if folder.exists() and any(folder.iterdir()):
        print('the folder of these tests is not empty')
        return 2
    folder.mkdir(parents=True, exist_ok=True)
    try:
        wanted = {int(number) for number in (args.only or only_for('ptbr_tests')).split(',') if number}
        unknown = wanted - {number for number, *_ in SCENARIOS + DEFECTS}
        if unknown:
            print('no such scenario: %s' % sorted(unknown))
            return 2
        return run_scenarios(folder, wanted)
    finally:
        if not args.folder:
            shutil.rmtree(str(folder), ignore_errors=True)


if __name__ == '__main__':
    sys.exit(main())
