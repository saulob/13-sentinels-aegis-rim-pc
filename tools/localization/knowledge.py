"""What the translation knows and has decided, in localization/<tag>/context: glossary, characters and how they address each
other, decisions and story. The JSON files are the only source; the Markdown ones of GENERATED are written from them."""
import functools
import hashlib
import json
import re
from collections import Counter
from pathlib import Path

import catalog as cat
import people
import planner

GLOSSARY, CHARACTERS, DECISIONS, STORY = 'GLOSSARY.json', 'CHARACTERS.json', 'DECISIONS.json', 'STORY.json'
LISTS = {GLOSSARY: 'terms', CHARACTERS: 'characters', DECISIONS: 'decisions', STORY: 'events'}
WRITTEN = ('README.md', 'TRANSLATION_GUIDE.md', 'STYLE.md', 'TERMINOLOGY.md', 'SPOILER_RULES.md', 'STORY_CONTEXT.md', 'CONTINUITY.md', 'QUALITY_CHECKLIST.md')
GENERATED = ('GLOSSARY.md', 'CHARACTERS.md', 'RELATIONSHIPS.md', 'DECISIONS.md', 'TIMELINE.md')
KEPT = '.last'  # the last file that was whole, for a computer that stops in the middle

TERM = {'id': '', 'source': '', 'japanese': '', 'translation': '', 'category': '', 'gender': '', 'singular': '', 'plural': '', 'capitalization': '', 'abbreviation': '',
        'context': '', 'related': [], 'allowed': [], 'forbidden': [], 'restrictions': '', 'state': 'candidate', 'why': '', 'batch': 'PTBR-T01', 'depends_on': [], 'revisions': []}
TERM_STATES = ('candidate', 'proposed', 'approved', 'rejected', 'replaced')
TERM_CATEGORIES = ('character', 'nickname', 'place', 'school', 'organization', 'technology', 'weapon', 'sentinel', 'enemy', 'skill', 'objective', 'system', 'science', 'time',
                   'story', 'interface', 'command')
CHARACTER = {'id': '', 'name': '', 'kind': 'secondary', 'batch': '', 'nicknames': [], 'identities': [], 'era': [], 'context': [], 'personality': [], 'speech': [], 'vocabulary': [],
             'formality': [], 'mannerisms': [], 'emotions': [], 'over_time': [], 'knowledge': [], 'spoilers': [], 'decisions': []}
CLAIMS = ('nicknames', 'identities', 'era', 'context', 'personality', 'speech', 'vocabulary', 'formality', 'mannerisms', 'emotions', 'over_time', 'knowledge')
RELATION = {'from': '', 'to': '', 'kind': '', 'treatment': '', 'avoid': [], 'since': '', 'until': '', 'spoiler': False, 'evidence': [], 'decision': ''}
RELATION_KINDS = ('friendship', 'intimacy', 'rivalry', 'hierarchy', 'romance', 'family', 'strangers', 'hidden identity', 'other')
DECISION = {'id': '', 'topic': '', 'decision': '', 'why': '', 'context': '', 'exceptions': '', 'records': [], 'terms': [], 'characters': [], 'events': [], 'avoid': [], 'batch': '',
            'state': 'proposed', 'seal': '', 'revisions': []}
DECISION_STATES = ('proposed', 'approved', 'replaced')
EVENT = {'summary': '', 'timeline': '', 'narrative_order': None, 'chronological_order': None, 'requires': [], 'before': [], 'after': [], 'choices': [], 'branches': [],
         'known_by_characters': [], 'known_by_player': [], 'not_revealed_yet': [], 'ambiguous': '', 'evidence': []}


class KnowledgeError(cat.CatalogError):
    pass


def _whole(path, name):
    held = cat.read_json(path)
    if not isinstance(held, dict) or held.get('format') != 1:
        raise cat.CatalogError('%s is not a file of format 1' % name)
    if name in LISTS and not isinstance(held.get(LISTS[name]), dict if name == STORY else list):
        raise cat.CatalogError('%s has no %s' % (name, LISTS[name]))
    return held


