"""Every text of every installed version of the game, found again the same way each time: a scan of each version and language,
kept until one of its archives or a tool changes, and the inventory they make together. The game's texts stay in the
work folder (cache/localization), which Git ignores."""
import concurrent.futures
import csv
import gzip
import hashlib
import io
import json
import os
import re
import struct
import sys
import time
import zlib
from collections import Counter, defaultdict
from pathlib import Path

import catalog as cat
import context
import fmsb
import formats
import links as lk
import markup
import people
import port_texts
import storage
from game import Game, GameError, IDEOGRAPHIC, Pack, ROOT, archives_of, build_of, identity_of, sha256
from game_profiles import PROFILES

HERE = Path(__file__).resolve().parent
WORK = ROOT / 'cache' / 'localization'
UPDATES = WORK / 'updates'
PREPARED = ROOT / 'game' / 'prepared'
REFERENCE = 'english'
REGIONS = {'CUSA19610': 'USA', 'CUSA19620': 'Europe', 'CUSA10602': 'Japan', 'CUSA18093': 'Asia'}
NATIVE = {'CUSA19610': ('english',), 'CUSA19620': ('english',), 'CUSA10602': ('japanese',), 'CUSA18093': ('tchinese', 'schinese')}
WORD = re.compile(r"[^\W\d_]+(?:['\u2019-][^\W\d_]+)*")
SENTINEL = 'S\u00e3o Paulo: A\u00c7\u00c3O, prote\u00e7\u00e3o e destrui\u00e7\u00e3o. '
TOOLS = ('fmsb.py', 'rsc.py', 'context.py', 'inventory.py', 'game.py', 'markup.py', 'catalog.py', 'people.py', 'formats.py')
MOST_WORKERS = 4


def builds():
    return ['%s-%s' % (title, version) for title, held in PROFILES.items() for version in held['versions']]


def place_of(key, given=None, updates=None, prepared=None):
    """The folders of a version's archives, or why it is not here."""
    if given and key in given:
        return [Path(given[key])], ''
    title, _, version = key.partition('-')
    prepared = Path(prepared or PREPARED)
    own = prepared / build_of(key)['folder']
    wanted = [name for name in [build_of(key)['regional_archive']] + list(build_of(key)['extra_files']) if name.endswith('.CPK')]
    if all((own / name).is_file() for name in wanted):
        return [own], ''
    base = next(iter(PROFILES[title]['versions']))
    folders = [prepared / build_of(title + '-' + base)['folder'], Path(updates or UPDATES) / key]
    missing = [name for name in wanted if not any((folder / name).is_file() or Pack.is_here(folder / name) for folder in folders)]
    return (folders, '') if not missing else ([], 'without ' + ', '.join(missing))


def _tools_identity():
    digest = hashlib.sha256()
    for name in TOOLS:
        digest.update((HERE / name).read_bytes())
    return digest.hexdigest()[:16]


def identity(key, language, folders):
    """Changes with the archives of a version and with these tools."""
    parts = [key, language, _tools_identity()]
    parts += [identity_of(folder / name) for name in archives_of(key, language) for folder in folders]
    return hashlib.sha256('\n'.join(parts).encode()).hexdigest()


def round_trip(data, records):
    """(the table is written back byte for byte, a longer text in one record changes that record alone)."""
    same = fmsb.build(records) == data
    chosen = next((index for index, text in enumerate(records) if text), None)
    if chosen is None:
        return same, True
    changed = list(records)
    changed[chosen] = SENTINEL + changed[chosen] * 2
    back = fmsb.parse(fmsb.build(changed))
    return same, back == changed and all(a == b for index, (a, b) in enumerate(zip(back, records)) if index != chosen)


def _offsets(records):
    at, found = fmsb.HEADER + 8 * len(records), []
    for text in records:
        found.append(at)
        at += len(text.encode('utf-8')) + 1
    return found


