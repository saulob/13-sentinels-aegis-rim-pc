"""What the PTBR_ lines of the game's logs tell (launcher/localization/translation_log.h), over one session or several. Only
these lines are read; nothing is sent anywhere."""
import hashlib
import json
import re
from collections import Counter
from pathlib import Path

import context
import planner

LOGS = ('build/logs', 'logs')
LINE = re.compile(r'^(PTBR SUMMARY|PTBR_[A-Z_]+)(?: (.*))?$')
FIELD = re.compile(r'([A-Za-z0-9_]+)=("([^"]*)"|\S*)')
PROBLEMS = ('PTBR_CORPUS_INVALID', 'PTBR_OVERLAY_FAILED', 'PTBR_TEXT_REJECTED', 'PTBR_SOURCE_MISMATCH', 'PTBR_RECORD_MISMATCH', 'PTBR_INVALID_ENCODING',
            'PTBR_INVALID_TOKEN', 'PTBR_INVALID_ARGUMENT', 'PTBR_UNKNOWN_FORMAT', 'PTBR_MISSING_GLYPH', 'PTBR_FONT_FAILED', 'PTBR_FONT_LEFT_OUT', 'PTBR_ATLAS_FULL',
            'PTBR_TEXT_OVERFLOW', 'PTBR_TEXT_CLIPPED', 'PTBR_VISUAL_MISSING', 'PTBR_VISUAL_REJECTED', 'PTBR_MOD_CONFLICT', 'PTBR_REGION_MISMATCH', 'PTBR_FALLBACK')
MOST_RECORDS = 65536
ORIGINAL = 'original art kept'
SUBJECT = ('id', 'path', 'table', 'font', 'mod', 'reason')


def fields(text):
    return {name: inner if whole.startswith('"') else whole for name, whole, inner in FIELD.findall(text or '')}


def _number(path):
    found = re.search(r'(\d+)\.log$', Path(path).name)
    return int(found.group(1)) if found else -1


def logs_in(folder):
    return sorted(Path(folder).glob('*.log'), key=lambda path: (_number(path), path.name))


def sessions(path):
    """The sessions of one log: [{log, build, lines: [(event, fields)], summary, repeated, complete}]."""
    found = []
    with open(str(path), encoding='utf-8', errors='replace') as lines:
        for line in lines:
            match = LINE.match(line.rstrip('\r\n'))
            if not match:
                continue
            event, held = match.group(1), fields(match.group(2))
            if event == 'PTBR_INIT' or not found:
                found.append({'log': Path(path).name, 'build': 'unknown', 'lines': [], 'summary': {}, 'repeated': {}, 'complete': False})
            session = found[-1]
            if event == 'PTBR_BUILD':
                session['build'] = held.get('build', 'unknown')
            if event == 'PTBR SUMMARY':
                session['summary'], session['complete'] = held, held.get('State') == 'ended'
            elif event == 'PTBR_REPEATED':
                session['repeated'][held.get('event', ''), held.get('group', '')] = int(held['count']) if held.get('count', '').isdigit() else 1
            else:
                session['lines'].append((event, held))
    return found


def problems(session):
    """{(event, what it is about): how often it is in the log}."""
    out = Counter()
    for event, held in session['lines']:
        if event in PROBLEMS:
            subject = next((held[name] for name in SUBJECT if held.get(name)), '')
            out[event, subject] += int(held.get('count', 1)) if held.get('count', '1').isdigit() else 1
    return Counter({problem: max(count, session['repeated'].get(problem, 0)) for problem, count in out.items()})


def files_read(session):
    return {held['path'] for event, held in session['lines'] if event == 'PTBR_RESOURCE_READ' and held.get('path')}


def pictures(session):
    """How many redrawn pictures the session had ready, the game asked for, were drawn, and were left as the game has them."""
    told = lambda event: len({held['path'] for one, held in session['lines'] if one == event and held.get('path')})
    ready = session['summary'].get('VisualReplacements', '0')
    return {'ready': int(ready) if ready.isdigit() else 0, 'read': told('PTBR_VISUAL_HIT'), 'applied': told('PTBR_VISUAL_APPLIED'), 'refused': told('PTBR_VISUAL_REJECTED')}


