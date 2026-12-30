"""Work that goes on in another session: a journal of the units, what is really done, the context one unit needs, and the notes
the next session starts from. Progress is counted from the translations; the journal is only compared with them."""
import json
from pathlib import Path

import batches
import catalog as cat
import knowledge as kn
import people
import planner

PROGRESS = 'PROGRESS.json'
NOTES = ('decisions', 'terms', 'doubts', 'problems', 'next')
TITLES = dict(zip(NOTES, ('Decisões recentes', 'Termos novos', 'Dúvidas', 'Problemas encontrados', 'Próximos passos')))
MOST_NOTES = 12  # of each kind in the summary; the older ones stay in the journal
RULES = ('TRANSLATION_GUIDE.md', 'STYLE.md', 'TERMINOLOGY.md', 'SPOILER_RULES.md')


def fresh():
    return {'format': 1, 'checkpoint': 0, 'corpus': '', 'glossary': '', 'active': None, 'done': [], 'notes': {name: [] for name in NOTES}}


def load(folder):
    """(journal, 'whole', 'recovered', 'absent' or 'lost'). A lost one costs the notes alone: the work is counted again."""
    try:
        held, how = kn.read_kept(folder, PROGRESS)
    except kn.KnowledgeError:
        return fresh(), 'lost'
    out = dict(fresh(), **(held or {}))
    out['notes'] = dict(fresh()['notes'], **out['notes'])
    return out, how


def save(folder, journal):
    kn.write_kept(folder, PROGRESS, dict(journal, checkpoint=journal['checkpoint'] + 1))


def compare(journal, units, corpus, glossary):
    """Where the journal and the translations disagree: [what is wrong]."""
    states, left = {unit['id']: planner.unit_state(unit) for unit in units}, {unit['id']: sum(r['state'] in cat.OPEN for r in unit['records']) for unit in units}
    wrong = []
    for name in journal['done']:
        if name not in states:
            wrong.append('%s was done and is no unit of this plan' % name)
        elif states[name] != 'done':
            wrong.append('%s is marked as done and %d of its texts are not' % (name, left[name]))
    wrong += ['%s is done and was not recorded' % name for name, state in states.items() if state == 'done' and name not in journal['done']]
    active = (journal['active'] or {}).get('unit')
    if active and active not in states:
        wrong.append('%s was being worked on and is no unit of this plan' % active)
    if journal['corpus'] and journal['corpus'] != corpus:
        wrong.append('the texts of the game changed since the last session')
    if journal['glossary'] and journal['glossary'] != glossary:
        wrong.append('the glossary changed since the last session: see ptbr.py review')
    return wrong


def repaired(journal, units, corpus, glossary):
    """The journal as the translations have it; the notes stay."""
    done = [unit['id'] for unit in units if planner.unit_state(unit) == 'done']
    order = [name for name in journal['done'] if name in done]
    out = dict(journal, corpus=corpus, glossary=glossary, done=order + [name for name in done if name not in order])
    active = next((unit for unit in units if unit['id'] == (journal['active'] or {}).get('unit')), None)
    out['active'] = {'batch': active['batch'], 'unit': active['id']} if active and planner.unit_state(active) in ('pending', 'started') else None
    return out


def next_unit(journal, units, batch=None):
    """The unit that was begun, then the first open one of its batch, then the first open one of all."""
    active, last = (journal['active'] or {}), next((unit for unit in units if journal['done'] and unit['id'] == journal['done'][-1]), None)
    still = [unit for unit in units if planner.unit_state(unit) in ('pending', 'started') and (not batch or unit['batch'] == batch)]
    begun = next((unit for unit in still if unit['id'] == active.get('unit')), None)
    near = next((unit for unit in still if last and unit['batch'] == last['batch']), None)
    return begun or near or next(iter(still), None)