def scan(key, language, folders):
    """What one version holds in one language; plain values only, for the cache."""
    game, out = Game(folders, key, language), {'build': key, 'language': language, 'tables': {}, 'unknown': {}, 'wordless': [], 'left': [], 'resources': []}
    holders = {path: archive for archive in game.archives for path in archive.by_path}
    names = dict(zip(map(id, game.archives), archives_of(key, language)))
    kept, left = _tables(game, out)
    out['left'] = left
    for table, (data, records) in kept.items():
        same, alone = round_trip(data, records)
        out['tables'][table] = {'sha256': sha256(data), 'archive': names[id(holders[table])], 'records': records, 'offsets': _offsets(records),
                                'round_trip': same, 'sentinel': alone}
    story = out['tables'].get(context.STORY)
    out['uses'], out['unread_scripts'], out['scripts'] = {}, {}, {}
    if story:
        out['facts'] = context.story_facts(game, len(story['records']))
        uses, out['unread_scripts'], out['scripts'] = context.script_uses(game, language != 'japanese' or context.has_western_numbers(out['facts']))
        out['uses'] = {str(number): shown for number, shown in uses.items() if 0 <= number < len(story['records'])}
        spoken = people.voices(game)
        out['voices'] = [spoken.get(row[1]) for row in out['facts'] or ()]
    out['battle_voices'] = context.battle_voices(game, len(out['tables'].get(context.SUBTITLES, {}).get('records', [])))
    out['own_texts'] = context.own_texts(game)
    out['events'] = context.events(game)
    out['archive_years'] = context.archive_years(game, len(out['tables'].get(context.ARCHIVE, {}).get('records', [])))
    out['companions'] = {table: context.companion(game, table, len(held['records'])) for table, held in out['tables'].items() if table in context.COMPANIONS}
    for path, archive in sorted(holders.items()):
        entry = archive.by_path[path]
        out['resources'].append([path, names[id(archive)], entry['extract_size']])
    return out


def _tables(game, out):
    """({table: (bytes, records)} with text for the player, the tables no version translates)."""
    kept, left = {}, []
    for path in game.paths('.fms'):
        data = game.read(path)
        try:
            records = fmsb.parse(data)
        except fmsb.TableError as error:
            if path.startswith('fms/') or any(formats.words_in(data)):
                out['unknown'][path] = str(error)
            else:
                out['wordless'].append(path)
            continue
        if not path.startswith(('fms/', context.BATTLE_FOLDER)):
            continue
        held = [text for text in records if text]
        named = cat.stem(path) in cat.KINDS or path.startswith(context.BATTLE_FOLDER)
        japanese = sum(bool(re.search('[\u3040-\u30ff\u4e00-\u9fff]', text)) for text in held) * 2 > len(held)
        if held and (named if game.language in IDEOGRAPHIC else not japanese):
            kept[path] = (data, records)
        elif held:
            left.append(path)
    return kept, left


def cached_scan(key, language, folders, work, fresh=False):
    """(the scan, whether it came from the cache, seconds)."""
    began, own = time.perf_counter(), identity(key, language, folders)
    file = Path(work) / 'scans' / ('%s-%s.json.gz' % (key, language))
    storage.forget(file.with_suffix(''), b'{"identity"')  # as it was before it was packed
    if not fresh and file.is_file():
        try:
            held = json.loads(gzip.decompress(file.read_bytes()).decode('utf-8'))
            if held.get('identity') == own:
                storage.counts['scans used again'] += 1
                return held['scan'], True, time.perf_counter() - began
            storage.counts['scans that were outdated'] += 1
        except (ValueError, KeyError, OSError, EOFError, zlib.error):
            storage.counts['scans that were broken'] += 1
    text = json.dumps({'identity': own, 'scan': scan(key, language, folders)}, ensure_ascii=False)
    storage.write(file, gzip.compress(text.encode('utf-8'), 4, mtime=0), stage='keeping a scan', shared=True)
    storage.counts['scans made'] += 1
    return json.loads(text)['scan'], False, time.perf_counter() - began  # the same types as from the cache


def _one(task):
    key, language, folders, work, fresh = task
    try:
        return key, language, cached_scan(key, language, [Path(folder) for folder in folders], work, fresh), ''
    except storage.StorageError:
        raise
    except (GameError, OSError, ValueError, LookupError, struct.error) as error:
        return key, language, None, '%s: %s' % (type(error).__name__, error)


def _one_in_a_worker(task):
    return _one(task), storage.tell()


def scan_all(work, given=None, updates=None, only=None, fresh=False, workers=MOST_WORKERS, prepared=None):
    """({(build, language): scan}, {build: why it was not read}, [timing])."""
    tasks, absent = [], {}
    for key in builds():
        if only and key not in only:
            continue
        folders, why = place_of(key, given, updates, prepared)
        if why:
            absent[key] = why
            continue
        tasks += [(key, language, [str(folder) for folder in folders], str(work), fresh) for language in NATIVE[key.partition('-')[0]]]
    if workers > 1 and len(tasks) > 1:
        results = []
        with concurrent.futures.ProcessPoolExecutor(min(workers, len(tasks), os.cpu_count() or 1), initializer=storage.start_worker, initargs=(storage.guarded(),)) as pool:
            for result, told in pool.map(_one_in_a_worker, tasks):
                results.append(result)
                storage.took(told)
    else:
        results = [_one(task) for task in tasks]
    scans, timing = {}, []
    for key, language, done, why in results:
        if done is None:
            absent[key] = why
            continue
        scans[key, language] = done[0]
        timing.append({'build': key, 'language': language, 'cached': done[1], 'seconds': round(done[2], 2)})
    return scans, absent, timing


