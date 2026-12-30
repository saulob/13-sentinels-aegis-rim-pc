"""The translation's five batches: which one owns each text, the small units a batch is worked through in, and what the plan
has to hold. The plan depends on the game's texts alone, so work already done never moves a text."""
import hashlib
from collections import Counter, namedtuple

import batches
import catalog as cat
import context
import people

Batch = namedtuple('Batch', 'id title sections protagonists needs')
NAMES, TERMS, FLOW, SYSTEM, PORT, BATTLE, ANALYSIS, ENDING, UNKNOWN = 'names', 'terms', 'flow', 'system', 'port', 'battle', 'analysis', 'ending', 'unknown'
_SECOND, _THIRD, _FOURTH = (('kurabe', 'yakushiji', 'fuyusaka', 'sekigahara'), ('amiguchi', 'takamiya', 'kisaragi', 'ogata', 'shinonome'),
                            ('minami', 'miura', 'hijiyama', 'gouto'))
BATCHES = (
    Batch('PTBR-T01', 'Interface, sistema, combate e glossário', (NAMES, TERMS, FLOW, SYSTEM, PORT, BATTLE), (), ()),
    Batch('PTBR-T02', 'Primeiro grupo narrativo', _SECOND, _SECOND, ('PTBR-T01',)),
    Batch('PTBR-T03', 'Segundo grupo narrativo', _THIRD, _THIRD, ('PTBR-T01', 'PTBR-T02')),
    Batch('PTBR-T04', 'Terceiro grupo narrativo', _FOURTH, _FOURTH, ('PTBR-T01', 'PTBR-T02', 'PTBR-T03')),
    Batch('PTBR-T05', 'Analysis, encerramento, imagens e revisão', (ANALYSIS, ENDING, UNKNOWN), (), ('PTBR-T01', 'PTBR-T02', 'PTBR-T03', 'PTBR-T04')),
)
IDS = tuple(batch.id for batch in BATCHES)
OWNERS = {section: batch.id for batch in BATCHES for section in batch.sections}
NAME_TABLES = ('charaname', 'stagename', 'cloudfixname')
TERM_TABLES = ('unitinfotext', 'weaponname', 'weaponhelp', 'metaskillname', 'metaskillhelp')
WHOLE = {context.PORT: PORT, context.SYSTEM: SYSTEM, context.ANALYSIS: ANALYSIS}


def section_of(record):
    """Every text has one; what nobody knows the place of goes to the last batch."""
    category, table = record['category'], cat.stem(record['table'])
    if category in WHOLE:
        return WHOLE[category]
    if category == context.DESTRUCTION:
        return TERMS if table in TERM_TABLES else BATTLE
    if record['table'] == context.STORY:
        return people.route(record['event']) or UNKNOWN
    if category == context.REMEMBRANCE:
        return NAMES if table in NAME_TABLES else FLOW
    return UNKNOWN


def owner(record):
    return OWNERS[section_of(record)]


def also_in(record):
    """The other batches whose stories show a text too; they read its translation and do not make another."""
    return sorted({OWNERS[route] for route in record['routes']} - {owner(record)})


def units(records, most_records=batches.MOST_RECORDS, most_words=batches.MOST_WORDS, most_tokens=None, label=''):
    """[{id, batch, section, records}] in the order of the work; no unit has texts of two sections. The units of a part of
    the texts have its label, for they are not those of the whole plan."""
    held, out = {section: {} for section in OWNERS}, []
    for name, record in records.items():
        held[section_of(record)][name] = record
    for batch in BATCHES:
        for section in batch.sections:
            for number, unit in enumerate(batches.plan(held[section], most_records, most_words, most_tokens), 1):
                out.append({'id': '-'.join(filter(None, (batch.id[5:], section, label, '%04d' % number))), 'batch': batch.id, 'section': section, 'records': unit['records']})
    return out


def corpus_identity(records):
    """Changes when a text appears, disappears or changes, and with nothing else."""
    return hashlib.sha256('\n'.join(sorted(records)).encode()).hexdigest()[:16]


def _circle(needs):
    """A batch that waits for itself through the others, or None."""
    def reaches(name, wanted, seen):
        return any(other == wanted or other not in seen and reaches(other, wanted, seen | {other}) for other in needs.get(name, ()))
    return next((name for name in sorted(needs) if reaches(name, name, {name})), None)


def problems(made, records, plan=BATCHES):
    """What is wrong with a plan; an empty list for a sound one."""
    found, needs = [], {batch.id: batch.needs for batch in plan}
    if len(needs) != 5 or len(plan) != 5:
        found.append('there are %d batches and not five' % len(plan))
    routes = Counter(name for batch in plan for name in batch.protagonists)
    found += ['%s is in %d batches' % (people.PROTAGONISTS[name], routes[name]) for name in people.PROTAGONISTS if routes[name] != 1]
    for name, wanted in needs.items():
        found += ['%s waits for the unknown %s' % (name, other) for other in wanted if other not in needs]
    if _circle(needs):
        found.append('%s waits for itself' % _circle(needs))
    count = Counter(record['id'] for unit in made for record in unit['records'])
    found += ['%s is in %d units' % (name, number) for name, number in sorted(count.items()) if number > 1]
    found += ['%s has no batch' % name for name in sorted(set(records) - set(count))]
    found += ['%s is not in the inventory' % name for name in sorted(set(count) - set(records))]
    where, order = {}, [batch.id for batch in plan]
    for unit in made:
        if unit['batch'] not in needs:
            found.append('%s is in the unknown batch %s' % (unit['id'], unit['batch']))
        for record in unit['records']:
            if record['table'] == context.STORY and record['category'] == context.REMEMBRANCE:
                where.setdefault(people.route(record['event']) or UNKNOWN, set()).add(unit['batch'])
    found += ['the story of %s is split over %s' % (name, ', '.join(sorted(held))) for name, held in sorted(where.items()) if len(held) > 1]
    if len({unit['id'] for unit in made}) != len(made):
        found.append('two units have one id')
    places = [order.index(unit['batch']) for unit in made if unit['batch'] in order]
    if places != sorted(places):
        found.append('the units are not in the order of the batches')
    return found