def read_kept(folder, name):
    """(the file, 'whole', 'recovered' or 'absent'): one that cannot be read gives way to the last whole one, never to an
    empty one."""
    file, last = Path(folder) / name, Path(folder) / KEPT / name
    if not file.is_file() and not last.is_file():
        return None, 'absent'
    try:
        return _whole(file, name), 'whole'
    except (cat.CatalogError, OSError) as error:
        try:
            return _whole(last, name), 'recovered'
        except (cat.CatalogError, OSError):
            raise KnowledgeError('%s cannot be read and no earlier one is left: %s' % (name, error)) from error


def write_kept(folder, name, value):
    """The new file, with the one before it kept when that one was whole."""
    file = Path(folder) / name
    try:
        if file.is_file() and _whole(file, name) != value:
            cat.write_bytes(Path(folder) / KEPT / name, file.read_bytes())
    except (cat.CatalogError, OSError):
        pass  # a broken file is not worth keeping
    cat.write_json(file, value)


class Knowledge:
    """The four files, each with every field."""

    def __init__(self, folder):
        self.folder, self.recovered = Path(folder), []
        held = {}
        for name in LISTS:
            held[name], how = read_kept(folder, name)
            if how == 'recovered':
                self.recovered.append(name)
        def filled(name, fields):
            return [dict(json.loads(json.dumps(fields)), **one) for one in (held[name] or {}).get(LISTS[name], [])]
        self.terms, self.characters, self.decisions = filled(GLOSSARY, TERM), filled(CHARACTERS, CHARACTER), filled(DECISIONS, DECISION)
        self.relations = [dict(json.loads(json.dumps(RELATION)), **one) for one in (held[CHARACTERS] or {}).get('relationships', [])]
        self.events = {name: dict(json.loads(json.dumps(EVENT)), **one) for name, one in (held[STORY] or {}).get('events', {}).items()}

    def _files(self):
        def short(one, fields, keep):
            return {key: value for key, value in one.items() if key in keep or value != fields.get(key)}
        return {GLOSSARY: {'format': 1, 'terms': [short(one, TERM, ('id', 'source', 'translation', 'category', 'state')) for one in self.terms]},
                CHARACTERS: {'format': 1, 'characters': [short(one, CHARACTER, ('id', 'name', 'kind')) for one in self.characters],
                             'relationships': [short(one, RELATION, ('from', 'to', 'kind')) for one in self.relations]},
                DECISIONS: {'format': 1, 'decisions': [short(one, DECISION, ('id', 'topic', 'decision', 'why', 'state', 'batch')) for one in self.decisions]},
                STORY: {'format': 1, 'events': {name: short(one, EVENT, ()) for name, one in sorted(self.events.items())}}}

    def save(self):
        for name, value in self._files().items():
            write_kept(self.folder, name, value)

    def glossary_version(self):
        """Changes with every decided term, and with nothing else."""
        decided = [[one[key] for key in ('id', 'source', 'translation', 'state', 'allowed', 'forbidden', 'gender', 'plural')] for one in self.terms if one['state'] != 'candidate']
        return digest(sorted(decided))[:12]


def digest(value):
    return hashlib.sha256(json.dumps(value, ensure_ascii=False, sort_keys=True).encode('utf-8')).hexdigest()


# ------------------------------------------------------------------------- terms

@functools.lru_cache(maxsize=65536)
def _flat(text):
    return ' '.join(text.lower().split())


@functools.lru_cache(maxsize=65536)
def _whole_words(term):
    return re.compile(r'(?<!\w)%s(?!\w)' % re.escape(term))


def mentions(term, text):
    """Whether a text has a term as whole words, in any case and also over a line break."""
    term, text = _flat(term or ''), _flat(text)
    return bool(term) and term in text and _whole_words(term).search(text) is not None


def affected(term, records):
    """The ids of the texts a term is in, for a change of its translation."""
    return sorted(name for name, record in records.items() if any(mentions(form, record['source']) for form in {term['source'], term['source'] + 's'}))