def kinds_of_pictures(session, decisions):
    """{what a picture the game read turned out to be: how many}. decisions: {path: what context/SPANISH_PARITY.json decided}."""
    told = lambda event: {held['path'] for one, held in session['lines'] if one == event and held.get('path')}
    applied, refused, missing = told('PTBR_VISUAL_APPLIED'), told('PTBR_VISUAL_REJECTED'), told('PTBR_VISUAL_MISSING')
    of_mods = told('PTBR_MOD_CONFLICT')
    chosen = session['summary'].get('EffectiveLanguage') == 'portuguese_brazil'
    out = Counter()
    for path in applied | refused | missing | {path for path in files_read(session) if path.endswith('.ftx')}:
        original = decisions.get(path) == ORIGINAL
        if path in applied:
            out['redrawn without need' if original else 'in Portuguese' if chosen else 'in Portuguese in another language'] += 1
        elif path in refused:
            out['refused, the game has its own'] += 1
        elif path in missing:
            out['not in this version'] += 1
        elif path in of_mods:
            out['of a mod'] += 1
        elif original:
            out['original, as the official Spanish leaves it'] += 1
        elif path not in decisions:
            out['original, without words the player needs'] += 1
        elif chosen:
            out['original in place of the Portuguese one'] += 1
    return dict(sorted(out.items()))


def fonts_used(session):
    """[whose font each was: the font, the mod, the letters added to it or why the game's own took its place]."""
    return [{'font': held.get('font', ''), 'mod': held.get('mod', ''), 'used': event == 'PTBR_FONT_OF_MOD', 'added': held.get('added', ''), 'why': held.get('reason', '')}
            for event, held in session['lines'] if event in ('PTBR_FONT_OF_MOD', 'PTBR_FONT_LEFT_OUT')]


def stamps(language):
    """The hashes launcher/embed_files.cmake puts into a program made from this language folder."""
    def of(*files):
        lines = sorted('%s %s\n' % (hashlib.sha256(file.read_bytes()).hexdigest(), file.name) for file in files)
        return hashlib.sha256(''.join(lines).encode('utf-8')).hexdigest()
    language = Path(language)
    return {'texts_sha256': of(language / 'language.json', *language.glob('texts/*.json'), *language.glob('sources/*.json')), 'pictures_sha256': of(*language.glob('visual/*.pic'))}


def translation_of(session, own):
    """Whether the program had the translation of this folder; an older log does not tell."""
    held = next((held for event, held in session['lines'] if event == 'PTBR_CORPUS'), {})
    if not own or not all(name in held for name in own):
        return 'not told'
    return 'this one' if all(held[name] == value for name, value in own.items()) else 'another one'


def _numbers(text):
    """The records of "0-3,7"; a list that is cut or damaged gives what is whole in it."""
    out = set()
    for first, last in re.findall(r'(?:^|,)(\d+)(?:-(\d+))?(?=,|$)', text or ''):
        out.update(range(int(first), min(int(last or first), int(first) + MOST_RECORDS) + 1))
    return out


def requested(session):
    """{table: the records its code asked for}, from src/text_watch.c; empty for a session without it."""
    out = {}
    for event, held in session['lines']:
        if event == 'PTBR_TEXT_REQUESTED' and held.get('table'):
            out.setdefault(held['table'], set()).update(_numbers(held.get('asked')) | _numbers(held.get('given')))
    return out


def analyse(found, records=None, own=None, decisions=None):
    """One report over the sessions, the last one compared with the earlier ones of the same version."""
    total, first = Counter(), {}
    for session in found:
        for problem, count in problems(session).items():
            total[problem] += count
            first.setdefault(problem, session['log'])
    regressions = fixed = []
    if found:
        last, earlier = found[-1], [session for session in found[:-1] if session['build'] == found[-1]['build']]
        if earlier:
            now, before = set(problems(last)), set().union(*(problems(session) for session in earlier))
            regressions, fixed = sorted(now - before), sorted(before - now)
    out = {'format': 1, 'sessions': [{'log': s['log'], 'build': s['build'], 'complete': s['complete'], 'summary': s['summary'], 'files_read': len(files_read(s)), 'requested': sum(map(len, requested(s).values())), 'pictures': pictures(s), 'picture_kinds': kinds_of_pictures(s, decisions or {}), 'fonts': fonts_used(s), 'translation': translation_of(s, own)} for s in found],
           'problems': [{'event': event, 'subject': subject, 'count': count, 'first_log': first[event, subject]} for (event, subject), count in sorted(total.items())],
           'new_in_the_last': [list(p) for p in regressions], 'gone_in_the_last': [list(p) for p in fixed], 'work': []}
    if records is not None:
        out['work'] = work_list(found, records)
        out['batches'] = by_batch(out['work'], records)
    return out