def unit_state(unit):
    left = Counter('blocked' if record['state'] == 'blocked' else 'open' for record in unit['records'] if record['state'] in cat.OPEN + ('blocked',))
    if left['open']:
        return 'pending' if left['open'] == len(unit['records']) else 'started'
    return 'blocked' if left['blocked'] else 'done'


def percent(row, state):
    """Only for people: BATCHES.json has whole numbers, which every reader of it takes the same way."""
    return 100.0 * row[state] / row['records'] if row['records'] else 0.0


def one_batch(batch, made, notes=()):
    own = [unit for unit in made if unit['batch'] == batch.id]
    held, states = [record for unit in own for record in unit['records']], {unit['id']: unit_state(unit) for unit in own}
    size, done = batches.tokens(held), [name for name, state in states.items() if state == 'done']
    following = next((name for name, state in states.items() if state in ('pending', 'started')), None)
    sections = {section: Counter() for section in batch.sections}
    for unit in own:
        sections[unit['section']].update(records=len(unit['records']), words=sum(record['words'] for record in unit['records']), units=1)
    return {'id': batch.id, 'title': batch.title, 'needs': list(batch.needs), 'protagonists': [people.PROTAGONISTS[name] for name in batch.protagonists],
            'categories': sorted({record['category'] for record in held}), 'resources': sorted({record['table'] for record in held}),
            'events': sorted({record['event'] for record in held if record['event'].endswith('.rsc')}), 'records': len(held), 'words': sum(record['words'] for record in held),
            'characters': sum(record['characters'] for record in held), 'estimated_input_tokens': size[0], 'estimated_output_tokens': size[1],
            'sections': {name: {key: count[key] for key in ('records', 'words', 'units')} for name, count in sections.items()},
            'shown_in_other_batches_too': sum(bool(also_in(record)) for record in held), 'units': len(own),
            'state': 'done' if own and len(done) == len(own) else 'pending' if all(state == 'pending' for state in states.values()) else 'started',
            **{name: sum(record['state'] in states for record in held) for name, states in (('translated', cat.SHOWN), ('reviewed', cat.REVIEWED), ('validated', cat.CHECKED))},
            'known_problems': list(notes), 'last_done_unit': done[-1] if done else None, 'next_unit': following}


def manifest(made, records, glossary_version, builds=(), notes=None):
    """The five batches with their numbers, without a text of the game."""
    rows = [one_batch(batch, made, (notes or {}).get(batch.id, ())) for batch in BATCHES]
    return {'format': 1, 'corpus': corpus_identity(records), 'glossary': glossary_version, 'versions_read': sorted(builds), 'batches': rows,
            'records': sum(row['records'] for row in rows), 'words': sum(row['words'] for row in rows), 'units': len(made),
            'next': next(({'batch': row['id'], 'unit': row['next_unit']} for row in rows if row['next_unit']), None), 'token_estimate': batches.ESTIMATE}


def as_markdown(total):
    """The five batches for people to read."""
    def number(value):
        return '{:,}'.format(value).replace(',', '.')
    lines = ['# Os cinco lotes de tradução', '', 'Gerado de `BATCHES.json` por `ptbr.py batches --write`. Não edite à mão.', '',
             'Corpus `%s`, glossário `%s`. Versões lidas: %s.' % (total['corpus'], total['glossary'], ', '.join(total['versions_read']) or 'nenhuma'), '',
             '| Lote | Conteúdo | Registros | Palavras | Tokens de entrada | Tokens de saída | Unidades | Traduzido | Revisado | Validado |',
             '| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |']
    for row in total['batches']:
        lines.append('| %s | %s | %s | %s | %s | %s | %d | %.2f%% | %.2f%% | %.2f%% |' % (
            row['id'], row['title'], *(number(row[key]) for key in ('records', 'words', 'estimated_input_tokens', 'estimated_output_tokens')), row['units'],
            percent(row, 'translated'), percent(row, 'reviewed'), percent(row, 'validated')))
    lines += ['', 'Total: %s registros, %s palavras, %d unidades internas. Os tokens são estimativas (%s).' % (
        number(total['records']), number(total['words']), total['units'], total['token_estimate']), '', '## Partes', '', '| Lote | Parte | Registros | Palavras | Unidades |',
        '| --- | --- | ---: | ---: | ---: |']
    for row in total['batches']:
        lines += ['| %s | %s | %s | %s | %d |' % (row['id'], people.PROTAGONISTS.get(name, name), number(held['records']), number(held['words']), held['units'])
                  for name, held in row['sections'].items()]
    lines += ['', '## Situação', ''] + ['- %s: %s; última unidade concluída: %s; próxima: %s%s' % (
        row['id'], row['state'], row['last_done_unit'] or 'nenhuma', row['next_unit'] or 'nenhuma', ''.join('; ' + note for note in row['known_problems'])) for row in total['batches']]
    return '\n'.join(lines) + '\n'
