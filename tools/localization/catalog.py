"""Catalogs of texts, as UTF-8 JSON.

A work catalog (never in the repository) holds the game's texts next to their translation, one file per table. A language
folder (localization/<tag>) holds the translations alone. Both name a text by an id made from the text itself, so neither
the order of the entries nor records an update moves or inserts matter: <table>-<10 hex digits of its SHA-256>-<which of the
equal texts of the table>.
"""
import hashlib
import json
import re
from collections import Counter
from pathlib import Path

import markup
import storage

FORMAT = 1
STATES = ('pending', 'translated', 'needs_review', 'reviewed', 'validated', 'approved', 'stale', 'rejected', 'blocked', 'ignored', 'unsupported')
# The ones the game shows; launcher/localization/text_corpus.cpp has both lists.
SHOWN = ('translated', 'needs_review', 'reviewed', 'validated', 'approved')
REVIEWED, CHECKED = ('reviewed', 'validated', 'approved'), ('validated', 'approved')
OPEN = ('pending', 'needs_review', 'stale', 'rejected')  # there is work to do; a blocked text waits for somebody's answer
# As launcher/mods/mod_manifest.cpp has them.
MOST_NAME = 60  # characters
MOD_ID = re.compile(r'[a-z0-9](?:[a-z0-9-]{0,62}[a-z0-9])?\Z')
DEVICES = {'con', 'prn', 'aux', 'nul'} | {name + digit for name in ('com', 'lpt') for digit in '0123456789'}
# What each table holds, for the translator and the report.
KINDS = {
    'scripttext': 'story: dialogue, choices, names of things and places',
    'branch': 'story flow and goals', 'historylist': 'Event Archive', 'mysterylist': 'Mystery Files',
    'cloudfixname': 'Thought Cloud words', 'charaname': 'character names', 'stagename': 'place names',
    'battlesubtitle': 'spoken lines in battle', 'battlebonuslabel': 'battle results', 'battlebonusname': 'battle results',
    'battleranklabel': 'battle results', 'battlewaveplanexplain': 'battle briefing', 'unitinfotext': 'Sentinels',
    'weaponname': 'weapons', 'weaponhelp': 'weapons', 'metaskillname': 'Meta-System', 'metaskillhelp': 'Meta-System',
    'sysmsg': 'menus and system messages', 'tips': 'tutorials', 'dbtrophylist': 'trophies',
    'transcloud': 'trophies', 'staffroll': 'credits',
}


class CatalogError(ValueError):
    pass


def stem(table):
    return table.rsplit('/', 1)[-1].rsplit('.', 1)[0]


def ids(table, records):
    """The id of each record."""
    seen, name, out = Counter(), stem(table), []
    for text in records:
        digest = hashlib.sha256(text.encode('utf-8')).hexdigest()[:10]
        out.append('%s-%s-%d' % (name, digest, seen[digest]))
        seen[digest] += 1
    return out


def _unique(pairs):
    out = {}
    for key, value in pairs:
        if key in out:
            raise CatalogError('"%s" appears twice' % key)
        out[key] = value
    return out


def read_json(path):
    try:
        return json.loads(Path(path).read_bytes().decode('utf-8-sig'), object_pairs_hook=_unique)
    except UnicodeDecodeError as error:
        raise CatalogError('%s is not UTF-8' % Path(path).name) from error
    except ValueError as error:
        raise CatalogError('%s: %s' % (Path(path).name, error)) from error


def as_bytes(value):
    """JSON with a table's records one to a line, without the spaces that were a fifth of the files."""
    def text(held, level):
        inside = isinstance(held, dict) or isinstance(held, list) and any(isinstance(one, (dict, list)) for one in held)
        if level == 2 or not held or not inside:
            return json.dumps(held, ensure_ascii=False, separators=(',', ':'))
        named = isinstance(held, dict)
        lines = ['%s%s%s' % (' ' * (level + 1), json.dumps(one, ensure_ascii=False) + ': ' if named else '', text(held[one] if named else one, level + 1)) for one in held]
        return '%s\n%s\n%s%s' % ('{' if named else '[', ',\n'.join(lines), ' ' * level, '}' if named else ']')
    return (text(value, 0) + '\n').encode('utf-8')


def write_json(path, value, durable=True):
    write_bytes(path, as_bytes(value), durable)


