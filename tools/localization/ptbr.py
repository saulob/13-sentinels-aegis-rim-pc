#!/usr/bin/env python3
"""The Portuguese (Brazil) translation's one tool: from the player's own copy of the game to translation batches, their
checks and reports. docs/LOCALIZATION-PTBR.md describes the way. Python 3.8 or newer; the game is only read, nothing is
downloaded or sent. What has the game's texts goes to cache/localization/pt-BR, which Git ignores and nobody should share;
translations, answers and notes go to localization/pt-BR.

    ptbr.py all                            everything below that reads, in one run
    ptbr.py reports                        the ones a finished batch is judged by, without the slow ones
    ptbr.py extract | inventory            read the installed versions; the text inventory
    ptbr.py roundtrip | validate           text tables written back; the translations against every rule
    ptbr.py coverage | progress | missing | duplicates | conflicts | report
    ptbr.py parity [--write]               the same text in every region; --write keeps the hashes the port needs
    ptbr.py formats                        whether files of other formats hold words
    ptbr.py fonts                          the letters of each version, with pictures
    ptbr.py visual [--preview PATH] [--redraw PATH --texture NAME --image PNG [--xbox]]
    ptbr.py batches [--write]              the five batches PTBR-T01 to PTBR-T05 and what each holds
    ptbr.py resume [--batch ID]            what is really done, and where to go on
    ptbr.py batch next | take UNIT | import FILE | plan    one unit after another; filters: --category --table --character --event
    ptbr.py context [UNIT]                 what one unit needs of everything known
    ptbr.py handoff [KIND TEXT]            the notes for the next session: decisions, terms, doubts, problems, next
    ptbr.py glossary | glossary show TEXT | approve ID | revise ID TEXT       with --why
    ptbr.py characters [ID]                who speaks how much, and the sheet of one
    ptbr.py continuity | continuity show TEXT | approve ID | revise ID TEXT   decisions, relations and story; --write
    ptbr.py fits [--write]                 how large the game's official western texts are in each place; the port's list of them
    ptbr.py quality                        broken rules, and places to look at
    ptbr.py review | review settle ID --why TEXT | review ask ID TEXT         the queue; --write keeps it
    ptbr.py readings | readings read FILE  which texts were read whole as they are now; FILE has the ids that somebody has just read
    ptbr.py telemetry [LOG...] [--last N]  the game's logs, a regression check and a work list

A version is read from game/prepared, or from --game BUILD=FOLDER. An update's archives come from --updates FOLDER, which
the test group PtBrInfrastructure fills from the player's packages (tsr-ptbr-real-tests 1). --cache FOLDER keeps the scans
elsewhere than --out.
"""
import argparse
import json
import re
import struct
import sys
import time
from collections import Counter, defaultdict
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import batches  # noqa: E402
import catalog as cat  # noqa: E402
import context  # noqa: E402
import fmsb  # noqa: E402
import fonts  # noqa: E402
import formats  # noqa: E402
import glyphs  # noqa: E402
import inventory as inv  # noqa: E402
import knowledge as kn  # noqa: E402
import links as lk  # noqa: E402
import markup  # noqa: E402
import memory  # noqa: E402
import planner  # noqa: E402
import plans  # noqa: E402
import quality  # noqa: E402
import readings  # noqa: E402
import session  # noqa: E402
import storage  # noqa: E402
import telemetry  # noqa: E402
import text_widths  # noqa: E402
import picture_pack  # noqa: E402
import visual  # noqa: E402
from game import Game, GameError, ROOT, sha256  # noqa: E402

LANGUAGE = ROOT / 'localization' / 'pt-BR'
GROWTHS = (0.0, 0.10, 0.25, 0.50, 1.00)
PHRASE = 7  # words in a row that a report and the game do not have in common by chance
ASIAN = re.compile('[\u3040-\u30ff\u4e00-\u9fff]{8}')
SHOWN = 20
FITS, FITS_OF, OFFICIAL = 'FITS.json', 'CUSA19610-1.02', ('fr', 'ge', 'it', 'sp')


class Failed(Exception):
    pass


class Run:
    """One call of the tool: its folders, what it read and what it found."""

    def __init__(self, args):
        self.args, self.out, self.language, self.cache = args, Path(args.out), Path(args.language), Path(args.cache or args.out)
        if not args.out_anywhere:
            for inside in (self.out.resolve(), self.cache.resolve()):
                if ROOT in inside.parents and not any(ROOT / name in [inside] + list(inside.parents) for name in ('cache', 'build')):
                    raise Failed('the output has the game\'s texts and cannot be in the repository outside of cache or build')
        self.given = dict(pair.split('=', 1) for pair in args.game or [])
        self.problems, self.checks, self.times = [], 0, {}
        self._scans = self._records = self._widths = self._regional = None
        self.context = self.language / 'context'
        self.made = set()  # the reports of this run

    def check(self, passed, what):
        self.checks += 1
        if not passed:
            self.problems.append(what)
        return passed

    def scans(self):
        if self._scans is None:
            self._scans = inv.scan_all(self.cache, self.given, self.args.updates, self.args.build, self.args.fresh, self.args.workers, self.args.prepared)
            for key, why in sorted(self._scans[1].items()):
                print('skipped: %s %s: %s' % (inv.REGIONS[key.partition('-')[0]], key, why))
            for one in self._scans[2]:
                print('note: %s in %s read in %.2f s%s' % (one['build'], one['language'], one['seconds'], ' from the cache' if one['cached'] else ''))
        return self._scans

    def west_is_whole(self):
        """Whether every version with the English texts was read."""
        return not self.args.build and not any(key.startswith(('CUSA19610', 'CUSA19620')) for key in self.scans()[1])

    def regional(self):
        if self._regional is None:
            self._regional = inv.regional_records(self.scans()[0], self.read_links())
        return self._regional

    def read_links(self):
        return lk.read(self.context / lk.FILE)

    def translations(self):
        return cat.read_translations(self.language)

    def settings(self):
        return cat.read_language(self.language)

    def records(self):
        """The inventory with the states as they are now."""
        if self._records is None:
            scans = self.scans()[0]
            found = inv.reference_records(scans)
            if not found:
                raise Failed('no USA or European version of the game is here, and the English texts are the reference')
            self._records = inv.with_states(found, self.translations())
            self._records.update(inv.port_records())
        return self._records

    def game_records(self):
        return {name: record for name, record in self.records().items() if record['table'] != 'port'}

    def place_of(self, key):
        return inv.place_of(key, self.given, self.args.updates, self.args.prepared)

    def images(self, scans):
        for (key, language) in sorted(scans):
            folders, _ = self.place_of(key)
            named = Path(self.args.images) / key / 'boot.bin' if self.args.images else None
            try:
                yield key, language, folders, Game(folders, key, language).boot_image(named)
            except GameError as error:
                print('skipped: letters of %s in %s: %s' % (key, language, error))

    def widths(self):
        """How far each character moves the next one in the reference version."""
        if self._widths is None:
            self._widths = self._measured()
        return self._widths

    def _measured(self):
        for key, language, _, image in self.images({k: v for k, v in self.scans()[0].items() if k[1] == inv.REFERENCE}):
            return dict(glyphs.widths(glyphs.read_pages(image, key, language)[0]), **glyphs.punctuation(image, key, language, lent=True))
        return {}

    def largest(self):
        """The largest texts the game shows in each place, in English and in its other official western languages."""
        return quality.largest(self.game_records(), self.widths(), kn.read_kept(self.context, FITS)[0])

    def shapes(self):
        return quality.shapes(self.game_records(), self.widths(), kn.read_kept(self.context, FITS)[0])

    def write(self, name, value):
        self.write_bytes(name, cat.as_bytes(value))

    def write_text(self, name, lines):
        self.write_bytes(name, ('\n'.join(lines) + '\n').encode('utf-8'))

    def write_bytes(self, name, data):
        storage.write(self.out / name, data)
        self.made.add(name)

    def knowledge(self):
        held = kn.Knowledge(self.context)
        for name in held.recovered:
            print('note: %s could not be read and the one before it is used' % name)
        return held

    def events(self):
        """{script: {year, stage}} of the game's own lists, an update's over the first version's."""
        found = {}
        for (_, language), one in sorted(self.scans()[0].items()):
            if language == inv.REFERENCE:
                for name, held in one['events'].items():
                    found.setdefault(name, held)
        return found

    def scripts(self):
        return {path for one in self.scans()[0].values() for path, _, _ in one['resources'] if path.endswith('.rsc')}

    def drawable(self):
        """Whether the translation's fonts have a character: its own letters, and what the game writes already."""
        letters, widths = set(self.settings().get('letters', '')), self.widths()
        shown = {c for record in self.game_records().values() for c in markup.visible(record['source'])}
        return lambda c: c in letters or c in shown or bool(widths.get(c))

    def drawers(self):
        """{(build, language): whether its fonts have a character} of every edition whose boot image is here."""
        scans, letters = self.scans()[0], frozenset(self.settings().get('letters', ''))
        return {(key, language): fonts.drawer(image, key, language, {c for entry in scans[key, language]['tables'].values() for text in entry['records'] for c in markup.visible(text)}, letters)
                for key, language, _, image in self.images(scans)}

    def filtered(self):
        args = self.args
        return [name for name in (args.category, args.table, args.character, args.event) if name] + \
            ['%s%s' % (letter, value) for letter, value, usual in (('r', args.records, batches.MOST_RECORDS), ('w', args.words, batches.MOST_WORDS), ('t', args.tokens, None)) if value != usual]

    def units(self, whole=False):
        """The units of the plan, or of the part of it that was asked for."""
        if whole or not self.filtered():
            return planner.units(self.records())
        args = self.args
        held = batches.chosen(self.records(), args.category, args.table, args.character, args.event)
        return planner.units(held, args.records, args.words, args.tokens, re.sub(r'[^a-z0-9]+', '-', '-'.join(self.filtered()).lower()))


