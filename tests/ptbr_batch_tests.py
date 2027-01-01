"""A finished batch of the Portuguese (Brazil) translation against the player's own game: every record translated or kept for a
reason and reviewed, no broken value, mark or letter, no English left, terms, lines and widths; the evidence and the answers on
record; every edition's own tables; then each check against a defect. Whether a translation reads well is for people to tell.
Called with one or more of T01 to T05; prints one "STATE ptbr-<batch>: text" line for each, for tools\\test.ps1."""
import atexit
import contextlib
import copy
import io
import json
import re
import shutil
import sys
import tempfile
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools' / 'localization'))
LANGUAGE = ROOT / 'localization' / 'pt-BR'
CONTEXT = LANGUAGE / 'context'
TITLE = '13 Sentinels: Aegis Rim'
ENGLISH = re.compile(r"(?<![\w'-])(the|and|you|with|your|this|that|from|have|will|not|what)(?![\w'-])", re.I)
FORBIDDEN = re.compile(r'(?<![\w-])(Sentinel|Meta-Skill|Meta-Gauge|Thought Cloud|Mystery Files|Mystery Points|Brain Overload|Strike Team|Defense Squad|Remembrance)s?(?![\w-])')
SAME_ROWS = {'PlayStation (original)', 'VSync', 'Monitor', 'OK', 'Trophy Key', '60 FPS (Original)', 'Options (Start)', 'Bronze', 'Status', 'Downloads'}
REVIEWED = ('reviewed', 'validated', 'approved')
CHOICE = '\uff1e'
WIDEST = 1.25  # of the widest line the game shows in the same place
# Speech has cries and names; elsewhere only these words are the same in both languages.
SPOKEN = {'fms/battlesubtitle.fms', 'fms/scripttext.fms'}
SAME_WORDS = set('total flashback shiba miura tamao chihiro morimura clone sekigahara chan juro izumi megumi yakushiji phaser envelope professor douji inner '
                 'lossiter chocolate mainframe manual meta chips normal casual worker hunter moler twintail drillfly terra carrier innerlocitor '
                 'apsos bankara cockpit drum mine fluffy gladiator quad kaiju loop nikuman yakitori sentimental shikishima shintaro '
                 'aiba amiguchi erika fuyusaka gouto heita heizo onishi hijiyama ida inaba iori keitaro kengo ogata kiriko kisaragi kurabe kyuta minami '
                 'miwako sawatari miyuki natsuno nenji okino renya ryoko shinonome takamiya takatoshi takemi wajima tetsuya tomi tsukasa yuki'.split())
# People who speak with the body, the voice or the name of another in some scenes.
ALSO_AS = {'izumi': {'kurabe'}, 'miura': {'bj'}}
# What a widget of the launcher is given without going through a row: names and signs.
WIDGET = re.compile(r'\b(?:ButtonRow|ConfirmRow|FolderRow|AccentButton|Heading|Info|Toggle|Combo|Choice|Paragraph)\(\s*((?:"(?:[^"\\\n]|\\.)*"\s*)+)')
LEFT_IN_ENGLISH = {'FSR 1', 'SMAA'}
# Names a translation may say only where the original does; the exceptions name who a pronoun stands for.
PEOPLE = re.compile(r'\b(426|BJ|Aiba|Amiguchi|Chihiro|Douji|Erika|Fuyusaka|Gouto|Hijiyama|Ida|Inaba|Iori|Izumi|Juro|Keitaro|Kiriko|Kisaragi|Kurabe|Kyuta|Megumi|Minami|Miura|Miwako|Miyuki|Morimura|Natsuno|Nenji|'
                    r'Ogata|Okino|Renya|Ryoko|Sawatari|Sekigahara|Shiba|Shinonome|Takamiya|Takatoshi|Tamao|Tetsuya|Tomi|Tsukasa|Wajima|Yakushiji|Yuki)\b')
NAMED_FOR_A_PRONOUN = {'scripttext-1d75bd08d5-0', 'scripttext-25cf8ac660-0', 'scripttext-27d1b1ab2e-0', 'scripttext-4992db1c89-0', 'scripttext-689f782d44-0', 'scripttext-f7ed1fc58a-0'}