# --------------------------------------------------------------------- the inventory

def words(text):
    return len(WORD.findall(markup.visible(text)))


_IDS = {}


def _ids(table, held):
    """cat.ids of a table that most versions share."""
    key = table, held['sha256']
    if key not in _IDS:
        _IDS[key] = cat.ids(table, held['records'])
    return _IDS[key]


def _shown(scan_, names, number):
    facts = scan_.get('facts')
    if not facts or number >= len(facts) or facts[number][2] is None or facts[number][2] >= len(names):
        return ''
    return names[facts[number][2]]


def _who(scan_, names, number, uses, spoken):
    """(who says a story text, its name or 'unknown' or '')."""
    voices = scan_.get('voices') or []
    who = people.speaker(uses, voices[number] if number < len(voices) else None, _shown(scan_, names, number))
    return who, who['name'] or ('unknown' if spoken or who['voice'] else '')


def _record(scan_, table, number, name, text, names):
    category, subcategory = context.category(table)
    uses = scan_['uses'].get(str(number), []) if table == context.STORY else []
    who, character, event, routes = people.speaker([], None, ''), '', '', []
    if uses:
        subcategory, event = uses[0]['kind'], uses[0]['script']
        routes = sorted({people.route(use['script']) for use in uses} - {''}, key=(list(people.PROTAGONISTS) + [people.ENDING]).index)
        if event.startswith(context.BATTLE_FOLDER):
            category = context.DESTRUCTION
    if table == context.STORY:
        who, character = _who(scan_, names, number, uses, subcategory.startswith(('dialogue', 'battle radio')))
        event = event or 'unknown'
    elif table == context.SUBTITLES:
        voices = scan_['battle_voices']
        who = people.of_battle_voice(voices[number] if number < len(voices) else None)
        character = who['name']
    place = scan_.get('events', {}).get(event, {})
    years = scan_.get('archive_years') or [] if table == context.ARCHIVE else []
    return {'id': name, 'table': table, 'resource': cat.stem(table), 'archive': scan_['tables'][table]['archive'], 'category': category,
            'year': years[number] if number < len(years) else place.get('year'), 'stage': place.get('stage'),
            'subcategory': subcategory, 'encoding': 'UTF-8', 'source': text, 'sha256': hashlib.sha256(text.encode('utf-8')).hexdigest(),
            'characters': len(markup.visible(text)), 'bytes': len(text.encode('utf-8')), 'words': words(text), 'character': character,
            'actor': next((use['actor'] for use in uses if use['actor']), ''), 'speaker': who, 'routes': routes,
            'event': event, 'uses': uses[:8], 'formats': markup.formats(text), 'markup': markup.markup(text), 'lines': text.count('\n') + 1, 'places': []}


def reference_records(scans):
    """{id: record} of the official English texts, each with its place in every version that has it."""
    found = {}
    for (key, language), one in sorted(scans.items()):
        if language != REFERENCE:
            continue
        names = one['tables'].get(context.NAMES, {}).get('records', [])
        for table, held in sorted(one['tables'].items()):
            for number, (name, text) in enumerate(zip(_ids(table, held), held['records'])):
                if not text:
                    continue
                if name not in found:
                    found[name] = _record(one, table, number, name, text, names)
                found[name]['places'].append([key, number, held['offsets'][number]])
    return found


def _links_of(table, native, english, one, reference, story):
    """({number: (index, how)}, {number: why not}) of one table of a region against one English version."""
    own, west = one.get('facts'), reference.get('facts')
    if table == context.STORY:
        return context.story_links(english, native, west, own, context.scene_pairs(_numbered(one['uses']), _numbered(reference['uses'])))
    if table == context.NAMES and story:
        return context.name_links(english, native, own, west, story)
    return context.table_links(english, native, one['companions'].get(table), reference['companions'].get(table))