# ------------------------------------------------------------------- reading commands

def extract(run):
    scans, absent, timing = run.scans()
    run.check(bool(scans), 'no version of the game was read')
    print('extract: %d versions read, %d not here, %d scans from the cache' % (len({key for key, _ in scans}), len(absent), sum(one['cached'] for one in timing)))


def inventory(run):
    scans, absent, _ = run.scans()
    records = run.records()
    _, rows, _ = run.regional()
    held = inv.resources(scans)
    total = inv.summary(scans, absent, records, rows, held)
    inv.write(run.out, records, held, total)
    run.made |= {'inventory.json', 'inventory.md'}
    run.check(len(records) == sum(total['categories'].values()), 'the categories do not add up')
    for (key, language), one in sorted(scans.items()):
        for path in sorted(set(one['scripts']) | set(one['unread_scripts'])):
            run.check(path not in one['unread_scripts'], '%s %s cannot be read: %s' % (key, path, one['unread_scripts'].get(path)))
    run.write('scripts.json', {'format': 1, 'what': '{version and language: {script: [commands, waits of a random length]}}; every one read to its end',
                               'scripts': {'%s %s' % pair: one['scripts'] for pair, one in sorted(scans.items())}, 'unread': total['unread_scripts']})
    run.check(len(run.game_records()) > 0, 'no text of the game')
    print('note: inventory identity %s' % sha256((run.out / 'records.jsonl').read_bytes())[:16])
    print('inventory: %d records, %d unique texts, %d words, %d files examined' % (total['records'], total['unique_texts'], total['words'], total['files_examined']))
    for name, count in sorted(total['categories'].items()):
        print('inventory: %s %d' % (name, count))


def roundtrip(run):
    rows = []
    for (key, language), one in sorted(run.scans()[0].items()):
        for table, held in sorted(one['tables'].items()):
            rows.append({'build': key, 'language': language, 'table': table, 'identical': held['round_trip'], 'only_the_chosen_text_changed': held['sentinel']})
            run.check(held['round_trip'], '%s of %s in %s is not written back the same' % (table, key, language))
            run.check(held['sentinel'], 'a longer text in %s of %s in %s changes other records' % (table, key, language))
    run.write('roundtrip.json', {'format': 1, 'tables': rows})
    print('roundtrip: %d tables' % len(rows))


def validate(run):
    translations, records, widths, drawable = run.translations(), run.game_records(), run.widths(), run.drawable()
    scans = run.scans()[0]
    most, found = run.largest(), []
    everything = run.west_is_whole()
    estimates = []
    for table, entries in sorted(translations.items()):
        for name, entry in sorted(entries.items()):
            if name not in records:
                # A text that no version has any more keeps its translation and is only marked.
                found.append((markup.WARNING, name, 'stale' if everything else 'absent', 'no version read has this text'))
                if everything and run.args.mark_stale and entry['state'] != 'stale':
                    entry['state'] = 'stale'
                continue
            if entry['state'] not in cat.SHOWN:
                continue
            for text in [entry['text']] + list(entry.get('builds', {}).values()):
                found += [(level, name, code, why) for level, code, why in
                          markup.check(records[name]['source'], text, drawable)]
                estimates += [(markup.WARNING, name, code, why) for code, why in quality.too_large(records[name], text, widths, most)]
                why = widths and text_widths.outside(records[name], text, widths)
                found += [(markup.ERROR, name, 'box', why)] if why else []
        if run.args.mark_stale:
            cat.write_translations(run.language, table, entries)
    errors = [one for one in found if one[0] == markup.ERROR]
    differences = [one for one in found if one[0] != markup.ERROR]
    for label, held in (('error', errors), ('difference', differences), ('estimate', estimates)):
        for _, name, code, why in held[:SHOWN]:
            print('%s: %s [%s] %s' % (label, name, code, why))
    run.check(not errors, '%d errors in the translations' % len(errors))
    run.write('validation.json', {'format': 2, 'what': 'proven: a broken rule; differences: what the text does not have as its original, which may be right; estimated: what may not fit',
                                  **{name: [list(one[1:]) for one in held] for name, held in (('proven', errors), ('differences', differences), ('estimated', estimates))}})
    growth = _growth(records, widths, most)
    run.write('growth.json', {'format': 1, 'what': 'lines wider than every one of the same kind if every text grew by this share; an estimate', 'tables': growth})
    print('validate: %d translations, %d errors, %d warnings, %d versions' % (sum(map(len, translations.values())), len(errors), len(differences) + len(estimates), len(scans)))


def _growth(records, widths, most):
    if not widths:
        return {}
    out = defaultdict(lambda: dict.fromkeys(('+%d%%' % round(share * 100) for share in GROWTHS), 0))
    for record in records.values():
        line = markup.width(record['source'], widths)
        fits = most[record['table'], record['subcategory']][0]
        for share in GROWTHS:
            out[record['table']]['+%d%%' % round(share * 100)] += line * (1 + share) > fits
    return {table: counts for table, counts in sorted(out.items())}


def coverage(run):
    records, rows = run.records(), defaultdict(Counter)
    for record in records.values():
        rows[record['category'], record['table']][record['state']] += 1
        rows[record['category'], record['table']]['records'] += 1
    table = [dict(category=category, table=name, records=held['records'], states={k: v for k, v in held.items() if k != 'records'},
                  covered=round(100 * sum(held[state] for state in cat.SHOWN) / held['records'], 2)) for (category, name), held in sorted(rows.items())]
    run.write('coverage.json', {'format': 1, 'tables': table})
    lines = ['# Coverage', '', '| Category | Table | Records | Translated | % |', '| --- | --- | ---: | ---: | ---: |']
    lines += ['| %s | %s | %d | %d | %.2f |' % (row['category'], row['table'], row['records'], sum(row['states'].get(s, 0) for s in cat.SHOWN), row['covered']) for row in table]
    run.write_text('coverage.md', lines)
    run.check(sum(row['records'] for row in table) == len(records), 'the coverage does not add up')
    done = sum(record['state'] in cat.SHOWN for record in records.values())
    print('coverage: %d of %d records translated' % (done, len(records)))


def _parity_before(run):
    """The counts of the last report that knew one kind of link only, kept from report to report for the comparison."""
    file = run.out / 'parity.json'
    try:
        held = cat.read_json(file) if file.is_file() else {}
    except cat.CatalogError:
        return {}
    if held.get('format') != 1:
        return held.get('before', {})
    out = defaultdict(Counter)
    for row in held['tables']:
        out[row['build'] + ' ' + row['language']].update(texts=row['texts'], linked=row['linked'])
    for key, language, *_ in held['disputed']:
        out[key + ' ' + language]['disputed'] += 1
    return {name: dict(count) for name, count in sorted(out.items())}