def write_bytes(path, data, durable=True):
    """Not `durable` for what the tools can make again."""
    storage.write(path, data, durable)


def _header(value, path, what):
    if not isinstance(value, dict) or value.get('format') != FORMAT:
        raise CatalogError('%s is not a %s of format %d' % (Path(path).name, what, FORMAT))
    return value


# ------------------------------------------------------------------ work catalogs

def make(table, records, translations, game, language):
    names = ids(table, records)
    places = {}
    for name, text in zip(names, records):
        places.setdefault(text, []).append(name)
    entries = []
    for index, (name, text) in enumerate(zip(names, records)):
        if not text:
            continue
        entry = {'id': name, 'record': index, 'source': text, 'translation': '', 'state': ''}
        if name in translations:
            entry.update(translation=translations[name]['text'], state=translations[name]['state'])
        before = next((names[i] for i in range(index - 1, -1, -1) if records[i]), None)
        after = next((names[i] for i in range(index + 1, len(records)) if records[i]), None)
        entry['context'] = {key: value for key, value in (('before', before), ('after', after)) if value}
        same = [other for other in places[text] if other != name]
        if same:
            entry['context']['same_text'] = same
        keep = markup.formats(text) + markup.markup(text)
        if keep:
            entry['keep'] = keep
        entries.append(entry)
    return {'format': FORMAT, 'table': table, 'kind': KINDS.get(stem(table), 'unknown'), 'game': game, 'language': language, 'entries': entries}


def read_work(folder):
    """{table: {id: entry}} of a work folder."""
    found = {}
    for path in sorted((Path(folder) / 'catalog').glob('*.json')):
        catalog = _header(read_json(path), path, 'work catalog')
        entries = {}
        for entry in catalog['entries']:
            if entry['id'] in entries:
                raise CatalogError('%s: %s appears twice' % (path.name, entry['id']))
            entries[entry['id']] = entry
        found[catalog['table']] = entries
    if not found:
        raise CatalogError('%s has no catalogs: run extract first' % folder)
    return found


# ---------------------------------------------------------------- language folders

def is_mod_id(text):
    return isinstance(text, str) and bool(MOD_ID.match(text)) and text not in DEVICES


def read_language(folder):
    folder = Path(folder)
    settings = _header(read_json(folder / 'language.json'), folder / 'language.json', 'language')
    mod = settings.get('mod') if isinstance(settings.get('mod'), dict) else {}
    texts = [settings.get(key) for key in ('language', 'language_name', 'replaces_language')] + [mod.get(key) for key in ('name', 'version', 'author')]
    if not all(isinstance(text, str) and 0 < len(text) <= MOST_NAME for text in texts) or not isinstance(mod.get('description'), str):
        raise CatalogError('language.json: language, language_name, replaces_language and the mod\'s name, version and author are texts of '
                           'up to %d characters, and the mod has a description' % MOST_NAME)
    if not is_mod_id(mod.get('id')):
        raise CatalogError('language.json: the mod\'s id has 1 to 64 of a-z, 0-9 and "-", starts and ends with a letter or a digit, and is no '
                           'name Windows keeps for a device')
    glossary = next((path for path in (folder / 'context' / 'GLOSSARY.json', folder / 'glossary.json') if path.is_file()), None)
    terms = _header(read_json(glossary), glossary, 'glossary')['terms'] if glossary else []
    settings['glossary'] = [term for term in terms if term.get('translation') and term.get('state', 'approved') in ('approved', 'proposed')]
    return settings


def read_translations(folder):
    """{table: {id: {text, state}}} of a language folder."""
    found = {}
    for path in sorted((Path(folder) / 'texts').glob('*.json')):
        catalog = _header(read_json(path), path, 'translation')
        for name, entry in catalog['entries'].items():
            if not isinstance(entry, dict) or not isinstance(entry.get('text'), str) or entry.get('state') not in STATES:
                raise CatalogError('%s: %s is not a translation' % (path.name, name))
        found[catalog['table']] = catalog['entries']
    return found


def write_translations(folder, table, entries):
    path = Path(folder) / 'texts' / (stem(table) + '.json')
    if entries:
        write_json(path, {'format': FORMAT, 'table': table, 'entries': {name: entries[name] for name in sorted(entries)}})
    elif path.is_file():
        path.unlink()