def _known(scans, key, language, different):
    """{table: ({number: (English id, how)}, {number: why not})} of one version of a region, by the first English version
    that has the answer; two English versions that answer with different texts are a conflict."""
    one, out = scans[key, language], {}
    for table, held in sorted(one['tables'].items()):
        known, against = {}, {}
        for reference in different.get(table, different[None]):
            if table in one['own_texts']:
                english = reference['tables'][context.STORY]['records']
                pairs, against = context.own_links(table, one['own_texts'][table], _numbered(reference['uses']), english, held['records'])
                names = _ids(context.STORY, reference['tables'][context.STORY])
                known = {number: (names[index], how) for number, (index, how) in pairs.items()}
                break
            if table not in reference['tables']:
                continue
            english = reference['tables'][table]['records']
            story = context.story_links(reference['tables'][context.STORY]['records'], one['tables'][context.STORY]['records'], reference.get('facts'), one.get('facts'))[0] \
                if table == context.NAMES and context.STORY in one['tables'] and context.STORY in reference['tables'] else {}
            pairs, refused = _links_of(table, held['records'], english, one, reference, story)
            names = _ids(table, reference['tables'][table])
            against.update(refused)
            for number, (index, how) in pairs.items():
                if number not in known or how in context.APPLIED and known[number][1] not in context.APPLIED:
                    known[number] = names[index], how
        out[table] = {number: link for number, link in known.items() if number not in against}, against
    return out


def _different(references):
    """{table: the references whose answers for it can differ}: most versions keep most tables as they were."""
    def digest(value):
        return sha256(json.dumps(value, sort_keys=True).encode())
    marks = [(digest([one['uses'], one.get('facts')]), one['tables'].get(context.STORY, {}).get('sha256')) for one in references]
    found = {}
    for table in {name for one in references for name in one['tables']} | {None}:
        seen = {}
        for mark, one in zip(marks, references):
            seen.setdefault((mark, one['tables'].get(table, {}).get('sha256'), digest(one['companions'].get(table))), one)
        found[table] = list(seen.values())
    return found


def regional_records(scans, read=None):
    """({language: {table: {its id: (English id, how)}}}, [what is known of each version's texts], [(version, language, table, id, why)]).
    A text two versions of a language link to different English ones is ambiguous and is in none of the maps, unless somebody
    read it: `read` is what links.read gives."""
    references = [one for (_, language), one in sorted(scans.items()) if language == REFERENCE]
    links, rows, refused, several, different = defaultdict(lambda: defaultdict(dict)), [], [], set(), _different(references)
    for (key, language), one in sorted(scans.items()):
        if language == REFERENCE:
            continue
        for table, (known, against) in _known(scans, key, language, different).items():
            native = one['tables'][table]['records']
            ids = _ids(table, one['tables'][table])
            refused += [(key, language, table, ids[number], why) for number, why in sorted(against.items())]
            for number, (english, how) in known.items():
                kept = links[language][table].setdefault(ids[number], (english, how))
                if kept[0] != english:
                    several.add((language, table, ids[number]))
                elif how in context.APPLIED:
                    links[language][table][ids[number]] = english, how
            rows.append(_row(one, references, key, language, table, native, known, against))
    for language, table, name in sorted(several):
        del links[language][table][name]
        refused.append(('', language, table, name, context.AMBIGUOUS))
    lk.merge(links, refused, read or {})
    return links, [_counted(row, links) for row in rows], refused


def _row(one, references, key, language, table, native, known, against):
    """The counts of one table: every text is in one class."""
    west = next((reference.get('facts') for reference in references if reference.get('facts')), None) if table == context.STORY else None
    classes = {}
    for number, (name, text) in enumerate(zip(_ids(table, one['tables'][table]), native)):
        if number in known:
            classes[name] = known[number][1]
        elif text:
            classes[name] = context.CONFLICTING if number in against else context.unlinked_class(text, number, one.get('facts') if west else None, west)
    sizes = sorted({len(reference['tables'][table]['records']) for reference in references if table in reference['tables']})
    return {'build': key, 'language': language, 'table': table, 'texts': sum(map(bool, native)), 'rows': len(native), 'english_rows': sizes, 'classes': classes}


def _counted(row, links):
    """The row with the number of texts of each class in place of the texts."""
    applied = {name: how for name, (_, how) in links[row['language']][row['table']].items() if how in context.APPLIED}
    classes = Counter(how if how in context.APPLIED or name not in applied else context.SIBLING if applied[name] in context.PROVEN else applied[name]
                      for name, how in row.pop('classes').items())
    return dict(row, linked=sum(classes[how] for how in context.APPLIED), how=dict(sorted(classes.items())))