# What T05 ends the translation with: the two archives of the Analysis whole, and the events after the last battle.
WHOLE_TABLES = {'fms/historylist.fms': 699, 'fms/mysterylist.fms': 825}
ENDINGS = {'roundscript/ending00_%s.rsc' % number for number in ('00', '03', '10', '50', '51', '52', '53', '54', '55', '60')}


class Batch:
    def __init__(self, name):
        import catalog
        import markup
        import planner
        import knowledge
        import links
        import ptbr
        import quality
        self.id, self.tool, self.quality, self.links, self.knowledge = 'PTBR-' + name, ptbr, quality, links, knowledge
        run = self.run = ptbr.Run(ptbr.parser().parse_args(['progress']))
        with contextlib.redirect_stdout(io.StringIO()):
            self.records = run.records()
        self.shown, self.markup, self.size = catalog.SHOWN, markup, quality.size
        self.ids = [record['id'] for unit in planner.units(self.records) if unit['batch'] == self.id for record in unit['records']]
        self.entries = {name: entry for table in run.translations().values() for name, entry in table.items()}
        self.kept = held('KEPT.json')['records']
        self.of_batch = {name: planner.owner(record) for name, record in self.records.items()}
        self.planned = next(one for one in held('BATCHES.json')['batches'] if one['id'] == self.id)
        self.drawable, self.widths = run.drawable(), run.widths()
        self.largest = run.largest()
        self.found, self.of_editions = None, None
        self.most_lines = Counter()
        for record in run.game_records().values():
            self.most_lines[record['table']] = max(self.most_lines[record['table']], record['source'].count('\n') + 1)

    def turned_into(self, name):
        """The same game and translations seen as another batch: nothing is read twice."""
        import planner
        other = copy.copy(self)
        other.id = 'PTBR-' + name
        other.ids = [record['id'] for unit in planner.units(self.records) if unit['batch'] == other.id for record in unit['records']]
        other.planned = next(one for one in held('BATCHES.json')['batches'] if one['id'] == other.id)
        return other

    def findings(self):
        if self.found is None:
            self.found = self.quality.findings(self.run.game_records(), self.run.translations(), self.run.knowledge(), self.drawable, self.widths, self.largest, self.run.shapes())
        return self.found

    def editions(self):
        """What every edition that is here shows of the whole translation."""
        if self.of_editions is None:
            self.of_editions = self.links.editions(self.run.scans()[0], self.run.regional()[0], self.run.read_links(), self.entries, self.of_batch, set(self.of_batch.values()), 'english', self.run.drawers())
        return self.of_editions

    def problems(self, name, records=None, entries=None):
        """The codes of what is wrong with one record of the batch."""
        record, entry = (records or self.records)[name], (self.entries if entries is None else entries).get(name)
        if record['table'] == 'port':
            return {'missing'} if record['state'] == 'pending' else set()
        if entry is None or entry['state'] not in self.shown + ('ignored',):
            return {'missing'}
        if entry['state'] == 'ignored':
            return set() if name in self.kept else {'unexplained'}
        source, text = record['source'], entry['text']
        found = {code for one in [text, *entry.get('builds', {}).values()] for level, code, _ in self.markup.check(source, one, self.drawable) if level == self.markup.ERROR}
        if source.strip() and not text.strip():
            found.add('empty')
        if text == source and name not in self.kept and record['table'] not in SPOKEN and set(re.findall(r'[a-z]{4,}', self.markup.visible(source).lower())) - SAME_WORDS:
            found.add('english')
        visible = self.markup.visible(text).replace(TITLE, '')
        if not record['table'].endswith('staffroll.fms'):
            if ENGLISH.search(visible):
                found.add('english')
            if FORBIDDEN.search(visible) and name not in self.kept:
                found.add('term')
        if source.count(CHOICE) != text.count(CHOICE):
            found.add('choices')
        if text.count('\n') + 1 > self.most_lines[record['table']]:
            found.add('lines')
        most = self.largest[record['table'], record['subcategory']][0]
        if most and self.size(text, self.widths)[0] > most * WIDEST:
            found.add('width')
        return found


    def reviewed(self, name, entries=None):
        """Whether somebody read the translation a second time; what is kept or is the port's needs none."""
        return self.records[name]['table'] == 'port' or name in self.kept or (self.entries if entries is None else entries).get(name, {}).get('state') in REVIEWED

    def counts(self, entries=None):
        """Each record of the batch in one state only."""
        entries, count = self.entries if entries is None else entries, Counter()
        for name in self.ids:
            state = self.records[name]['state'] if self.records[name]['table'] == 'port' else entries.get(name, {}).get('state', 'pending')
            count['kept' if state == 'ignored' else 'translated' if state in self.shown else 'undecided'] += 1
        return count

    def rules(self, name, text):
        """The codes the tool finds in a text by itself."""
        record, table = self.records[name], self.records[name]['table']
        found = self.quality.findings({name: record}, {table: {name: {'text': text, 'state': 'translated'}}}, self.run.knowledge(), self.drawable, self.widths, self.largest)
        return {one['code'] for one in found}

    def answers(self, items, basis=None):
        """What is wrong with the answers to the questions of the batch."""
        out = []
        for one in items:
            if one['batch'] != self.id:
                continue
            text = (basis or {}).get(one['id'], self.entries.get(one['id'], {}).get('text', ''))
            if one['state'] != 'settled':
                out.append('%s: an open question: %s' % (one['id'], one['detail']))
            elif len((one.get('answer') or '').split()) < 3:
                out.append('%s: settled without a reason' % one['id'])
            elif one['code'] != self.quality.BY_HAND and one['basis'] != self.knowledge.digest([text, one['code'], one['detail']])[:12]:
                out.append('%s: the answer is about another text' % one['id'])
        return out