def parity(run):
    """Every text of the other regions in one class. Only the proven links go to sources/, which the port uses."""
    _, absent, _ = run.scans()
    links, rows, refused = run.regional()
    now = defaultdict(Counter)
    for row in rows:
        now[row['build'] + ' ' + row['language']].update(dict(row['how'], texts=row['texts'], linked=row['linked']))
        run.check(sum(row['how'].values()) == row['texts'] >= row['linked'], 'the classes of %s in %s do not add up' % (row['table'], row['build']))
    refused = sorted(set(map(tuple, refused)))
    run.write('parity.json', {'format': 2, 'versions_absent': absent, 'before': _parity_before(run), 'now': {name: dict(count) for name, count in sorted(now.items())}, 'tables': rows, 'left_out': refused})
    entries, read = {name: entry for table in run.translations().values() for name, entry in table.items()}, run.read_links()
    needed = set(entries)
    done = _done(run, entries)
    editions, refusals = _editions(run, links, read, entries, done)
    for row in refused:
        run.check(row[4] != context.CONFLICTING or row[0], '%s of %s is read as another text than the proven one' % (row[3], row[1]))
    for language, tables in sorted(links.items()):
        proven = {table: {native: english for native, (english, how) in sorted(held.items()) if how in context.APPLIED and how != context.OWN} for table, held in sorted(tables.items())}
        proven.update((table, held) for table, held in read.get(language, {}).get('links', {}).items() if '@' in table)
        own = {table: {name: {'text': entry['text'], 'state': 'reviewed' if entry['text'] else 'ignored', 'batch': planner.IDS.index(entry['batch']) + 1} for name, entry in held.items() if entry['text'] or entry['batch'] in done}
               for table, held in read.get(language, {}).get('own', {}).items()}
        own, unlinked = {'own': {table: held for table, held in own.items() if held}} if own else {}, lk.unlinked(run.scans()[0], links, language)
        own.update({'unlinked': unlinked} if unlinked else {})
        run.write('sources/sources-%s.json' % language, dict({'format': 1, 'language': language, 'tables': {table: held for table, held in proven.items() if held}}, **own))
        guessed = {table: {native: english for native, (english, how) in sorted(held.items()) if how not in context.APPLIED} for table, held in sorted(tables.items())}
        run.write('sources/suggested-%s.json' % language, {'format': 1, 'what': 'links nobody proved, which nothing uses', 'tables': {table: held for table, held in guessed.items() if held}})
        kept = {table: {native: english for native, english in held.items() if english in needed} for table, held in proven.items()}
        kept = {table: held for table, held in kept.items() if held}
        if run.args.write and kept:
            lost = _links_lost(run.language / 'sources' / ('sources-%s.json' % language), kept, needed)
            if lost and (absent or run.args.build):
                raise Failed('%d proven links of %s come from versions that are not here, and writing would lose them' % (lost, language))
            cat.write_json(run.language / 'sources' / ('sources-%s.json' % language), dict({'format': 1, 'language': language, 'tables': kept}, **own))
    owners = _owners(run)
    run.write('sources/owners.json', owners)
    if run.args.write:
        cat.write_json(run.language / 'sources' / 'owners.json', owners)
    run.write('editions.json', {'format': 1, 'what': 'what the port shows of each edition, by the batch that owns the text', 'rows': editions, 'refused': refusals})
    run.write_text('parity.md', _parity_markdown(rows, refused) + _editions_markdown(editions))
    print('parity: %d tables of other regions, %d of %d texts with a proven English one, %d left out as ambiguous or conflicting' % (
        len(rows), sum(row['linked'] for row in rows), sum(row['texts'] for row in rows), len(refused)))


def _owners(run):
    """What the log says of a text besides its id: the batch that owns it, a digit for each in the order of the ids or one for a
    whole table, and why it stays as the game has it."""
    file = run.context / 'KEPT.json'
    records, reasons, tables, kept = run.game_records(), cat.read_json(file)['records'] if file.is_file() else {}, {}, {}
    for table, entries in sorted(run.translations().items()):
        digits = ''.join(str(planner.IDS.index(planner.owner(records[name])) + 1) if name in records else str(len(planner.IDS)) for name in sorted(entries))
        tables[table] = digits[0] if len(set(digits)) == 1 else digits
        kept.update((name, reasons[name]) for name, entry in entries.items() if entry['state'] == 'ignored' and name in reasons)
    return {'format': 1, 'tables': tables, 'kept': dict(sorted(kept.items()))}


def _links_lost(file, kept, needed):
    """How many links of the file, to texts that still have a translation, are not among the new ones."""
    held = cat.read_json(file).get('tables', {}) if file.is_file() else {}
    return sum(english in needed and native not in kept.get(table, {}) for table, links in held.items() for native, english in links.items())


def _done(run, entries):
    """The batches whose texts of the game are all decided."""
    return set(planner.IDS) - {planner.owner(record) for name, record in run.game_records().items() if entries.get(name, {}).get('state') not in cat.REVIEWED + ('ignored',)}


def _editions(run, links, read, entries, done):
    batch_of = {name: planner.owner(record) for name, record in run.game_records().items()}
    rows, refused = lk.editions(run.scans()[0], links, read, entries, batch_of, done, inv.REFERENCE, run.drawers())
    for key, language, name, why in refused[:SHOWN]:
        print('refused: %s of %s in %s: %s' % (name, key, language, why))
    for row in rows:
        what = '%s in %s' % (row['build'], row['language'])
        run.check(row['texts'] == sum(row[state] for state in lk.STATES), 'the texts of %s do not add up' % what)
        run.check(not row[lk.REJECTED], '%s: the port refuses %d translations of %s' % (what, row[lk.REJECTED], row['batch']))
    return rows, refused


def _editions_markdown(rows):
    lines = ['', '## What the port shows of each edition', '', '| Version | Batch | Texts | %s |' % ' | '.join(lk.STATES), '| --- | --- | ---: |' + ' ---: |' * len(lk.STATES)]
    return lines + ['| %s %s | %s | %d | %s |' % (row['build'], row['language'], row['batch'] or '-', row['texts'], ' | '.join(str(row[state]) for state in lk.STATES)) for row in rows]


WHY = {context.SIBLING: 'the same words are proven in another version of the language, and the port replaces them here too',
       context.CONTEXT: "a scene shows the English text at the same place, or the tables are alike; none of the game's own numbers tells",
       context.NONE: 'the English tables have another number of rows, or other values and marks, so that a place proves nothing',
       context.REGIONAL: 'no western version has the text', context.CONFLICTING: 'two sources disagree', context.TECHNICAL: 'it has no word to translate',
       context.AMBIGUOUS: 'two versions have the same words for different English texts'}


def _parity_markdown(rows, refused):
    """Why each text of another region has no proven English one of its own."""
    left, tables, reasons = defaultdict(Counter), defaultdict(Counter), Counter((row[1], cat.stem(row[2]), row[4]) for row in refused)
    for row in rows:
        for how, count in row['how'].items():
            if how not in context.APPLIED:
                left[row['build'] + ' ' + row['language']][how] += count
                tables[cat.stem(row['table']), row['rows'], ', '.join(map(str, row['english_rows'])) or '-'][how] += count
    classes = [how for how in WHY if how != context.AMBIGUOUS]
    lines = ['# Texts of other regions without a proven English text', '', 'Nothing here is linked by force: only proven links are used.', '', '| Class | Texts | Why |', '| --- | ---: | --- |']
    lines += ['| %s | %d | %s |' % (how, sum(count[how] for count in left.values()), WHY[how]) for how in classes]
    for title, head, held in (('Versions', 'Version', left), ('Tables', 'Table, its rows, the English rows', tables)):
        lines += ['', '## ' + title, '', '| %s | %s |' % (head, ' | '.join(classes)), '| --- |' + ' ---: |' * len(classes)]
        lines += ['| %s | %s |' % (name if isinstance(name, str) else '%s, %s, %s' % name, ' | '.join(str(count[how]) for how in classes)) for name, count in sorted(held.items())]
    lines += ['', '## Left out as ambiguous or conflicting', '', '| Language | Table | Reason | Texts |', '| --- | --- | --- | ---: |']
    return lines + ['| %s | %s | %s | %d |' % (key + (count,)) for key, count in sorted(reasons.items())]