def _numbered(uses):
    return {int(number): shown for number, shown in uses.items()}


def resources(scans):
    """[{path, kind, archives, size, builds}] of every file; formats.json has what was found in the ones of no known kind."""
    found = {}
    for (key, _), one in sorted(scans.items()):
        for path, archive, size in one['resources']:
            entry = found.setdefault(path, {'path': path, 'kind': formats.kind_of(path), 'archives': set(), 'sizes': set(), 'builds': set()})
            entry['archives'].add(archive)
            entry['sizes'].add(size)
            entry['builds'].add(key)
    return [dict(entry, archives=sorted(entry['archives']), sizes=sorted(entry['sizes']), builds=sorted(entry['builds'])) for _, entry in sorted(found.items())]


def with_states(records, translations):
    for record in records.values():
        entry = translations.get(record['table'], {}).get(record['id'], {})
        record['state'] = entry.get('state', 'pending')
        record['review'] = 'done' if record['state'] in cat.REVIEWED else 'to do' if record['state'] in cat.SHOWN else ''
    return records


def port_records():
    out, done, read, kept = {}, port_texts.translated(), port_texts.reviewed(), port_texts.kept()
    for text, places in port_texts.collect().items():
        name = 'port-%s-0' % hashlib.sha256(text.encode('utf-8')).hexdigest()[:10]
        out[name] = {'id': name, 'table': 'port', 'resource': 'port', 'archive': '', 'category': context.PORT, 'subcategory': places[0][1], 'speaker': people.speaker([], None, ''), 'routes': [], 'year': None, 'stage': None, 'encoding': 'UTF-8', 'source': text,
                     'sha256': hashlib.sha256(text.encode('utf-8')).hexdigest(), 'characters': len(text), 'bytes': len(text.encode('utf-8')), 'words': words(text),
                     'character': '', 'actor': '', 'event': places[0][0], 'uses': [], 'formats': markup.formats(text), 'markup': [], 'lines': text.count('\n') + 1,
                     'places': [], 'state': 'reviewed' if text in read else 'translated' if text in done else 'ignored' if name in kept else 'pending', 'review': ''}
    return out


def speakers(records):
    """How the voices are known, over all and by category, scene and person."""
    spoken = [record for record in records.values() if record['character'] or record['speaker']['actors'] or record['speaker']['voice']]
    count = {'texts': len(spoken), 'confidence': Counter(r['speaker']['confidence'] for r in spoken), 'by': Counter(r['speaker']['by'] or 'nothing' for r in spoken),
             'person': Counter(r['speaker']['person'] or 'unknown' for r in spoken), 'manner': Counter(r['speaker']['manner'] or 'not told' for r in spoken),
             'actor_and_voice_differ': sum(r['speaker']['differs'] for r in spoken), 'unknown_by_category': Counter(r['category'] for r in spoken if not r['speaker']['person']),
             'unknown_by_event': Counter(r['event'] for r in spoken if not r['speaker']['person'])}
    return {name: dict(sorted(value.items())) if isinstance(value, Counter) else value for name, value in count.items()}


def summary(scans, absent, records, regional, resource_list):
    texts = Counter(record['source'] for record in records.values())
    unreferenced = [r for r in records.values() if r['event'] == 'unknown']
    all_builds = {key for key, language in scans if language == REFERENCE}
    kinds = Counter(entry['kind'] for entry in resource_list)
    return {
        'builds_read': sorted({key for key, _ in scans}), 'builds_absent': absent, 'files_examined': len(resource_list),
        'files_with_text': len({record['table'] for record in records.values() if record['table'] != 'port'}), 'records': len(records), 'unique_texts': len(texts),
        'duplicate_records': len(records) - len(texts), 'words': sum(record['words'] for record in records.values()),
        'words_of_unique': sum(map(words, texts)), 'characters': sum(record['characters'] for record in records.values()),
        'categories': dict(Counter(record['category'] for record in records.values())),
        'subcategories': dict(Counter(record['subcategory'] for record in records.values())),
        'states': dict(Counter(record['state'] for record in records.values())),
        'without_known_scene': len(unreferenced), 'without_known_character': sum(record['character'] == 'unknown' for record in records.values()),
        'speakers': speakers(records), 'only_in_some_versions': sum(record['table'] != 'port' and {place[0] for place in record['places']} != all_builds for record in records.values()),
        'left_in_japanese_by_the_game': sorted({path for one in scans.values() for path in one['left']}),
        'tables_without_words': sorted({path for one in scans.values() for path in one['wordless']}),
        'unknown_tables': sorted({path for one in scans.values() for path in one['unknown']}),
        'unread_scripts': sorted({'%s %s: %s' % (key, path, why) for (key, _), one in scans.items() for path, why in one['unread_scripts'].items()}),
        'resource_kinds': dict(kinds), 'regional': regional}