def sheets_left(folder, translations):
    """[(unit, texts that were never brought in, why it cannot be read)] of the sheets in the work folder."""
    out = []
    for file in sorted(Path(folder).glob('T0*.json')):
        try:
            held = batches.read_sheet(file)
        except cat.CatalogError as error:
            out.append((file.stem, 0, str(error)))
            continue
        kept = {name: entry['text'] for entries in translations.values() for name, entry in entries.items()}
        waiting = sum(bool(entry.get('translation')) and kept.get(entry.get('id')) != entry['translation'] for entry in held['entries'] if isinstance(entry, dict))
        if waiting:
            out.append((file.stem, waiting, ''))
    return out


# ------------------------------------------------------------- the context of a unit

def _filled(one, empty):
    return {key: value for key, value in one.items() if value not in ('', [], None) and value != empty.get(key) or key in ('id', 'name', 'from', 'to')}


def _relations(held, present):
    """The relations between the people of a unit. One that starts or ends at an event is kept with it, for the translator to
    compare: files have no order in the story."""
    return [_filled(one, kn.RELATION) for one in held.relations if one['from'] in present and one['to'] in present]


def _hidden(held, events):
    """What must not be told in these events."""
    out = [{'about': one['id'], 'words': hidden['words'], 'why': hidden.get('why', '')} for one in held.characters for hidden in one['spoilers'] if set(hidden['events']) & events]
    return out + [{'about': name, 'words': [], 'why': '; '.join(held.events[name]['not_revealed_yet'])} for name in sorted(events) if held.events.get(name, {}).get('not_revealed_yet')]


def package(unit, records, translations, held, remembered, largest):
    """The sheet of a unit with only what it needs of everything else; the rules are named, not repeated."""
    out = batches.sheet(unit, records, translations, [_filled(term, kn.TERM) for term in held.terms if term['translation'] and term['state'] in ('approved', 'proposed')], largest)
    own = unit['records']
    present, events = {record['speaker']['person'] for record in own} - {''}, {record['event'] for record in own if record['event'].endswith('.rsc')}
    for number, scene in enumerate(out['scenes']):
        inside = {entry['id'] for entry in out['entries'] if entry['scene'] == number}
        scene['speakers'] = sorted({record['speaker']['person'] for record in own if record['id'] in inside} - {''})
    offers = {record['id']: remembered.find(record) for record in own if record['state'] in cat.OPEN}
    route = people.route(own[0]['event'])
    out['context'] = {
        'read_first': ['localization/pt-BR/context/' + name for name in RULES], 'route_of': people.PROTAGONISTS.get(route, ''),
        'who_speaks_to_whom': 'with two speakers in a scene each one probably speaks to the other; the files do not prove it',
        'people': [_filled(one, kn.CHARACTER) for one in held.characters if one['id'] in present], 'relations': _relations(held, present),
        'decisions': [_filled({key: one[key] for key in ('id', 'topic', 'decision', 'exceptions', 'avoid')}, {}) for one in held.decisions
                      if one['state'] == 'approved' and any(kn.reaches(one, record, held) for record in own)],
        'must_not_reveal': _hidden(held, events), 'story': {name: _filled(held.events[name], kn.EVENT) for name in sorted(events) if name in held.events},
        'shown_in_other_batches': {record['id']: planner.also_in(record) for record in own if planner.also_in(record)},
        'translated_before': {name: found for name, found in offers.items() if found}}
    out['context'] = {key: value for key, value in out['context'].items() if value}
    out['estimated_tokens'] = len(json.dumps(out, ensure_ascii=False)) // int(batches.CHARACTERS_A_TOKEN)
    return out


# ------------------------------------------------------------------------ the notes

def note(journal, kind, text):
    if kind not in NOTES:
        raise kn.KnowledgeError('a note is one of ' + ', '.join(NOTES))
    if text not in journal['notes'][kind]:
        journal['notes'][kind].append(text)