def other_formats(run):
    """What the files of no known format hold: words, only the names their makers gave, or neither."""
    try:
        known = {} if run.args.fresh else cat.read_json(run.cache / 'formats-known.json')
    except (cat.CatalogError, OSError):
        known = {}
    if known.get('identity') != formats.identity():
        known = {}
    versions = [('%s %s' % (key, language), language == 'japanese', Game(run.place_of(key)[0], key, language).archives) for key, language in sorted(run.scans()[0])]
    found, seen, left = formats.look(versions, known, run.args.workers)
    storage.write(run.cache / 'formats-known.json', cat.as_bytes(dict({'identity': formats.identity()}, **seen)), shared=True)
    count = Counter((path.rsplit('.', 1)[-1], one['holds'] if isinstance(one['holds'], str) else 'streams: ' + ', '.join(one['holds'])) for path, one in found.items())
    run.write('formats.json', {'format': 1, 'what': 'files that no tool reads as text, by what their bytes hold', 'kinds': [[ending, holds, number] for (ending, holds), number in sorted(count.items())],
                               'with_words': sorted(path for path, one in found.items() if one['holds'] == formats.WORDS), 'left_in_packages': left,
                               'official_translations': sorted(path for path, one in found.items() if one['holds'] == formats.OFFICIAL),
                               'videos': {path: one['holds'] for path, one in found.items() if one['kind'] == 'video'}})
    broken = [path for path, one in found.items() if one['kind'] == 'video' and set(one['holds']) & {'broken', 'unknown'}]
    run.check(not broken, 'videos that are not read to their end: ' + ', '.join(broken[:5]))
    print('formats: %d files, %d with words nobody explained, %d text tables of other official languages, %d with names their makers gave, %d videos' % (
        len(found), *(sum(one['holds'] == held for one in found.values()) for held in (formats.WORDS, formats.OFFICIAL, formats.OWN_NAMES)), sum(one['kind'] == 'video' for one in found.values())))


def _known_fonts(run):
    """{version and language: {identity, what fonts.check told}} of the last run; one whose pictures are gone is not known."""
    try:
        held = cat.read_json(run.out / 'fonts' / 'known.json')
    except (cat.CatalogError, OSError):
        return {}
    return {name: one for name, one in held.items() if all((run.out / 'fonts' / ('%s-%s-%s.png' % (row['build'], row['language'], row['font']))).is_file() for row in one['told']['rows'] if row['added'])}


def font_pictures(run):
    known, found, met = {} if run.args.fresh else _known_fonts(run), {}, {}
    for key, language, folders, image in run.images(run.scans()[0]):
        name = '%s %s' % (key, language)
        identity = sha256('\n'.join((inv.identity(key, language, folders), fonts.tools_identity(), sha256(image.read_bytes()))).encode())
        if known.get(name, {}).get('identity') != identity:
            known[name] = {'identity': identity, 'told': fonts.check(key, language, folders, image, run.out / 'fonts', met)}
        found[name] = known[name]['told']
        for row in found[name]['rows']:
            wrong = [row['problem']] * bool(row['problem']) + ['without ' + ' '.join(row['blank_after'])] * bool(row['blank_after']) + row['looks_wrong']
            run.check(not wrong, '%s of %s: %s' % (row['font'], key, '; '.join(wrong)))
        run.check(not found[name]['absent'], '%s has no %s' % (name, ' '.join('U+%04X' % ord(c) for c in found[name]['absent'])))
    run.write('fonts/known.json', known)
    fonts.write_report(run.out, found)
    run.made.add('fonts.json')
    rows = [row for one in found.values() for row in one['rows']]
    print('fonts: %d fonts, %d without every letter by themselves, pictures in fonts' % (len(rows), sum(bool(row['missing']) for row in rows)))


def pictures(run):
    args = run.args
    if args.preview or args.redraw:
        key = (args.build or ['CUSA19610-1.00'])[0]
        folders, why = run.place_of(key)
        if why:
            raise Failed('%s: %s' % (key, why))
        game = Game(folders, key, inv.NATIVE[key.partition('-')[0]][0])
        if args.preview:
            print('visual: ' + ', '.join(visual.preview(game, args.preview.lower(), run.out / 'visual')))
            return
        if not args.texture or not args.image:
            raise Failed('--redraw needs --texture and --image')
        path = args.redraw.lower()
        old = game.read(path)
        file = run.language / 'visual' / (path.replace('/', '-').rsplit('.', 1)[0] + '.pic')
        size = visual.write_visual(file, path, [(picture_pack.XBOX_ICONS if args.xbox else picture_pack.OWN_ICONS, old, visual.redrawn(old, args.texture, args.image))])
        print('visual: %s, %d bytes' % (file.name, size))
        return
    rows, known = {}, visual.inventory(run.language) if (run.language / 'context' / 'PICTURES.json').is_file() else None
    if known:
        wrong = visual.disagreements(known, visual.packs(run.language))
        run.check(not wrong, 'pictures whose pack and decision disagree: %s' % ', '.join(wrong[:5]))
        count = Counter(row['state'] for row in known['pictures'])
        print('visual: %d pictures and %d videos decided: %s' % (len(known['pictures']), len(known['videos']), ', '.join('%d %s' % (count[state], state) for state in visual.STATES)))
    if known:
        shown = visual.foreign(known)
        run.check(not shown, 'pictures left as another language\'s that Portuguese shows: %s' % ', '.join(shown[:5]))
        run.check(not visual.contradicted(known), 'pictures kept as the same everywhere that a version has redrawn: %s' % ', '.join(visual.contradicted(known)[:5]))
        decided = visual.decisions(run.language)
        wrong = visual.against_spanish(known, visual.packs(run.language), decided) if decided is not None else []
        run.check(not wrong, 'pictures outside of the scope of the official Spanish: %s' % '; '.join(wrong[:5]))
    for key in inv.builds():
        folders, why = run.place_of(key)
        if why or (args.build and key not in args.build):
            continue
        if known:
            new = [path for folder in folders for path in visual.undecided(known, key, folder)]
            run.check(not new, 'pictures or videos without a decision in %s: %s' % (key, ', '.join(new[:5])))
        if not key.endswith('-1.00'):
            continue  # an update's pictures are listed in resources.csv
        rows[key] = visual.candidates(key, folders[0])
    visual.write_report(run.out, rows, known)
    run.made.add('visual.json')
    for key, held in sorted(rows.items()):
        count = Counter(row['evidence'] for row in held)
        run.check(all(row['path'].endswith('.ftx') for row in held), 'something that is no picture in %s' % key)
        print('visual: %s: %s' % (key, ', '.join('%d %s' % (number, name) for name, number in sorted(count.items()))))


# ---------------------------------------------------------------------- reports

def missing(run):
    rows = [{'id': record['id'], 'category': record['category'], 'table': record['table'], 'event': record['event'], 'state': record['state']}
            for record in batches.ordered(run.records()) if record['state'] not in batches.DONE]
    run.write('missing.json', {'format': 1, 'records': rows})
    print('missing: %d records' % len(rows))


def duplicates(run):
    held, translations = defaultdict(list), run.translations()
    for record in run.game_records().values():
        held[record['source']].append(record)
    rows = []
    for _, group in sorted(held.items(), key=lambda item: (-len(item[1]), item[0])):
        if len(group) > 1:
            texts = {translations[r['table']][r['id']]['text'] for r in group if r['id'] in translations.get(r['table'], {})}
            rows.append({'ids': [r['id'] for r in group], 'count': len(group), 'different_translations': len(texts) > 1})
    run.write('duplicates.json', {'format': 1, 'groups': rows})
    print('duplicates: %d texts appear more than once, %d are translated in different ways' % (len(rows), sum(row['different_translations'] for row in rows)))


def conflicts(run):
    ours = set(run.translations()) | set(name for name in visual.FONTS)
    rows = []
    for file in sorted((Path(run.args.mods)).glob('*/manifest.json')) if run.args.mods else []:
        mod = cat.read_json(file)
        shared = sorted({resource['path'] for resource in mod.get('resources', [])} & ours)
        whole = mod.get('type') == 'translation'
        if shared or whole:
            rows.append({'mod': mod.get('id', file.parent.name), 'files': shared, 'what_happens': 'its texts are used and the translation is off' if whole else 'its files are used in place of the translation\'s'})
    run.write('conflicts.json', {'format': 1, 'mods': rows})
    print('conflicts: %d mods with files of the translation' % len(rows))