def held(name):
    return json.loads((CONTEXT / name).read_text(encoding='utf-8'))


def evidence(batch, people, events):
    """Claims about people and scenes whose evidence is of somebody else or of another scene."""
    out = []
    for one in people:
        for claim in one['speech']:
            for name in claim['evidence']:
                record = batch.records.get(name)
                if record is None or record['speaker']['person'] not in {one['id'], '', None} | ALSO_AS.get(one['id'], set()):
                    out.append('%s does not say %s' % (one['id'], name))
    for event, one in events.items():
        for name in one['evidence']:
            record = batch.records.get(name)
            if record is None or event not in {record['event']} | {use['script'] for use in record['uses']}:
                out.append('%s is not in %s' % (name, event))
    return out


def unfinished(batch, journal, plan):
    """The units of the batch the journal does not have as done, and the scenes of its own nobody wrote down."""
    out = ['%s is not done' % unit for unit in plan if unit not in journal['done']]
    if batch.id == 'PTBR-T01':
        return out
    told = held('STORY.json')['events']
    return out + ['%s: nobody wrote down what happens' % event for event in sorted({batch.records[name]['event'] for name in batch.ids}) if event and event not in told]


def spelled_apart(entries, forms):
    """Translations with a spelling that was given up for one word in every batch."""
    return sorted(name for name, entry in entries.items() if any(form in (entry.get('text') or '').lower() for form in forms))


def undecided_words(record, text):
    """The decisions about words that hold in every narrative batch, against one translation: codes of those it breaks."""
    source, text, found = ' '.join(record['source'].replace('*', '').split()), ' '.join(text.replace('*', '').split()), set()
    low = text.lower()
    doctor, teacher = re.search(r'(Professor|Dr\.) (Chihiro )?Morimura', source), re.search(r'Ms\. Morimura', source)
    if not (doctor and teacher) and (doctor and re.search(r'professora (chihiro )?morimura', low) or teacher and 'Chihiro' not in source and re.search(r'doutora (chihiro )?morimura', low)):
        found.add('doctor or teacher')
    if re.search(r'\bsaltad[oa]s\b|\bsaltar (as? pessoas?|mais de|todos)\b', low):
        found.add('people jumped over')
    if 'inerloss\u00edtor' in low and (record['speaker']['person'] != 'hijiyama' or 'innerlocitor' in source.lower()):
        found.add('Hijiyama\'s word')
    named = {name for name in PEOPLE.findall(re.sub(r'\bJuro que\b', '', text)) if not re.search(r'\b' + name, source)}
    if named and record['id'] not in NAMED_FOR_A_PRONOUN:
        found.add('a name the original does not say')
    return found


