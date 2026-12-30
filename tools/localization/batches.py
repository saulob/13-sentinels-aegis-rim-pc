"""The small units a batch is worked in: every record in one fixed order, conversations whole, each unit within its limits,
and the sheet a unit is translated on. planner.py says which batch owns a text."""
import json
import math
from collections import Counter
from pathlib import Path

import catalog as cat
import context
import markup

ORDER = {name: index for index, name in enumerate((context.SYSTEM, context.PORT, context.REMEMBRANCE, context.DESTRUCTION, context.ANALYSIS, context.UNKNOWN))}
MOST_RECORDS, MOST_WORDS, AROUND = 150, 2500, 6
# Estimates only: a tokenizer is not part of these tools.
CHARACTERS_A_TOKEN, PORTUGUESE_GROWTH, TOKENS_A_RECORD = 4.0, 1.25, 12
ESTIMATE = '%g characters a token, %g times the length in Portuguese; not measured' % (CHARACTERS_A_TOKEN, PORTUGUESE_GROWTH)
USUAL = {'state': 'pending', 'kind': 'dialogue', 'confidence': 'proven', 'manner': 'speech', 'lines': 1}  # a sheet leaves these out
DONE = tuple(state for state in cat.STATES if state not in cat.OPEN + ('blocked',))


def tokens(records):
    """(estimated input tokens, estimated output tokens)."""
    size = sum(len(record['source']) for record in records)
    return (math.ceil(size / CHARACTERS_A_TOKEN) + TOKENS_A_RECORD * len(records),
            math.ceil(size * PORTUGUESE_GROWTH / CHARACTERS_A_TOKEN) + TOKENS_A_RECORD * len(records))


def _place(record):
    use = record['uses'][0] if record['uses'] else None
    number = record['places'][0][1] if record['places'] else 0
    return (use['script'], use['function'], use['order'], number) if use else (record['event'], '', number, number)


def _scene(record):
    script, function, _, _ = _place(record)
    return record['category'], record['table'], script, function


def ordered(records):
    return sorted(records.values(), key=lambda r: (ORDER.get(r['category'], 9), r['table'], _place(r), r['id']))


def _conversations(records):
    groups = []
    for record in ordered(records):
        if not groups or _scene(groups[-1][-1]) != _scene(record):
            groups.append([])
        groups[-1].append(record)
    return groups


def chosen(records, category=None, table=None, character=None, event=None):
    def wanted(record):
        return ((not category or record['category'] == category.upper()) and (not table or cat.stem(record['table']) == cat.stem(table)) and
                (not character or character.lower() in (record['character'].lower(), record['actor'].lower())) and (not event or event.lower() in record['event'].lower()))
    return {name: record for name, record in records.items() if wanted(record)}


def plan(records, most_records=MOST_RECORDS, most_words=MOST_WORDS, most_tokens=None):
    """[batch]; a conversation is only split when it is larger than a whole batch."""
    if most_records < 1 or most_words < 1 or (most_tokens is not None and most_tokens < 1):
        raise ValueError('a batch needs room for at least one text')
    batches, current = [], []

    def full(held):
        return len(held) > most_records or sum(r['words'] for r in held) > most_words or (most_tokens and tokens(held)[0] > most_tokens)

    def close():
        if current:
            batches.append(list(current))
            current.clear()
    for group in _conversations(records):
        if current and (current[0]['category'], current[0]['table']) != (group[0]['category'], group[0]['table']):
            close()
        if full(current + group):
            close()
        for record in group:
            if current and full(current + [record]):
                close()
            current.append(record)
    close()
    out, numbers = [], Counter()
    for held in batches:
        name = '%s-%s' % (held[0]['category'].lower(), cat.stem(held[0]['table']))
        numbers[name] += 1
        out.append({'id': '%s-%04d' % (name, numbers[name]), 'records': held})
    return out


def _terms(glossary, records):
    texts = ' \n'.join(record['source'].lower() for record in records)
    return [term for term in glossary if term['source'].lower() in texts]