def progress(run):
    made, records = run.units(), run.records()
    total = batches.write_plan(run.out / 'batches', made, run.settings()['glossary'])
    states = Counter(record['state'] for record in records.values())
    run.write('progress.json', {'format': 1, 'states': dict(states), 'units': total['total'], 'done': total['done'], 'next': total['next']})
    if not run.filtered():
        run.check(sum(one['records'] for one in total['units']) == len(records), 'the units leave records out')
    print('progress: %d of %d units done, next %s' % (total['done'], total['total'], total['next'] or 'none'))


def _package(run, unit):
    records = run.records()
    return session.package(unit, records, run.translations(), run.knowledge(), memory.Memory(records, run.translations()), run.largest())


def _journal(run, held, active=None):
    """The journal as the translations have it now, with the unit that is being worked on."""
    journal, how = session.load(run.context)
    made = run.units(whole=True)
    if active and any(unit['id'] == active for unit in made):
        journal['active'] = {'unit': active}
    new = session.repaired(journal, made, planner.corpus_identity(run.records()), held.glossary_version())
    if new != journal or how != 'whole':
        session.save(run.context, new)
    return new, made


def batch(run):
    action, rest = run.args.action or 'plan', run.args.values
    if action == 'plan':
        return progress(run)
    if action == 'import':
        for file in rest:
            import_sheet(run, file)
        if not run.args.no_journal:
            _journal(run, run.knowledge())
        return None
    made = run.units()
    if action == 'take':
        chosen = next((unit for unit in made if unit['id'] == rest[0]), None)
        if chosen is None:
            raise Failed('no unit %s' % rest[0])
    else:
        chosen = session.next_unit(session.load(run.context)[0], made, run.args.batch)
        if chosen is None:
            raise Failed('every unit is done')
    file = run.out / 'batches' / (chosen['id'] + '.json')
    if file.is_file() and not run.args.replace:
        raise Failed('%s was already taken; --replace writes it again' % chosen['id'])
    held = _package(run, chosen)
    cat.write_json(file, held)
    if not run.filtered():
        _journal(run, run.knowledge(), chosen['id'])
    print(json.dumps(dict(batches.manifest(chosen, run.settings()['glossary']), estimated_tokens_of_the_sheet=held['estimated_tokens']), ensure_ascii=False, indent=1))
    return None


# ------------------------------------------------------------------- the five batches

def main_batches(run):
    """BATCHES.json, BATCHES.md and the five planning documents; in the language folder only with --write."""
    records, made, held = run.records(), run.units(whole=True), run.knowledge()
    for problem in planner.problems(made, records):
        run.check(False, problem)
    run.check(True, 'the plan was looked at')
    notes = _notes_of_batches(run)
    total = planner.manifest(made, records, held.glossary_version(), {key for key, _ in run.scans()[0]}, notes)
    for folder in [run.out / 'context'] + ([run.context] if run.args.write else []):
        durable = folder == run.context
        cat.write_json(folder / 'BATCHES.json', total, durable)
        cat.write_bytes(folder / 'BATCHES.md', planner.as_markdown(total).encode('utf-8'), durable)
        for name, text in plans.documents(total).items():
            cat.write_bytes(folder / 'batches' / name, text.encode('utf-8'), durable)
    run.made |= {'context/BATCHES.json', 'context/BATCHES.md'}
    run.check(total['records'] == len(records) and total['words'] == sum(record['words'] for record in records.values()), 'the five batches do not add up')
    for row in total['batches']:
        print('batches: %s %s: %d records, %d words, %d units, %.2f%% translated, next %s' % (
            row['id'], row['title'], row['records'], row['words'], row['units'], planner.percent(row, 'translated'), row['next_unit'] or 'none'))


def _notes_of_batches(run):
    """What is known to stand in the way of a batch."""
    absent = run.scans()[1]
    every = ['versões não lidas: ' + ', '.join(sorted(absent))] if absent else []
    review, _ = kn.read_kept(run.context, quality.REVIEW)
    waiting = Counter(one['batch'] for one in (review or {}).get('items', []) if one['state'] == 'open')
    return {name: every + (['%d itens na fila de revisão' % waiting[name]] if waiting[name] else []) for name in planner.IDS}


def unit_context(run):
    made = run.units()
    wanted = run.args.action
    chosen = next((unit for unit in made if unit['id'] == wanted), None) if wanted else session.next_unit(session.load(run.context)[0], made, run.args.batch)
    if chosen is None:
        raise Failed('no unit %s' % wanted if wanted else 'every unit is done')
    held = _package(run, chosen)
    run.write('context/%s.json' % chosen['id'], held)
    print('context: %s, %d texts, about %d tokens, %d people, %d decisions, %d earlier translations' % (
        chosen['id'], len(held['entries']), held['estimated_tokens'], len(held['context'].get('people', [])), len(held['context'].get('decisions', [])),
        len(held['context'].get('translated_before', {}))))


def resume(run):
    """Compares the journal with the translations, repairs it and names the next unit."""
    held, made = run.knowledge(), run.units(whole=True)
    journal, how = session.load(run.context)
    if how in ('recovered', 'lost'):
        print('resume: %s could not be read: %s' % (session.PROGRESS, 'the one before it is used' if how == 'recovered' else 'the work is counted again and its notes are gone'))
    wrong = session.compare(journal, made, planner.corpus_identity(run.records()), held.glossary_version())
    for one in wrong[:SHOWN]:
        print('resume: %s' % one)
    for name, count, why in session.sheets_left(run.out / 'batches', run.translations()):
        print('resume: the sheet %s %s' % (name, why or 'has %d texts that were not brought in' % count))
    journal, _ = _journal(run, held)
    following = session.next_unit(journal, made, run.args.batch)
    states = Counter(planner.unit_state(unit) for unit in made)
    print('resume: %d units done, %d begun, %d to do, %d blocked; %d disagreements repaired' % (states['done'], states['started'], states['pending'], states['blocked'], len(wrong)))
    print('resume: next %s' % ('%s of %s, %d texts left' % (following['id'], following['batch'], sum(r['state'] in cat.OPEN for r in following['records'])) if following else 'none'))


def handoff(run):
    """Keeps a note, and writes CONTEXT.md and SESSION_HANDOFF.md for a session that knows nothing of this one."""
    held, made = run.knowledge(), run.units(whole=True)
    journal, _ = session.load(run.context)
    wrong = session.compare(journal, made, planner.corpus_identity(run.records()), held.glossary_version())
    if run.args.action:
        if not run.args.values:
            raise Failed('a note is a kind and a text: ' + ', '.join(session.NOTES))
        session.note(journal, run.args.action, ' '.join(run.args.values))
        session.save(run.context, journal)
    journal, _ = _journal(run, held)
    review, _ = kn.read_kept(run.context, quality.REVIEW)
    total = planner.manifest(made, run.records(), held.glossary_version(), {key for key, _ in run.scans()[0]}, _notes_of_batches(run))
    following = session.next_unit(journal, made, run.args.batch)
    cat.write_bytes(run.context / 'CONTEXT.md', session.context_markdown(total, held, sum(one['state'] == 'open' for one in (review or {}).get('items', []))).encode('utf-8'))
    text = session.handoff_markdown(journal, following, wrong, session.sheets_left(run.out / 'batches', run.translations()), run.records(), held)
    cat.write_bytes(run.context / 'SESSION_HANDOFF.md', text.encode('utf-8'))
    print('handoff: next %s, %d notes' % (following['id'] if following else 'none', sum(map(len, journal['notes'].values()))))


# ---------------------------------------------------------- what is known and decided

def _reopen(run, names, why):
    """Texts that an answer touches wait for a person: their words stay, and an approved one keeps its state too."""
    count, translations = 0, run.translations()
    review, _ = kn.read_kept(run.context, quality.REVIEW)
    review = review or {'format': 1, 'items': []}
    for table, entries in translations.items():
        changed = [name for name in names if name in entries and entries[name]['state'] in cat.SHOWN]
        for name in changed:
            if entries[name]['state'] == 'approved':
                quality.ask(review, name, why, planner.owner(run.records()[name]))
            else:
                entries[name]['state'] = 'needs_review'
        if changed:
            cat.write_translations(run.language, table, entries)
        count += len(changed)
    kn.write_kept(run.context, quality.REVIEW, review)
    run._records = None
    return count