def candidates(records, terms):
    """[{source, category, count, batches, records}] of names and repeated capitalized words that the glossary lacks. Only
    a suggestion: nothing of this is a decision, and the texts stay in the cache."""
    known, found = {term['source'].lower() for term in terms}, {}
    tables = {'charaname': 'character', 'stagename': 'place', 'weaponname': 'weapon', 'metaskillname': 'skill', 'unitinfotext': 'sentinel', 'cloudfixname': 'story'}
    capitals = re.compile(r'(?<![.!?\u2026"\u201c] )(?<!^)(?<!\n)\b[A-Z][\w\'-]+(?: (?:of |the )?[A-Z][\w\'-]+)*')
    for record in records.values():
        kind = tables.get(cat.stem(record['table']))
        names = [record['source']] if kind and len(record['source']) <= 40 and '\n' not in record['source'] else []
        for name, category in [(name, kind) for name in names] + [(name, '') for name in capitals.findall(record['source'])]:
            if name.lower() in known or len(name) < 3:
                continue
            one = found.setdefault(name, {'source': name, 'category': '', 'count': 0, 'batches': set(), 'records': []})
            one['category'] = one['category'] or category
            one['count'] += 1
            one['batches'].add(planner.owner(record))
            one['records'] = (one['records'] + [record['id']])[:3]
    kept = [dict(one, batches=sorted(one['batches'])) for one in found.values() if one['category'] or one['count'] >= 5]
    return sorted(kept, key=lambda one: (-one['count'], one['source']))


# --------------------------------------------------------------------- decisions

def seal(one):
    return digest([one['topic'], one['decision'], one['exceptions'], one['avoid']])[:12]


def find(items, name, what):
    held = next((one for one in items if one['id'] == name), None)
    if held is None:
        raise KnowledgeError('there is no %s %s' % (what, name))
    return held


def approve(one):
    """A decision or term that holds from now on; it needs its reason."""
    if not one['why'].strip():
        raise KnowledgeError('%s is approved with a reason or not at all' % one['id'])
    if 'translation' in one and not one['translation'].strip():
        raise KnowledgeError('%s has no translation to approve' % one['id'])
    one['state'] = 'approved'
    if 'seal' in one:
        one['seal'] = seal(one)


def revise(one, key, new, why, batch):
    """Another decision or translation in place of an approved one, which stays in `revisions` with the reason of the change."""
    if not (why or '').strip():
        raise KnowledgeError('%s was decided before: say why it changes' % one['id'])
    if new == one[key]:
        raise KnowledgeError('%s already says that' % one['id'])
    one['revisions'].append({'was': one[key], 'why_then': one['why'], 'why_changed': why, 'batch': batch})
    one[key], one['why'] = new, why
    if 'seal' in one and one['state'] == 'approved':
        one['seal'] = seal(one)


def reaches(decision, record, held):
    """Whether a decision is about a text."""
    if record['id'] in decision['records'] or record['event'] in decision['events'] or record['speaker']['person'] in decision['characters'] and record['speaker']['person']:
        return True
    return any(mentions(term['source'], record['source']) for term in held.terms if term['id'] in decision['terms'])


# ------------------------------------------------------------------------ checks

def _circles(terms):
    needs = {term['id']: tuple(term['depends_on']) for term in terms}
    return planner._circle(needs)


def _claims(one):
    return [(field, claim) for field in CLAIMS for claim in one[field]]


def _of_characters(held, problem):
    names = {one['id'] for one in held.characters}
    for name, count in Counter(one['id'] for one in held.characters).items():
        if count > 1:
            problem('%s has %d sheets' % (name, count))
    for name in people.PROTAGONISTS:
        if name not in names:
            problem('%s has no sheet' % people.PROTAGONISTS[name])
    for one in held.characters:
        for field, claim in _claims(one):
            if not isinstance(claim, dict) or not str(claim.get('text', '')).strip() or not claim.get('evidence'):
                problem('%s: %s without evidence' % (one['id'], field))
        for hidden in one['spoilers']:
            if not isinstance(hidden, dict) or not hidden.get('words') or not hidden.get('events'):
                problem('%s: a hidden fact needs its words and the events they must not appear in' % one['id'])
    for one in held.relations:
        who = '%s to %s' % (one['from'], one['to'])
        if one['from'] not in names or one['to'] not in names:
            problem('%s: somebody without a sheet' % who)
        if one['kind'] not in RELATION_KINDS:
            problem('%s: %s is no kind of relation' % (who, one['kind']))
        if not one['evidence']:
            problem('%s: a relation without evidence' % who)
    for (first, second, since), count in Counter((one['from'], one['to'], one['since']) for one in held.relations).items():
        if count > 1:
            problem('%s to %s: %d relations from the same event on' % (first, second, count))