FIELDS = ('id', 'category', 'subcategory', 'table', 'archive', 'event', 'character', 'actor', 'state', 'review', 'words', 'characters', 'bytes', 'lines', 'encoding', 'sha256')


def _table(names, rows):
    held = io.StringIO(newline='')
    table = csv.writer(held)
    table.writerow(names)
    table.writerows(rows)
    return held.getvalue().encode('utf-8-sig')


def write(out, records, resource_list, total):
    """inventory.json, records.jsonl (with the texts), records.csv and resources.csv (without them) and inventory.md."""
    out, order = Path(out), [record for _, record in sorted(records.items())]
    cat.write_json(out / 'inventory.json', total, durable=False)
    storage.write(out / 'records.jsonl', ''.join(json.dumps(record, ensure_ascii=False, sort_keys=True) + '\n' for record in order).encode('utf-8'))
    storage.write(out / 'records.csv', _table(FIELDS + ('formats', 'markup', 'versions'), (
        [record[field] for field in FIELDS] + [' '.join(record['formats']), ' '.join(record['markup']), ' '.join('%s:%d:%#x' % tuple(p) for p in record['places'])] for record in order)))
    storage.write(out / 'resources.csv', _table(('path', 'kind', 'sizes', 'archives', 'versions'), (
        (entry['path'], entry['kind'], ' '.join(map(str, entry['sizes'])), ' '.join(entry['archives']), ' '.join(entry['builds'])) for entry in resource_list)))
    storage.write(out / 'inventory.md', as_markdown(total).encode('utf-8'))


def as_markdown(total):
    lines = ['# Text inventory', '', 'Made from the installed game by `tools/localization/ptbr.py inventory`. It holds counts only.', '']
    lines += ['| Measure | Value |', '| --- | ---: |']
    lines += ['| %s | %d |' % (name.replace('_', ' '), total[name]) for name in (
        'files_examined', 'files_with_text', 'records', 'unique_texts', 'duplicate_records', 'words', 'words_of_unique', 'characters',
        'without_known_scene', 'without_known_character', 'only_in_some_versions')]
    for title in ('categories', 'subcategories', 'states', 'resource_kinds'):
        lines += ['', '## ' + title.replace('_', ' ').capitalize(), '', '| Name | Count |', '| --- | ---: |']
        lines += ['| %s | %d |' % (name or '(none)', count) for name, count in sorted(total[title].items())]
    lines += ['', '## Versions', ''] + ['- %s: read' % key for key in total['builds_read']] + ['- %s: not read, %s' % item for item in sorted(total['builds_absent'].items())]
    lines += ['', '## Texts of other regions', '', '| Version | Language | Table | Texts | Linked to English | How |', '| --- | --- | --- | ---: | ---: | --- |']
    lines += ['| %s | %s | %s | %d | %d | %s |' % (row['build'], row['language'], cat.stem(row['table']), row['texts'], row['linked'],
                                               ', '.join('%s: %d' % item for item in sorted(row['how'].items()))) for row in total['regional']]
    lines += ['', '## Who speaks', '', '| How it is known | Texts |', '| --- | ---: |'] + ['| %s | %d |' % item for item in total['speakers']['confidence'].items()]
    lines += ['| the actor and the voice differ, on purpose or not | %d |' % total['speakers']['actor_and_voice_differ']]
    for title in ('left_in_japanese_by_the_game', 'unknown_tables', 'unread_scripts'):
        lines += ['', '## ' + title.replace('_', ' ').capitalize(), ''] + (['- ' + path for path in total[title]] or ['None.'])
    return '\n'.join(lines) + '\n'


def read_records(out):
    file = Path(out) / 'records.jsonl'
    if not file.is_file():
        raise GameError('no inventory in %s: run ptbr.py inventory first' % Path(out).name)
    with open(str(file), encoding='utf-8') as lines:
        return {record['id']: record for record in map(json.loads, lines)}


if sys.version_info < (3, 8):
    raise SystemExit('Python 3.8 or newer is needed')