def manifest(unit, glossary):
    held = unit['records']
    states, size = Counter(record['state'] for record in held), tokens(held)
    pending = sum(record['state'] in cat.OPEN for record in held)
    return {'id': unit['id'], 'batch': unit['batch'], 'section': unit['section'], 'files': sorted({record['table'] for record in held}),
            'events': sorted({record['event'] for record in held} - {''}), 'characters': sorted({record['character'] for record in held} - {'', 'unknown'}),
            'records': len(held), 'words': sum(record['words'] for record in held), 'estimated_input_tokens': size[0], 'estimated_output_tokens': size[1],
            'glossary': [term['source'] for term in _terms(glossary, held)], 'states': dict(states), 'pending': pending, 'blocked': states['blocked'],
            'state': 'started' if 0 < pending < len(held) else 'pending' if pending else 'blocked' if states['blocked'] else 'done'}


def overview(units, glossary):
    made = [manifest(unit, glossary) for unit in units]
    return {'format': 2, 'units': made, 'next': next((one['id'] for one in made if one['pending']), None), 'total': len(made),
            'done': sum(one['state'] == 'done' for one in made), 'token_estimate': ESTIMATE}


def _line(record):
    return {'character': record['character'], 'source': record['source']}


def _scenes(unit, records):
    """[{what a scene is, and the texts just outside of the unit}] of a unit, and the number of each text's scene."""
    line = ordered({name: r for name, r in records.items() if r['table'] == unit['records'][0]['table']})
    where, inside, scenes, number = {record['id']: index for index, record in enumerate(line)}, {r['id'] for r in unit['records']}, {}, {}
    for record in unit['records']:
        key = _scene(record)
        if key not in scenes:
            scenes[key] = {'event': record['event'], 'function': key[3], 'year': record['year'], 'stage': record['stage'], 'before': [], 'after': []}
            at = where[record['id']]
            scenes[key]['before'] = [_line(r) for r in line[max(0, at - AROUND):at] if _scene(r) == key and r['id'] not in inside]
        number[record['id']] = list(scenes).index(key)
        at = where[record['id']]
        scenes[key]['after'] = [_line(r) for r in line[at + 1:at + 1 + AROUND] if _scene(r) == key and r['id'] not in inside]
    return list(scenes.values()), number


def sheet(unit, records, translations, glossary, largest):
    """What a unit is translated on: its texts in the game's order, by scene, and only the lines around them that it lacks."""
    scenes, number = _scenes(unit, records)
    entries = []
    for record in unit['records']:
        held = translations.get(record['table'], {}).get(record['id'], {})
        entry = {'id': record['id'], 'scene': number[record['id']], 'source': record['source'], 'translation': held.get('text', ''), 'state': held.get('state', 'pending'),
                 'kind': record['subcategory'], 'character': record['character'], 'confidence': record['speaker']['confidence'] if record['character'] else '',
                 'manner': record['speaker']['manner'], 'keep': record['formats'] + record['markup'], 'lines': record['lines']}
        entries.append({key: value for key, value in entry.items() if key in ('source', 'translation') or value not in ('', []) and value != USUAL.get(key)})
    return {'format': 1, 'batch': unit['batch'], 'unit': unit['id'], 'left_out_when': USUAL, 'glossary': _terms(glossary, unit['records']),
            'largest': {'%s, %s' % (cat.stem(table), kind): largest[table, kind] for table, kind in sorted({(r['table'], r['subcategory']) for r in unit['records']}) if (table, kind) in largest}, 'scenes': scenes, 'entries': entries}


def write_plan(folder, units, glossary):
    """manifest.json alone; a sheet is written when its unit is taken."""
    total = overview(units, glossary)
    cat.write_json(Path(folder) / 'manifest.json', total, durable=False)
    return total


def read_sheet(path):
    held = cat.read_json(path)
    if not isinstance(held, dict) or held.get('format') != 1 or not isinstance(held.get('entries'), list):
        raise cat.CatalogError('%s is not a sheet of a unit' % Path(path).name)
    return held


def longer(text, share):
    """The text made longer by a share of its length, for layout tests; its markup and values stay."""
    size, letters = math.ceil(len(markup.visible(text)) * share), 'a\u00e7\u00e3o '
    return text + (letters * (size // len(letters) + 1))[:size]


def as_json(value):
    return json.dumps(value, ensure_ascii=False, indent=1)