def told_twice(records, entries, ids):
    """Long lines of one speaker that two batches share and translate apart: pairs of ids."""
    first, out = {}, []
    for name, record in records.items():
        words = ' '.join(record['source'].split()).lower()
        if len(words.split()) < 7 or record['table'] != 'fms/scripttext.fms' or entries.get(name, {}).get('state') not in REVIEWED:
            continue
        key, text = (words, record['speaker']['person']), ' '.join(entries[name]['text'].split())
        other = first.setdefault(key, (name, text))
        if other[1] != text and (name in ids or other[0] in ids) and record['speaker']['person']:
            out.append((other[0], name))
    return out


def of_the_game(batch, files):
    """The names of the files that hold words of the game's texts, one after another as only a quotation has them."""
    lines = {phrase for record in batch.records.values() if record['table'] not in ('port', 'fms/staffroll.fms') for phrase in batch.tool._phrases(batch.markup.visible(record['source']))}
    return [name for name, text in files.items() if batch.tool._phrases(text) & lines]


_LEFT = {}


def of_no_other_version(batch, language, table):
    """The ids of a table only this language has a text in, which the scans name and leave out: read from the game itself."""
    import catalog
    import fmsb
    import game
    if (language, table) not in _LEFT:
        found = _LEFT[language, table] = set()
        for (key, spoken), scan in batch.run.scans()[0].items():
            if spoken == language and table in scan['left']:
                held_there = game.Game(batch.run.place_of(key)[0], key, language)
                found.update(catalog.ids(table, fmsb.parse(held_there.read(table))))
    return _LEFT[language, table]


def regions(batch, shipped):
    """What the program carries for each language against the installed editions: ids of that language alone, linked as proven."""
    import catalog
    out, (scans, _, _) = [], batch.run.scans()
    links, read = batch.run.regional()[0], batch.run.read_links()
    for language, one in shipped.items():
        known, whole = {}, {}
        for (_, spoken), scan in scans.items():
            if spoken == language:
                for table, entry in scan['tables'].items():
                    known.setdefault(table, set()).update(catalog.ids(table, entry['records']))
        if not known:
            continue
        for table, rows in one['tables'].items():
            plain = table.partition('@')[0]
            if plain not in known:
                known[plain] = of_no_other_version(batch, language, plain)
            whole = read.get(language, {}).get('links', {}).get(table, {}) if '@' in table else {name: english for name, (english, _) in links[language].get(table, {}).items()}
            for name, english in rows.items():
                if name not in known.get(plain, ()):
                    out.append('%s: no text of %s has the id %s' % (table, language, name))
                elif whole.get(name) != english:
                    out.append('%s: %s of %s is linked to another text than the proven one' % (table, name, language))
    return out


def twice_written(entries, name):
    """A file that has the same record two times."""
    folder = Path(tempfile.mkdtemp(prefix='tsr-ptbr-twice-'))
    atexit.register(shutil.rmtree, str(folder), True)
    row = '%s: %s' % (json.dumps(name), json.dumps(entries[name]))
    (folder / 'twice.json').write_text('{%s, %s}' % (row, row), encoding='utf-8')
    return folder / 'twice.json'


def port_rows():
    text = (ROOT / 'launcher' / 'localization' / 'pt_br_ui_text.cpp').read_text(encoding='utf-8')
    body = re.search(r'R"PTBR\((.*?)\)PTBR"', text, re.S).group(1)
    return [line.split('\t') for line in body.splitlines() if '\t' in line]


def unlisted_widgets(rows):
    """Texts the pages give to a widget that no row translates."""
    plain = {re.sub(r'\\(.)', lambda m: {'n': '\n', 's': ' ', 't': '\t'}.get(m.group(1), m.group(1)), english) for english, _ in rows}
    return sorted(text for path in sorted((ROOT / 'launcher').glob('*.cpp')) for text in unlisted_widgets_of(path.read_text(encoding='utf-8'), rows, plain))