def _decide(run, held, items, what, key, touched):
    """approve and revise, for terms and for decisions."""
    action, rest, why = run.args.action, run.args.values, run.args.why
    if not rest or action == 'revise' and len(rest) < 2:
        raise Failed('%s %s needs an id%s' % (what, action, ' and a text' if action == 'revise' else ''))
    one = kn.find(items, rest[0], what)
    if action == 'approve':
        one['why'] = why or one['why']
        kn.approve(one)
        names = []
    else:
        kn.revise(one, key, ' '.join(rest[1:]), why, run.args.batch or one['batch'])
        names = touched(one)
    wrong = kn.problems(held, run.scripts())
    if wrong:
        raise Failed('nothing was changed: ' + wrong[0])
    held.save()
    kn.write_markdown(held, run.context, run.events())
    count = _reopen(run, names, '%s changed: %s' % (one['id'], why)) if names else 0
    print('%s: %s is %s; %d texts mention it, %d translations wait for a review' % (what, one['id'], one['state'], len(names), count))


def glossary(run):
    held, action = run.knowledge(), run.args.action
    if action in ('approve', 'revise'):
        return _decide(run, held, held.terms, 'glossary', 'translation', lambda one: kn.affected(one, run.records()))
    if action == 'show':
        text = ' '.join(run.args.values).lower()
        found = [one for one in held.terms if text in (one['source'] + ' ' + one['translation'] + ' ' + one['id']).lower()]
        for one in found[:SHOWN]:
            print('glossary: %s %s = %s (%s), in %d texts' % (one['id'], one['source'], one['translation'] or '-', one['state'], len(kn.affected(one, run.records()))))
        return None
    if action:
        raise Failed('glossary is one of show, approve, revise')
    for one in kn.problems(held, run.scripts()):
        run.check(False, one)
    found = kn.candidates(run.records(), held.terms)
    run.write('context/candidates.json', {'format': 1, 'what': 'names and repeated words the glossary lacks; suggestions only', 'terms': found})
    print('glossary: version %s, %s; %d candidates' % (held.glossary_version(), ', '.join('%s %d' % item for item in sorted(Counter(one['state'] for one in held.terms).items())) or 'no term',
                                                      len(found)))
    return None


def characters(run):
    held, records = run.knowledge(), run.records()
    rows = Counter((r['speaker']['person'] or 'unknown', planner.owner(r)) for r in records.values() if r['character'] or r['speaker']['person'])
    if run.args.action:
        one = kn.find(held.characters, run.args.action, 'character')
        print(json.dumps({key: value for key, value in one.items() if value}, ensure_ascii=False, indent=1))
        print('characters: %s says %s' % (one['name'], ', '.join('%d in %s' % (count, batch_id) for (who, batch_id), count in sorted(rows.items()) if who == one['id']) or 'nothing'))
        return
    found = inv.speakers(records)
    for key, held_by in (('by_character_and_batch', rows), ('by_character_and_year', Counter((r['speaker']['person'] or 'unknown', str(r['year'])) for r in records.values() if r['character']))):
        found[key] = {'%s %s' % pair: count for pair, count in sorted(held_by.items())}
    found['by_event'] = {event: dict(sorted(count.items())) for event, count in sorted(_by_event(records).items())}
    run.write('characters.json', dict({'format': 1}, **found))
    known = found['texts'] - found['confidence'].get('unknown', 0) - found['confidence'].get('ambiguous', 0)
    print('characters: %d sheets, %d of %d spoken texts have a known speaker, %d differ between actor and voice' % (len(held.characters), known, found['texts'], found['actor_and_voice_differ']))


def _by_event(records):
    out = defaultdict(Counter)
    for record in records.values():
        if record['character']:
            out[record['event']][record['speaker']['person'] or 'unknown'] += 1
    return out


def continuity(run):
    held, action = run.knowledge(), run.args.action
    if action in ('approve', 'revise'):
        records = run.records()
        return _decide(run, held, held.decisions, 'continuity', 'decision', lambda one: sorted(name for name, record in records.items() if kn.reaches(one, record, held)))
    if action == 'show':
        text, records = ' '.join(run.args.values), run.records()
        for one in held.decisions:
            if text.lower() in json.dumps(one, ensure_ascii=False).lower() or text in records and kn.reaches(one, records[text], held):
                print('continuity: %s %s: %s (%s)' % (one['id'], one['topic'], one['decision'], one['state']))
        return None
    if action:
        raise Failed('continuity is one of show, approve, revise')
    for one in kn.problems(held, run.scripts()):
        run.check(False, one)
    events = run.events()
    for folder in [run.out / 'context'] + ([run.context] if run.args.write else []):
        kn.write_markdown(held, folder, events)
    several = memory.Memory(run.records(), run.translations()).several_senses()
    run.write('context/several-senses.json', {'format': 1, 'what': 'equal words translated in more than one way, which may be right', 'texts': several})
    print('continuity: %d characters, %d relations, %d decisions, %d events with notes of %d, %d texts with several translations' % (
        len(held.characters), len(held.relations), len(held.decisions), len(held.events), len(events), len(several)))
    return None


def fits(run):
    """FITS.json: the sizes, without a word of them, of the official French, German, Italian and Spanish texts of the reference
    version. They are drawn in the same places, so what is not larger fits."""
    folders, _ = run.place_of(FITS_OF)
    game, widths, places, languages, shapes = Game(folders, FITS_OF, inv.REFERENCE), run.widths(), {}, {}, {}
    rows = {}
    for record in run.game_records().values():
        for build, number, _ in record['places']:
            if build == FITS_OF:
                rows[record['table'], number] = record['subcategory']
    for path in game.paths('.fms'):
        language, _, table = path.lower().partition('/')
        if language not in OFFICIAL or not table.startswith('fms/'):
            continue
        languages[language] = languages.get(language, 0) + 1
        for number, text in enumerate(fmsb.parse(game.read(path))):
            kind = rows.get((table, number))
            if text and kind is not None:
                held = places.setdefault(table, {}).get(kind, (0, 0, 0))
                places[table][kind] = tuple(map(max, held, quality.size(text, widths)))
                known = shapes.setdefault(table, {})
                known[kind] = quality.wider(known.get(kind, []), quality.shape(text, widths))
    whole = run.check(len(languages) == len(OFFICIAL), 'official languages found: %s' % ', '.join(sorted(languages)))
    held = {'format': 1, 'what': 'largest width, lines and bytes in %s of %s; numbers only' % (', '.join(sorted(languages)), FITS_OF),
            'places': {table: dict(sorted(kinds.items())) for table, kinds in sorted(places.items())},
            'shapes': {table: dict(sorted(kinds.items())) for table, kinds in sorted(shapes.items())}}
    run.write('fits.json', held)
    if run.args.write and whole:
        cat.write_json(run.context / FITS, held)
        if Path(run.language).resolve() == LANGUAGE.resolve():
            largest = quality.largest(run.game_records(), widths, held)
            found = text_widths.limits(run.game_records(), run.translations(), widths, largest)
            storage.write(ROOT / text_widths.FILE, text_widths.as_source(found, text_widths.most_lines(largest)).encode('utf-8'))
    print('fits: %d places of %d tables' % (sum(map(len, places.values())), len(places)))


def _findings(run):
    records = run.game_records()
    return quality.findings(records, run.translations(), run.knowledge(), run.drawable(), run.widths(), run.largest(), run.shapes(), run.west_is_whole())


def check_quality(run):
    found, layouts = _findings(run), quality.layouts(run.game_records(), run.translations(), run.widths(), run.shapes())
    broken = [one for one in found if one['level'] == quality.FAILURE]
    for one in broken[:SHOWN]:
        print('quality: %s [%s] %s' % (one['id'], one['code'], one['detail']))
    run.check(not broken, '%d broken rules in the translations' % len(broken))
    run.write('quality.json', {'format': 1, 'what': 'a failure is a broken rule, an alert a place to look at; the quality of a translation is for people to tell',
                               'counts': quality.counts(found), 'layouts': layouts, 'failures': broken, 'alerts': [one for one in found if one['level'] == quality.ALERT]})
    for how, kinds in layouts.items():
        print('quality: %s: %d' % (how, sum(map(len, kinds.values()))))
    print('quality: %d failures, %d alerts' % (len(broken), len(found) - len(broken)))