def by_batch(work, records):
    """{batch: {why: how many texts}} of the work list, for the batch whose turn it is."""
    out = {}
    for one in work:
        batch = planner.owner(records[one['id']]) if one['id'] in records else 'unknown'
        reasons = out.setdefault(batch, {})
        reasons[one['why']] = reasons.get(one['why'], 0) + 1
    return {batch: dict(sorted(reasons.items())) for batch, reasons in sorted(out.items())}


def work_list(found, records):
    """What to translate or repair next: refused texts, then the untranslated ones the game asked for, then the others of the
    scenes it loaded, which may not have been shown whole."""
    refused = {held['id'] for session in found for event, held in session['lines']
               if event.startswith(('PTBR_INVALID', 'PTBR_MISSING_GLYPH')) and held.get('id')}
    asked = {(session['build'], table, number) for session in found for table, numbers in requested(session).items() for number in numbers}
    wanted = {name for name, record in records.items() if any((key, record['table'], number) in asked for key, number, _ in record['places'])}
    loaded = set().union(*(files_read(session) for session in found)) if found else set()
    work = [{'id': name, 'why': 'refused by the game', 'state': records[name]['state'] if name in records else 'unknown', 'event': records[name]['event'] if name in records else ''}
            for name in sorted(refused)]
    for name, record in sorted(records.items(), key=lambda item: (item[0] not in wanted, item[1]['event'], item[0])):
        scenes = {use['script'] for use in record['uses']}
        seen = scenes & loaded if record['table'] == context.STORY else {record['table']} & loaded
        if (seen or name in wanted) and name not in refused and record['state'] in ('pending', 'stale', 'rejected'):
            why = 'not translated, and the game asked for it' if name in wanted else 'not translated, in a file the game read'
            work.append({'id': name, 'why': why, 'state': record['state'], 'event': sorted(seen)[0] if seen else record['event']})
    return work


def as_markdown(report):
    lines = ['# Portuguese (Brazil) in the logs', '', '| Log | Version | Ended | Files read | Prepared | Missing | Rejected | Pictures ready, read, applied, refused | Fonts of mods used, left out | Its translation |', '| --- | --- | --- | ---: | ---: | ---: | ---: | --- | --- | --- |']
    for one in report['sessions']:
        numbers = one['summary']
        lines.append('| %s | %s | %s | %d | %s | %s | %s | %s | %d, %d | %s |' % (one['log'], one['build'], 'yes' if one['complete'] else 'no', one['files_read'],
                                                              *(numbers.get(name, 'unknown') for name in ('PreparedRecords', 'MissingRecords', 'RejectedRecords')),
                                                              ', '.join(str(one['pictures'][name]) for name in ('ready', 'read', 'applied', 'refused')),
                                                              sum(font['used'] for font in one['fonts']), sum(not font['used'] for font in one['fonts']), one['translation']))
    kinds = sum((Counter(one['picture_kinds']) for one in report['sessions']), Counter())
    lines += ['', '## Pictures the game read', ''] + (['- %s: %d' % kind for kind in sorted(kinds.items())] or ['None told.'])
    lines += ['', '## Problems', '', '| Event | Subject | Count | First log |', '| --- | --- | ---: | --- |']
    lines += ['| %s | %s | %d | %s |' % (p['event'], p['subject'].replace('|', '/'), p['count'], p['first_log']) for p in report['problems']]
    for title, name in (('New in the last session', 'new_in_the_last'), ('Gone in the last session', 'gone_in_the_last')):
        lines += ['', '## ' + title, ''] + (['- %s %s' % tuple(p) for p in report[name]] or ['None.'])
    lines += ['', '## Work list', '', '%d texts; the ids are in telemetry.json.' % len(report['work'])]
    lines += ['- %s: %s' % (batch, ', '.join('%d %s' % (count, why) for why, count in reasons.items())) for batch, reasons in report.get('batches', {}).items()]
    return '\n'.join(lines) + '\n'


def as_json(report):
    return json.dumps(report, ensure_ascii=False, indent=1) + '\n'
