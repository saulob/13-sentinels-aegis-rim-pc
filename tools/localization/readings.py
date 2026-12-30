"""Which texts somebody read whole in Portuguese, with their neighbours, and as what. A reading holds for the
words that were read: another text, for whatever reason, waits for another one."""
import csv
import hashlib
import io
from collections import Counter

import catalog as cat
import markup
import planner

FOLDER = 'readings'  # under context/: <batch>.txt, a line for each text with its id and what was read
READ, MARKS, KEPT, CHANGED, UNREAD, UNEXPLAINED, OPEN = ('read whole', 'only marks and numbers', 'kept as it is, with its reason', 'changed after its reading', 'never read',
                                                         'kept without a reason', 'not translated')
SETTLED = (READ, MARKS, KEPT)
COLUMNS = ('batch', 'id', 'table', 'state', 'language', 'global', 'structure', 'after_the_last_change', 'kept_because', 'needs')


def digest(entry):
    """What was read: the text and what single versions have in its place."""
    texts = [entry.get('text', '')] + ['%s=%s' % one for one in sorted(entry.get('builds', {}).items())]
    return hashlib.sha256('\n'.join(texts).encode('utf-8')).hexdigest()[:10]


def has_words(entry):
    return any(letter.isalpha() for text in [entry.get('text', ''), *entry.get('builds', {}).values()] for letter in markup.visible(text))


def load(folder, chosen=planner.IDS):
    """{id: what was read of it}."""
    held = {}
    for batch in chosen:
        file = folder / FOLDER / (batch + '.txt')
        if file.is_file():
            held.update(line.split() for line in file.read_text(encoding='utf-8').splitlines() if line)
    return held


def save(folder, held, records, known=()):
    """The readings of texts that no version has any more are left out. One of `known`, the ids that have a translation, may
    belong to a version that is not here and stays where it is."""
    away = {name: batch for batch in planner.IDS for name in load(folder, (batch,)) if name not in records and name in known}
    for batch in planner.IDS:
        lines = ['%s %s' % (name, held[name]) for name in sorted(held) if (planner.owner(records[name]) if name in records else away.get(name)) == batch]
        cat.write_bytes(folder / FOLDER / (batch + '.txt'), ''.join(line + '\n' for line in lines).encode('utf-8'))


def standing(name, entry, held, reasons):
    """One of the ways above that a text stands."""
    if entry is None or entry.get('state') not in cat.SHOWN:
        if entry is None or entry.get('state') != 'ignored':
            return OPEN
        return KEPT if reasons.get(name) else UNEXPLAINED
    if not has_words(entry):
        return MARKS
    return UNREAD if name not in held else READ if held[name] == digest(entry) else CHANGED


def table(records, translations, held, reasons):
    """[row of COLUMNS] of every text of the game."""
    rows = []
    for name, record in sorted(records.items()):
        entry = translations.get(record['table'], {}).get(name)
        how = standing(name, entry, held, reasons)
        rows.append({'batch': planner.owner(record), 'id': name, 'table': cat.stem(record['table']), 'state': (entry or {}).get('state', 'pending'),
                     'language': 'yes' if how == READ else 'no', 'global': 'yes' if how == READ else 'no', 'structure': 'yes' if how in (READ, MARKS) else 'no',
                     'after_the_last_change': 'yes' if how == READ else 'no' if how == CHANGED else '', 'kept_because': reasons.get(name, '') if how == KEPT else '',
                     'needs': '' if how in SETTLED else how, 'standing': how})
    return rows


def as_csv(rows):
    out = io.StringIO()
    writer = csv.DictWriter(out, COLUMNS, extrasaction='ignore', lineterminator='\n')
    writer.writeheader()
    writer.writerows(rows)
    return out.getvalue()


def counts(rows):
    """{batch: {how it stands: how many}}."""
    found = {batch: Counter() for batch in planner.IDS}
    for row in rows:
        found[row['batch']][row['standing']] += 1
    return {batch: dict(sorted(held.items())) for batch, held in found.items()}