def review(run):
    former, how = kn.read_kept(run.context, quality.REVIEW)
    action, rest = run.args.action, run.args.values
    held = quality.queue(former, _findings(run), run.translations(), run.records())
    if action == 'settle':
        count = quality.settle(held, rest[0] if rest else '', rest[1] if len(rest) > 1 else None, run.args.why)
        print('review: %d settled' % count)
    elif action == 'ask':
        if len(rest) < 2 or rest[0] not in run.records():
            raise Failed('review ask needs the id of a text and a question')
        quality.ask(held, rest[0], ' '.join(rest[1:]), planner.owner(run.records()[rest[0]]))
    elif action:
        raise Failed('review is one of settle, ask')
    if action or run.args.write:
        kn.write_kept(run.context, quality.REVIEW, held)
    run.write('context/' + quality.REVIEW, held)
    waiting = Counter(one['batch'] or 'none' for one in held['items'] if one['state'] == 'open')
    unread = Counter(planner.owner(record) for record in run.game_records().values() if record['state'] in ('translated', 'needs_review'))
    print('review: %d open questions%s, %d settled; %d translations nobody reviewed' % (
        sum(waiting.values()), ''.join(', %d in %s' % (count, name) for name, count in sorted(waiting.items())), len(held['items']) - sum(waiting.values()), sum(unread.values())))


def read_whole(run):
    """How every text of the game stands to the last reading of it, and the ids that were read now."""
    records, translations, held = run.game_records(), run.translations(), readings.load(run.context)
    file = run.context / 'KEPT.json'
    known = json.loads(file.read_text(encoding='utf-8')) if file.is_file() else {'reasons': {}, 'records': {}}
    reasons = {name: known['reasons'].get(why, '') for name, why in known['records'].items()}
    if run.args.action == 'read':
        if not run.args.values:
            raise Failed('readings read needs a file with the ids that were read')
        now = Path(run.args.values[0]).read_text(encoding='utf-8').split()
        unknown = [name for name in now if name not in records or name not in translations.get(records[name]['table'], {})]
        if unknown:
            raise Failed('no translation of %s' % ', '.join(unknown[:SHOWN]))
        held.update({name: readings.digest(translations[records[name]['table']][name]) for name in now})
        readings.save(run.context, held, records, {name for entries in translations.values() for name in entries})
        print('readings: %d texts read' % len(now))
    elif run.args.action:
        raise Failed('readings has one action: read')
    rows = readings.table(records, translations, held, reasons)
    run.write('readings.json', {'format': 1, 'what': 'how each text stands to the last whole reading of it; readings.csv has the rows', 'counts': readings.counts(rows)})
    run.write_bytes('readings.csv', readings.as_csv(rows).encode('utf-8'))
    for how in (readings.UNREAD, readings.CHANGED, readings.UNEXPLAINED, readings.OPEN):
        names = [row['id'] for row in rows if row['standing'] == how]
        waits = how == readings.OPEN and not run.settings().get('released')
        run.check(waits or not names, '%d texts: %s: %s' % (len(names), how, ', '.join(names[:3])))
    for how, count in sorted(Counter(row['standing'] for row in rows).items()):
        print('readings: %d %s' % (count, how))


def import_sheet(run, file):
    """Brings a finished batch into the language folder; nothing of it when one text breaks a rule."""
    held, records, drawable, translations = batches.read_sheet(file), run.records(), run.drawable(), run.translations()
    errors, new = [], defaultdict(dict)
    for entry in held['entries']:
        record = records.get(entry.get('id'))
        if record is None or entry.get('source') != record['source']:
            errors.append('%s: the game has another text now' % entry.get('id'))
            continue
        state = entry.get('state') or 'pending'
        if state not in cat.STATES:
            errors.append('%s: the state is one of %s' % (record['id'], ', '.join(cat.STATES)))
            continue
        text = fonts.composed(entry.get('translation') or '')
        if not text:
            if state in cat.SHOWN:
                errors.append('%s: %s without a text' % (record['id'], state))
            elif state in ('ignored', 'unsupported'):
                new[record['table']][record['id']] = {'text': '', 'state': state}
            continue
        errors += ['%s: %s' % (record['id'], why) for level, _, why in markup.check(record['source'], text, drawable) if level == markup.ERROR]
        before = translations.get(record['table'], {}).get(record['id'], {})
        if before.get('text', text) != text and not run.args.why and (before['state'] == 'approved' or before['state'] in cat.REVIEWED and held.get('batch') in planner.IDS and
                                                                      held['batch'] != planner.owner(record)):
            errors.append('%s: its translation is %s; another one needs a reason, --why' % (record['id'], before['state']))
        new[record['table']][record['id']] = {'text': text, 'state': 'translated' if state == 'pending' else state}
    if 'port' in new:
        errors.append('texts of the port go in launcher/localization/pt_br_ui_text.cpp')
    if errors:
        print('\n'.join(errors[:SHOWN]))
        raise Failed('nothing was imported: %d errors' % len(errors))
    histories = [kept for kept in (with_history(run.language, table, translations.get(table, {}), entries, run.args.why) for table, entries in new.items()) if kept]
    for file, kept in histories:  # before the translations: an import that is cut short loses none
        cat.write_json(file, kept)
    for table, entries in new.items():
        merged = dict(translations.get(table, {}))
        for name, entry in entries.items():
            merged[name] = dict(merged.get(name, {}), **entry)
        cat.write_translations(run.language, table, merged)
    run._records = None
    print('batch: %d texts brought in' % sum(map(len, new.values())))


def with_history(language, table, old, new, why=None):
    """(file, contents) of history/<table>.json with the translations that other words replace, which the port does not embed;
    None when nothing is."""
    changed = {name: old[name] for name, entry in new.items() if name in old and old[name]['text'] != entry['text']}
    if not changed:
        return None
    file = Path(language) / 'history' / (cat.stem(table) + '.json')
    held = cat.read_json(file) if file.is_file() else {'format': 1, 'table': table, 'entries': {}}
    if not isinstance(held, dict) or held.get('format') != 1 or held.get('table') != table or not isinstance(held.get('entries'), dict):
        raise cat.CatalogError('history/%s is not the history of its table; nothing was imported' % file.name)
    for name, entry in changed.items():
        kept, past = dict({'text': entry['text'], 'state': entry['state']}, **({'why_changed': why} if why else {})), held['entries'].setdefault(name, [])
        if not past or past[-1] != kept:
            past.append(kept)
    return file, held


def read_logs(run):
    args = run.args
    files = [Path(log) for log in args.logs]
    if not files:
        files = [log for folder in telemetry.LOGS for log in telemetry.logs_in(ROOT / folder)]
    found = [session for file in files for session in telemetry.sessions(file)]
    if args.last:
        found = found[-args.last:]
    records = run.records() if found else None
    decided = {path: row['decision'] for path, row in (visual.decisions(run.language) or {}).items()}
    report = telemetry.analyse(found, records, telemetry.stamps(run.language) if found else None, decided)
    run.write_bytes('telemetry.json', telemetry.as_json(report).encode('utf-8'))
    run.write_bytes('telemetry.md', telemetry.as_markdown(report).encode('utf-8'))
    print('telemetry: %d sessions, %d kinds of problem, %d new in the last one, %d texts to work on' % (
        len(found), len(report['problems']), len(report['new_in_the_last']), len(report['work'])))


def shared_names():
    return [line for line in (HERE / 'shared_reports.txt').read_text(encoding='utf-8').split('\n') if line.strip() and not line.startswith('#')]


def _phrases(text):
    words = [word.lower() for word in inv.WORD.findall(text)]
    return {hash(tuple(words[at:at + PHRASE])) for at in range(len(words) - PHRASE + 1)}