def unlisted_widgets_of(source, rows, plain=None):
    plain, found = plain or {english for english, _ in rows}, set()
    for match in WIDGET.finditer(source):
        text = ''.join(re.findall(r'"((?:[^"\\\n]|\\.)*)"', match.group(1))).replace('\\"', '"').replace('\\n', '\n')
        if re.search('[A-Za-z]{2}', text) and text not in plain and text not in LEFT_IN_ENGLISH and not re.fullmatch(r'[a-z0-9_.%#]+', text):
            found.add(text)
    return found


def main():
    sys.stdout.reconfigure(encoding='utf-8', errors='replace')
    chosen = sys.argv[1:]
    if not chosen or len(set(chosen)) != len(chosen) or not set(chosen) <= {'T01', 'T02', 'T03', 'T04', 'T05'}:
        print('one or more of T01, T02, T03, T04 and T05')
        return 2
    import ptbr
    try:
        batch = Batch(chosen[0])
    except ptbr.Failed as error:
        for name in chosen:
            print('SKIPPED ptbr-%s: %s' % (name.lower(), error))
        return 0
    return max([look_into(batch, chosen[0])] + [look_into(batch.turned_into(name), name) for name in chosen[1:]])


def look_into(batch, chosen):
    part, first, last = 'ptbr-' + chosen.lower(), chosen == 'T01', chosen == 'T05'
    import catalog
    checks, failures = 0, []

    def want(passed, what):
        nonlocal checks
        checks += 1
        if not passed:
            failures.append(what)

    planned = batch.planned['records']
    want(len(batch.ids) == planned == len(set(batch.ids)), 'the batch has %d records, its plan %d' % (len(batch.ids), planned))
    for name in batch.ids:
        found = batch.problems(name)
        want(not found, '%s: %s' % (name, ', '.join(sorted(found))))
        want(batch.reviewed(name), '%s: nobody reviewed it' % name)

    import planner
    units, journal = [unit['id'] for unit in planner.units(batch.records) if unit['batch'] == batch.id], held('PROGRESS.json')
    want(len(units) == batch.planned['units'], 'the batch has %d units, its plan %d' % (len(units), batch.planned['units']))
    for wrong in unfinished(batch, journal, units) or ['']:
        want(not wrong, wrong)
    given_up = ('inner-lossiter', 'inner lossiter', 'uma \u00eddolo')
    want(not spelled_apart(batch.entries, given_up), 'one word is written in two ways: %s' % spelled_apart(batch.entries, given_up))

    count = batch.counts()
    want(sum(count.values()) == planned and not count['undecided'] and count['translated'] == batch.planned['translated'], 'the states do not add up: %s, planned %d' % (dict(count), planned))
    for language in ('japanese', 'schinese', 'tchinese'):
        want((LANGUAGE / 'sources' / ('sources-%s.json' % language)).is_file(), 'the links of ' + language)

    review = held('REVIEW.json')['items']
    for wrong in batch.answers(review) or ['']:
        want(not wrong, wrong)
    broken = [one for one in batch.findings()
              if batch.of_batch.get(one['id'], batch.id) == batch.id]
    known = {(one['id'], one['code'], one['detail']) for one in review if one['state'] == 'settled'}
    for one in broken:
        want(one['level'] == batch.quality.ALERT and (one['id'], one['code'], one['detail']) in known, '%s: %s, and no answer to it' % (one['id'], one['detail']))
    people, events = held('CHARACTERS.json')['characters'], held('STORY.json')['events']
    for wrong in evidence(batch, people, events) or ['']:
        want(not wrong, wrong)

    if not first:
        for name in batch.ids:
            if name in batch.entries:
                broken_rules = undecided_words(batch.records[name], batch.entries[name]['text'])
                want(not broken_rules, '%s: %s' % (name, ', '.join(sorted(broken_rules))))
        apart = told_twice(batch.records, batch.entries, set(batch.ids))
        want(not apart, 'one line of one person in two ways: %s' % apart[:5])

    if last:
        quoted = of_the_game(batch, {file.relative_to(LANGUAGE).as_posix(): file.read_text(encoding='utf-8')
                                     for folder in ('context', 'history') for file in sorted((LANGUAGE / folder).rglob('*.*')) if '.last' not in file.parts})
        want(not quoted, 'lines of the game in the project\'s own files: %s' % quoted)
        line = next(record['source'] for record in batch.records.values() if record['table'] == 'fms/scripttext.fms' and len(batch.markup.visible(record['source']).split()) > 9)
        want(of_the_game(batch, {'an answer': 'dizem o mesmo: "%s"' % line}) == ['an answer'], 'counterproof not seen: a line of the game in an answer')
        tables = Counter(batch.records[name]['table'] for name in batch.ids)
        want({table: tables[table] for table in WHOLE_TABLES} == WHOLE_TABLES, 'the archives of the Analysis are not whole: %s' % dict(tables))
        told = {batch.records[name]['event'] for name in batch.ids if batch.records[name]['table'] == 'fms/scripttext.fms'}
        want(told == ENDINGS, 'the events of the ending: %s' % sorted(told ^ ENDINGS))
        waiting = [name for name, record in batch.records.items() if record['table'] != 'port' and batch.entries.get(name, {}).get('state') not in REVIEWED + ('ignored',)]
        want(not waiting, '%d texts of the game are still without a reviewed translation: %s' % (len(waiting), waiting[:5]))

    # Every edition that is here shows the batch whole.
    done = set(batch.of_batch.values())
    editions, refused = batch.editions()
    want(not refused, 'texts the port refuses: %s' % refused[:5])
    for row in editions:
        what = '%s in %s: ' % (row['build'], row['language'])
        want(row['texts'] == sum(row[state] for state in batch.links.STATES), what + 'the texts do not add up')
        want(not row[batch.links.UNLINKED], what + '%d texts nobody linked' % row[batch.links.UNLINKED])
        if row['batch'] == batch.id:
            want(not row[batch.links.PENDING] and not row[batch.links.REJECTED] and row[batch.links.APPLIED] > min(3000, planned * .7), what + 'the batch is not whole: %s' % row)
    absent = sorted(batch.run.scans()[1])
    want(len({row['build'] for row in editions}) + len(absent) == 9, 'nine versions, here or told absent')
    shipped = {language: json.loads((LANGUAGE / 'sources' / ('sources-%s.json' % language)).read_text(encoding='utf-8')) for language in ('japanese', 'schinese', 'tchinese')}
    for wrong in regions(batch, shipped)[:20] or ['']:
        want(not wrong, wrong)

    rows = port_rows()
    want(len(rows) >= 900, 'the port has %d rows' % len(rows))
    for text in unlisted_widgets(rows) or ['']:
        want(not text, 'a widget shows %r, which no row translates' % text)
    want('Quit it' in unlisted_widgets_of('ui.ButtonRow("Quit it", x)', rows), 'counterproof not seen: a widget in English')
    for english, portuguese in rows if first else ():
        want(portuguese and batch.markup.formats(english) == batch.markup.formats(portuguese), 'row %r: other values' % english)
        want(english != portuguese or english in SAME_ROWS, 'row %r is left in English' % english)

    # Each check against the defect it is there for, one record at a time.
    def translated(test):
        return next((name for name in batch.ids if batch.records[name]['table'] != 'port' and batch.entries.get(name, {}).get('state') in batch.shown
                     and test(batch.records[name]['source'], batch.entries[name]['text'])), None)

    def seen(what, code, name, change):
        entries = {name: copy.deepcopy(batch.entries[name])}
        change(entries, entries[name])
        want(code in batch.problems(name, entries=entries), 'counterproof not seen: %s (%s)' % (what, name))

    def text_of(make):
        return lambda entries, entry: entry.update(text=make(entry['text']))

    plain = translated(lambda source, text: len(source.split()) > 4 and not re.search(r'[@%#\n]', source))
    source = batch.records[plain]['source']
    seen('an empty translation', 'empty', plain, text_of(lambda text: ''))
    if first:
        seen('English left', 'english', plain, text_of(lambda text: source))
    seen('English words left', 'english', plain, text_of(lambda text: text + ' the end'))
    seen('a term in English', 'term', plain, text_of(lambda text: text + ' Sentinel'))
    seen('a letter no font has', 'glyph', plain, text_of(lambda text: text + ' \u65e5'))
    seen('a control character', 'control', plain, text_of(lambda text: text + '\t'))
    seen('a line too many', 'lines', plain, text_of(lambda text: text + '\nx' * batch.most_lines[batch.records[plain]['table']]))
    widest = batch.largest[batch.records[plain]['table'], batch.records[plain]['subcategory']][0]
    seen('a line too wide', 'width', plain, text_of(lambda text: ' '.join([text] * int(widest * WIDEST / max(1, batch.size(text, batch.widths)[0]) + 2))))
    seen('a record gone', 'missing', plain, lambda entries, entry: entries.clear())
    seen('kept without a reason', 'unexplained', plain, lambda entries, entry: entry.update(state='ignored'))
    seen('a text not to be shown', 'missing', plain, lambda entries, entry: entry.update(state='rejected'))
    for what, mark, code in (('a value left out', r'%[0-9]*d', 'formats'), ('a colour left out', r'@c\([^)]*\)', 'markup'), ('a number left out', r'##\([A-Za-z0-9_]+\)', 'markup')):
        name = translated(lambda source, text: re.search(mark, source) and re.search(mark, text))
        if name is None:
            want(not first, 'no text has %s' % what)
            continue
        entries = {name: dict(batch.entries[name], text=re.sub(mark, '', batch.entries[name]['text'], count=1))}
        want(batch.problems(name, entries=entries), 'counterproof not seen: %s (%s)' % (what, name))
    menu = translated(lambda source, text: source.count(CHOICE) > 1)
    if menu:
        seen('a choice left out', 'choices', menu, text_of(lambda text: text.rsplit(CHOICE, 1)[0]))
    seen('a record of the batch without its translation, marked as begun', 'missing', plain, lambda entries, entry: entry.update(state='pending'))
    want(not batch.reviewed(plain, {plain: dict(batch.entries[plain], state='translated')}), 'counterproof not seen: a first translation counted as reviewed')
    want(unfinished(batch, {'done': units[1:]}, units), 'counterproof not seen: a unit nobody finished')
    for what, code, source, text, person in (
            ('the scientist called a teacher', 'doctor or teacher', 'Professor Morimura.', 'Professora Morimura.', 'gouto'),
            ('the teacher called a scientist', 'doctor or teacher', 'Ms. Morimura is here.', 'A doutora Morimura chegou.', 'gouto'),
            ('people who are jumped over', 'people jumped over', 'You will be shifted.', 'Voc\u00eas ser\u00e3o saltados.', 'morimura'),
            ('a word of Hijiyama said by another', 'Hijiyama\'s word', 'That inner-lossiter.', 'Aquele inerloss\u00edtor.', 'okino'),
            ('an identity told too early', 'a name the original does not say', 'She is not here.', 'O Okino n\u00e3o est\u00e1 aqui.', 'hijiyama')):
        want(code in undecided_words({'id': 'x', 'source': source, 'speaker': {'person': person}}, text), 'counterproof not seen: ' + what)
    line = {'table': 'fms/scripttext.fms', 'source': 'We will carry two of them home today.', 'speaker': {'person': 'gouto'}}
    want(told_twice({'a': line, 'b': line}, {'a': {'text': 'Vamos levar dois.', 'state': 'reviewed'}, 'b': {'text': 'A gente leva dois.', 'state': 'reviewed'}}, {'b'}), 'counterproof not seen: one line in two ways')
    want(spelled_apart({'x': {'text': 'O Inner-lossiter falhou.'}}, given_up), 'counterproof not seen: a word written in two ways')
    if first:
        port = next(name for name in batch.ids if batch.records[name]['table'] == 'port' and batch.records[name]['state'] in batch.shown)
        want('missing' in batch.problems(port, records={port: dict(batch.records[port], state='pending')}), 'counterproof not seen: a text of the port without a row')

    # The checks of whole files, each against a change of its own.
    def unseen(what, found):
        want(found, 'counterproof not seen: ' + what)

    later = next((name for name, owner in batch.of_batch.items() if owner > batch.id and batch.records[name]['table'] != 'port'), None)
    unseen("a text of a later batch in this one's count", later is None or later not in batch.ids)
    others = {name: entry for name, entry in batch.entries.items() if name != plain}
    unseen("another batch's text counted for a missing one", batch.counts(others)['undecided'] == 1)
    ending = translated(lambda source, text: len(source.split()) > 6 and source.endswith('.') and text.endswith('.') and '@' not in source and '\n' not in text)
    unseen('the last word cut', 'cut' in batch.rules(ending, batch.entries[ending]['text'].rsplit(' ', 1)[0]))
    unseen('a translation of a text that is gone', any(one['code'] == 'orphan' for one in batch.quality.findings(
        {}, {batch.records[plain]['table']: {plain: batch.entries[plain]}}, batch.run.knowledge())))
    term = next(one for one in batch.run.knowledge().terms if one['state'] == 'approved' and one['translation'] != one['source'])
    made = dict(batch.records[plain], source=term['source'])
    unseen('a term translated otherwise', any(one['code'] in ('term', 'name') for one in batch.quality.findings(
        {plain: made}, {made['table']: {plain: {'text': 'Palavra', 'state': 'translated'}}}, batch.run.knowledge())))
    unseen('an id of another text', catalog.ids(made['table'], [source])[0].rsplit('-', 1)[0] != catalog.ids(made['table'], [source + ' '])[0].rsplit('-', 1)[0])
    settled = next(one for one in review if one['batch'] == batch.id and one['state'] == 'settled' and one['code'] != batch.quality.BY_HAND)
    unseen('a question settled without a reason', batch.answers([dict(settled, answer='')]))
    unseen('a question left open', batch.answers([dict(settled, state='open')]))
    unseen('an answer about another text', batch.answers([settled], {settled['id']: 'outro texto'}))
    speaker = next(one for one in people if one['speech'] and one['id'] == 'yakushiji')
    unseen('words of another person', evidence(batch, [dict(speaker, id='sekigahara')], {}))
    event, story = next(iter(events.items()))
    unseen('words of another scene', evidence(batch, [], {'roundscript/none.rsc': story}))
    try:
        catalog.read_json(twice_written(batch.entries, plain))
        unseen('a record written twice', False)
    except catalog.CatalogError:
        unseen('a record written twice', True)
    clouds = 'fms/cloudthink.fms'
    if any(language == 'japanese' for _, language in batch.run.scans()[0]):
        unseen('a cloud no Japanese version has', len(regions(batch, {'japanese': {'tables': {clouds: {'cloudthink-0000000000-0': 'cloudfixname-0000000000-0'}}}})) == 1)
        (one, english), (two, other) = [pair for pair in shipped['japanese']['tables'][clouds].items()][:2]
        unseen('the names of two clouds exchanged', len(regions(batch, {'japanese': {'tables': {clouds: {one: other, two: english}}}})) == 2)
    if any(language == 'schinese' for _, language in batch.run.scans()[0]):
        unseen('traditional Chinese in the place of simplified', regions(batch, {'schinese': shipped['tchinese']}))
        table = 'fms/scripttext.fms'
        (one, english), (two, other) = [pair for pair in shipped['schinese']['tables'][table].items()][:2]
        unseen('two links exchanged', len(regions(batch, {'schinese': {'tables': {table: {one: other, two: english}}}})) == 2)
        lost = {language: {name: dict(tables) for name, tables in held_links.items()} for language, held_links in batch.run.regional()[0].items()}
        name = next(name for name, (target, _) in lost['schinese'][table].items() if batch.of_batch.get(target) == batch.id)
        del lost['schinese'][table][name]
        rows_now = batch.links.editions(batch.run.scans()[0], lost, batch.run.read_links(), batch.entries, batch.of_batch, done, 'english', {})[0]
        unseen('a text without its link', any(row[batch.links.UNLINKED] for row in rows_now))

    for failure in failures[:40]:
        print('  [%s] %s' % (part, failure))
    if failures:
        print('FAIL %s: %d checks, %d failed' % (part, checks, len(failures)))
        return 1
    for what in absent:
        print('skipped: %s: %s is not here' % (part, what))
    print('PASS %s: %d checks; %d translated, %d kept as they are' % (part, checks, count['translated'], count['kept']))
    return 0


if __name__ == '__main__':
    sys.exit(main())