def _of_terms(held, problem):
    names = Counter(one['id'] for one in held.terms)
    for one in held.terms:
        name = one['id'] or one['source']
        if names[one['id']] > 1 or not one['id']:
            problem('%s: a term needs an id of its own' % name)
        if one['category'] not in TERM_CATEGORIES or one['state'] not in TERM_STATES or one['batch'] not in planner.IDS:
            problem('%s: an unknown category, state or batch' % name)
        if one['state'] == 'approved' and not (one['translation'].strip() and one['why'].strip()):
            problem('%s: approved without a translation or a reason' % name)
        if one['translation'] and one['translation'].lower() in [word.lower() for word in one['forbidden']]:
            problem('%s: its translation is forbidden' % name)
        for other in one['related'] + one['depends_on']:
            if other not in names:
                problem('%s: there is no term %s' % (name, other))
        if one['gender'] not in ('', 'f', 'm', 'both'):
            problem('%s: the gender is f, m or both' % name)
    if _circles(held.terms):
        problem('%s depends on itself' % _circles(held.terms))
    for (source, about), count in Counter((one['source'].lower(), one['context']) for one in held.terms if one['state'] in ('approved', 'proposed')).items():
        if count > 1:
            problem('"%s" is decided %d times for the same use' % (source, count))


def _of_decisions(held, problem):
    names = Counter(one['id'] for one in held.decisions)
    for one in held.decisions:
        if names[one['id']] > 1 or not one['id']:
            problem('%s: a decision needs an id of its own' % one['id'])
        if one['state'] not in DECISION_STATES or one['batch'] not in planner.IDS:
            problem('%s: an unknown state or batch' % one['id'])
        if one['state'] == 'approved' and one['seal'] != seal(one):
            problem('%s was changed without a reason: use ptbr.py continuity revise' % one['id'])
        if any(not change.get('why_changed') for change in one['revisions']):
            problem('%s has a change without a reason' % one['id'])
    held_now = [one for one in held.decisions if one['state'] == 'approved']
    for index, one in enumerate(held_now):
        for other in held_now[index + 1:]:
            if one['topic'].strip().lower() == other['topic'].strip().lower() and one['decision'] != other['decision'] and _same_reach(one, other):
                problem('%s and %s decide "%s" in different ways' % (one['id'], other['id'], one['topic']))


def _same_reach(one, other):
    """Two decisions about different texts, terms, people or events do not contradict each other."""
    for key in ('records', 'terms', 'characters', 'events'):
        if one[key] and other[key] and not set(one[key]) & set(other[key]):
            return False
    return True


def _of_story(held, events, problem):
    for name, one in held.events.items():
        if events is not None and name not in events:
            problem('%s is no event of the game' % name)
        if any(value != EVENT[key] for key, value in one.items() if key not in ('evidence', 'ambiguous')) and not one['evidence']:
            problem('%s: told without evidence' % name)
        for other in one['requires'] + one['before'] + one['after']:
            if events is not None and other not in events:
                problem('%s: %s is no event of the game' % (name, other))
    circle = planner._circle({name: tuple(one['requires']) for name, one in held.events.items()})
    if circle:
        problem('%s requires itself' % circle)


def problems(held, events=None):
    """What contradicts itself or is claimed without evidence."""
    found = []
    _of_terms(held, found.append)
    _of_characters(held, found.append)
    _of_decisions(held, found.append)
    _of_story(held, events, found.append)
    return found


# ---------------------------------------------------------------------- Markdown

def _head(title, source):
    return ['# ' + title, '', 'Gerado de `%s` pelo comando `ptbr.py continuity --write`. Não edite à mão.' % source, '']


def _cell(text):
    return str(text).replace('|', '/').replace('\n', ' ')


def _facts(one):
    lines = []
    for field, title in zip(CLAIMS, ('Apelidos', 'Identidades relacionadas', 'Época', 'Contexto', 'Personalidade', 'Maneira de falar', 'Vocabulário', 'Formalidade', 'Maneirismos',
                                     'Estado emocional', 'Mudanças na história', 'O que sabe em cada evento')):
        lines += ['- **%s%s:** %s (%s)' % (title, ', spoiler' if claim.get('spoiler') else '', claim['text'], ', '.join(claim['evidence'])) for claim in one[field]]
    return lines