def _why_private(text, phrases):
    """What keeps a report on this computer, '' for nothing."""
    if any(shown in text for folder in (ROOT, Path.home()) for shown in (str(folder), folder.as_posix(), json.dumps(str(folder))[1:-1])):
        return 'a folder of this computer'
    return 'words of the game' if ASIAN.search(text) or _phrases(text) & phrases else ''


def _shared(run):
    """shared.json: the reports that may leave this computer, each as it was when it was looked through."""
    records = run._records or {}
    phrases = {phrase for record in records.values() if record['table'] != 'port' for phrase in _phrases(markup.visible(record['source']))}
    held, kept = {}, {}
    for name in shared_names():
        file = run.out / name
        if name not in run.made:
            kept[name] = 'this run did not make it'
            continue
        data = file.read_bytes()
        why = _why_private(data.decode('utf-8', 'replace'), phrases)
        if why:
            kept[name] = why
        else:
            held[name] = sha256(data)
    run.write('shared.json', {'format': 1, 'corpus': planner.corpus_identity(records) if records else None, 'builds': sorted({key for key, _ in run._scans[0]}) if run._scans else [], 'files': held, 'left_out': kept})
    for name, why in sorted(kept.items()):
        if why != 'this run did not make it':
            print('note: %s stays on this computer: %s' % (name, why))


def _storage(run):
    """What this run wrote and read, and what its folders hold now."""
    guard, sizes = storage._active, {}
    for title, folder in {'reports': run.out, 'shared cache': run.cache}.items():
        kinds = Counter()
        for path in sorted(folder.rglob('*')):
            if path.is_file():
                kinds[path.relative_to(folder).parts[0]] += path.stat().st_size
        sizes[title] = dict(kinds, all=sum(kinds.values()))
    run.write('storage.json', {'format': 1, 'written': guard.written, 'files_written': guard.files, 'largest_file': guard.largest, 'refused': guard.refused,
                               'most_a_file': guard.most_file, 'most_a_run': guard.most_run, 'counts': dict(sorted(storage.counts.items())), 'folders': sizes})
    print('storage: %.1f MB in %d files written, the largest %.1f MB, %.1f MB read from the game; %s' % (guard.written / 1e6, guard.files, guard.largest / 1e6, storage.counts['bytes read from the game'] / 1e6, ', '.join(
        '%s %d' % item for item in sorted(storage.counts.items()) if not item[0].startswith('bytes')) or 'nothing used again'))


def report(run):
    """report.md: which report is where, and the times of this run."""
    names = sorted(path.name for path in run.out.iterdir() if path.suffix in ('.json', '.md', '.csv', '.jsonl') and path.name != 'report.md')
    lines = ['# Portuguese (Brazil): reports of this computer', '', '`records.jsonl`, `scans`, `batches` and `context` hold texts of the game. Do not share them.', '']
    lines += ['- ' + name for name in names] + ['', '| Step | Seconds |', '| --- | ---: |']
    lines += ['| %s | %.2f |' % (name, seconds) for name, seconds in run.times.items()]
    run.write_text('report.md', lines)
    run.write('times.json', {'format': 1, 'seconds': {name: round(seconds, 3) for name, seconds in run.times.items()}})
    _storage(run)
    _shared(run)
    print('report: %d files' % (len(names) + 4))


def _report_what_is_there(run):
    """After a failure the reports made before it are still told apart from those of earlier runs."""
    try:
        report(run)
    except (ValueError, OSError) as error:
        print('note: no list of the reports: %s' % type(error).__name__)


COMMANDS = {'extract': extract, 'inventory': inventory, 'roundtrip': roundtrip, 'validate': validate, 'coverage': coverage, 'parity': parity, 'formats': other_formats,
            'fonts': font_pictures, 'visual': pictures, 'missing': missing, 'duplicates': duplicates, 'conflicts': conflicts, 'batch': batch,
            'progress': progress, 'telemetry': read_logs, 'report': report, 'batches': main_batches, 'context': unit_context, 'resume': resume, 'handoff': handoff,
            'glossary': glossary, 'characters': characters, 'continuity': continuity, 'review': review, 'quality': check_quality, 'readings': read_whole, 'fits': fits}
ALL = ('extract', 'inventory', 'roundtrip', 'validate', 'coverage', 'parity', 'formats', 'fonts', 'visual', 'missing', 'duplicates', 'conflicts', 'progress', 'batches', 'glossary', 'characters', 'continuity',
       'quality', 'readings', 'review', 'telemetry', 'report')
BRIEF = ('inventory', 'validate', 'coverage', 'parity', 'progress', 'batches', 'quality', 'readings', 'telemetry', 'report')


def parser():
    one = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    one.add_argument('command', choices=['all', 'reports'] + sorted(COMMANDS))
    one.add_argument('action', nargs='?', help='what the command does, see above; of telemetry: a log')
    one.add_argument('values', nargs='*')
    one.add_argument('--game', action='append', metavar='BUILD=FOLDER')
    one.add_argument('--build', action='append', choices=inv.builds())
    one.add_argument('--prepared', help='the folder of the installed versions, game/prepared by default')
    one.add_argument('--images', help='a folder with BUILD/boot.bin files')
    one.add_argument('--updates', default=str(inv.UPDATES))
    one.add_argument('--cache', help='the folder of what several outputs share, --out by default')
    one.add_argument('--out', default=str(inv.WORK / 'pt-BR'))
    one.add_argument('--language', default=str(LANGUAGE))
    one.add_argument('--mods', default=str(ROOT / 'user' / 'mods'))
    one.add_argument('--workers', type=int, default=inv.MOST_WORKERS)
    one.add_argument('--records', type=int, default=batches.MOST_RECORDS)
    one.add_argument('--words', type=int, default=batches.MOST_WORDS)
    one.add_argument('--tokens', type=int, help='most estimated input tokens of a batch')
    one.add_argument('--last', type=int, help='only the last N sessions')
    one.add_argument('--batch', choices=planner.IDS, help='one of the five batches')
    one.add_argument('--why', help='the reason of a decision or of a change')
    for name in ('category', 'table', 'character', 'event', 'preview', 'redraw', 'texture', 'image'):
        one.add_argument('--' + name)
    for name in ('fresh', 'write', 'replace', 'mark-stale', 'no-journal', 'xbox'):
        one.add_argument('--' + name, action='store_true')
    one.set_defaults(out_anywhere=False)
    return one


def main(argv=None):
    for stream in (sys.stdout, sys.stderr):
        try:
            stream.reconfigure(encoding='utf-8', errors='replace')
        except AttributeError:
            pass
    args = parser().parse_args(argv)
    args.logs = ([args.action] if args.action else []) + args.values if args.command == 'telemetry' else []
    if args.command == 'batch':
        if (args.action or 'plan') not in ('plan', 'next', 'take', 'import'):
            print('ptbr: batch is one of plan, next, take, import', file=sys.stderr)
            return 1
        if args.action == 'take' and len(args.values) != 1 or args.action == 'import' and not args.values:
            print('ptbr: batch %s needs %s' % (args.action, 'one unit' if args.action == 'take' else 'a file'), file=sys.stderr)
            return 1
    try:
        run = Run(args)
        storage.start([run.out, run.cache, run.language] + [(ROOT / text_widths.FILE).parent] * (args.command == 'fits' and args.write))
        for name in {'all': ALL, 'reports': BRIEF}.get(args.command, (args.command,)):
            began = time.perf_counter()
            COMMANDS[name](run)
            run.times[name] = time.perf_counter() - began
            print('note: %s took %.2f s' % (name, run.times[name]))
    except (Failed, cat.CatalogError, GameError, glyphs.GlyphError, fmsb.TableError, ValueError, OSError, LookupError, struct.error) as error:
        text = str(error) if not isinstance(error, (LookupError, struct.error)) else 'a file is damaged: %s: %s' % (type(error).__name__, error)
        for folder, shown in ((str(ROOT), '<repository>'), (str(Path.home()), '<home>')):
            text = text.replace(folder, shown)
        print('FAIL %s' % text)
        if args.command in ('all', 'reports') and 'run' in locals():
            _report_what_is_there(run)
        return 1
    finally:
        storage.stop()
    for problem in run.problems[:SHOWN]:
        print('FAIL %s' % problem)
    print('ptbr: %d checks, %d failed' % (run.checks, len(run.problems)))
    return 1 if run.problems else 0


if __name__ == '__main__':
    sys.exit(main())