def context_markdown(total, held, open_reviews):
    """CONTEXT.md: where the whole translation stands."""
    lines = ['# Situação da tradução', '', 'Gerado por `ptbr.py handoff`. Não edite à mão. As regras estão em [TRANSLATION_GUIDE.md](TRANSLATION_GUIDE.md).', '',
             'Objetivo: traduzir 13 Sentinels: Aegis Rim para o português do Brasil em exatamente cinco lotes.', '',
             'Corpus `%s`, glossário `%s`: %d termos decididos, %d decisões aprovadas, %d itens na fila de revisão.' % (
                 total['corpus'], total['glossary'], sum(term['state'] == 'approved' for term in held.terms), sum(one['state'] == 'approved' for one in held.decisions), open_reviews), '',
             '| Lote | Conteúdo | Situação | Traduzido | Revisado | Validado | Próxima unidade |', '| --- | --- | --- | ---: | ---: | ---: | --- |']
    lines += ['| %s | %s | %s | %.2f%% | %.2f%% | %.2f%% | %s |' % (row['id'], row['title'], row['state'], *(planner.percent(row, state) for state in ('translated', 'reviewed', 'validated')),
                                                                  row['next_unit'] or 'nenhuma') for row in total['batches']]
    return '\n'.join(lines) + '\n'


def handoff_markdown(journal, unit, wrong, waiting, records, held):
    """SESSION_HANDOFF.md: what a session without any memory of this one needs to go on."""
    lines = ['# Passagem para a próxima sessão', '', 'Gerado por `ptbr.py handoff`. Não edite à mão; as notas entram com `ptbr.py handoff TIPO "texto"`.', '',
             '1. Leia [CONTEXT.md](CONTEXT.md) e [TRANSLATION_GUIDE.md](TRANSLATION_GUIDE.md).', '2. Rode `python tools/localization/ptbr.py resume`: ele confere o progresso real.',
             '3. Rode `python tools/localization/ptbr.py batch next`: ele prepara a unidade e o contexto dela.', '',
             '- Lote: %s' % (unit['batch'] if unit else 'nenhum em aberto'), '- Unidade em aberto: %s' % ((journal['active'] or {}).get('unit') or 'nenhuma'),
             '- Última unidade concluída: %s' % (journal['done'][-1] if journal['done'] else 'nenhuma'), '- Próxima unidade: %s' % (unit['id'] if unit else 'nenhuma'),
             '- Corpus: `%s`; glossário: `%s`' % (journal['corpus'], journal['glossary'])]
    if unit:
        names = sorted({people.NAMES[r['speaker']['person']] for r in unit['records'] if r['speaker']['person']})
        events = sorted({r['event'] for r in unit['records'] if r['event'].endswith('.rsc')})
        left = sum(r['state'] in cat.OPEN for r in unit['records'])
        lines += ['- Faltam %d de %d textos nesta unidade' % (left, len(unit['records'])), '- Personagens: %s' % (', '.join(names) or 'nenhum'), '- Eventos: %s' % (', '.join(events) or 'nenhum'),
                  '- Decisões que valem aqui: %s' % (', '.join(one['id'] for one in held.decisions if one['state'] == 'approved' and any(kn.reaches(one, r, held) for r in unit['records'])) or 'nenhuma')]
    for title, found in (('O registro e as traduções discordam', wrong), ('Folhas com textos que não entraram', ['%s: %s' % (name, why or '%d textos' % count) for name, count, why in waiting])):
        if found:
            lines += ['', '## ' + title, ''] + ['- ' + one for one in found[:MOST_NOTES]] + (['- e mais %d' % (len(found) - MOST_NOTES)] if len(found) > MOST_NOTES else [])
    for kind in NOTES:
        held_notes = journal['notes'][kind]
        if held_notes:
            lines += ['', '## ' + TITLES[kind], ''] + ['- ' + text for text in held_notes[-MOST_NOTES:]] + (
                ['- %d mais antigas em PROGRESS.json' % (len(held_notes) - MOST_NOTES)] if len(held_notes) > MOST_NOTES else [])
    return '\n'.join(lines) + '\n'