def markdown(held, events=None):
    """{name: text} of the generated files. `events` are the game's own, {script: {year, stage}}."""
    out, names = {}, {one['id']: one['name'] for one in held.characters}
    rows = ['| Termo | Tradução | Categoria | Estado | Gênero | Proibidas | Lote |', '| --- | --- | --- | --- | --- | --- | --- |']
    rows += ['| %s |' % ' | '.join(_cell(value) for value in (one['source'], one['translation'] or '—', one['category'], one['state'], one['gender'] or '—', ', '.join(one['forbidden']) or '—',
                                                              one['batch'])) for one in sorted(held.terms, key=lambda one: one['source'].lower())]
    out['GLOSSARY.md'] = _head('Glossário', GLOSSARY) + ['Versão `%s`.' % held.glossary_version(), ''] + rows
    lines = _head('Personagens', CHARACTERS) + ['Uma ficha sem linhas ainda não tem nada comprovado. Cada afirmação traz a evidência.']
    for one in held.characters:
        lines += ['', '## ' + one['name'], '', '`%s`, %s%s' % (one['id'], 'protagonista' if one['kind'] == 'protagonist' else 'secundário', ', rota em ' + one['batch'] if one['batch'] else '')]
        lines += ([''] + _facts(one) if _facts(one) else []) + (['', 'Decisões: ' + ', '.join(one['decisions'])] if one['decisions'] else [])
    out['CHARACTERS.md'] = lines
    rows = ['- %s → %s, a partir de `%s`%s: %s; tratamento: %s%s (%s)' % (
        names.get(one['from'], one['from']), names.get(one['to'], one['to']), one['since'] or 'sempre', ' até `%s`' % one['until'] if one['until'] else '', one['kind'],
        one['treatment'] or 'a decidir', ', spoiler' if one['spoiler'] else '', ', '.join(one['evidence'])) for one in held.relations]
    out['RELATIONSHIPS.md'] = _head('Relacionamentos', CHARACTERS) + ['A relação vale só no sentido indicado e só a partir do evento indicado.', ''] + (rows or ['Nenhuma relação registrada ainda.'])
    lines = _head('Decisões', DECISIONS)
    for one in held.decisions:
        lines += ['## %s: %s' % (one['id'], one['topic']), '', '%s (%s, %s)' % (one['decision'], one['state'], one['batch']), '', 'Motivo: ' + (one['why'] or 'não registrado')]
        lines += ['', 'Exceções: ' + one['exceptions']] if one['exceptions'] else []
        lines += ['', 'Antes: %s. Mudou porque: %s (%s)' % (one['revisions'][-1]['was'], one['revisions'][-1]['why_changed'], one['revisions'][-1]['batch'])] if one['revisions'] else []
        lines.append('')
    out['DECISIONS.md'] = lines if held.decisions else lines + ['Nenhuma decisão registrada ainda.']
    out['TIMELINE.md'] = _timeline(held, events or {})
    return {name: '\n'.join(lines).rstrip('\n') + '\n' for name, lines in out.items()}


def _timeline(held, events):
    lines = _head('Cronologia', 'STORY.json` e das listas do jogo, `saveplacelist.bin` e `roundlist.bin') + [
        '**Contém spoilers.** O ano e o número do local vêm do próprio jogo. A ordem dos arquivos não é a ordem da história.', '',
        '| Rota | Evento | Ano | Local | Ordem narrativa | Ordem cronológica | Exige |', '| --- | --- | ---: | ---: | ---: | ---: | --- |']
    def shown(value):
        return '?' if value is None else value
    order = {name: index for index, name in enumerate(list(people.PROTAGONISTS) + [people.ENDING, ''])}
    for name in sorted(set(events) | set(held.events), key=lambda name: (order[people.route(name)], name)):
        own, noted = events.get(name, {}), held.events.get(name, EVENT)
        lines.append('| %s | %s | %s | %s | %s | %s | %s |' % (people.PROTAGONISTS.get(people.route(name), people.route(name) or '?'), name.rsplit('/', 1)[-1][:-4], shown(own.get('year')),
                                                             shown(own.get('stage')), shown(noted['narrative_order']), shown(noted['chronological_order']), ', '.join(noted['requires']) or '—'))
    return lines


def write_markdown(held, folder, events=None):
    for name, text in markdown(held, events).items():
        cat.write_bytes(Path(folder) / name, text.encode('utf-8'))
