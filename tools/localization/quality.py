"""What can be told of a translation without reading it as a person does. A FAILURE is a broken rule; an ALERT is a place to look
at. Neither says that a translation is good, and nothing here changes a text."""
import re
from collections import Counter, defaultdict
from itertools import zip_longest

import catalog as cat
import knowledge as kn
import markup
import planner

FAILURE, ALERT = 'failure', 'alert'
REVIEW = 'REVIEW.json'
BY_HAND = 'by hand'
WORD = re.compile(r'[^\W\d_]+(?:-[^\W\d_]+)*')
# Words that Brazilian Portuguese only has with an accent.
WITHOUT_ACCENT = re.compile(r'\b(?:nao|voce|voces|tambem|entao|alguem|ninguem|sao|estao|porem|atraves|possivel|impossivel|dificil|facil|unico|proximo|ultimo|numero|codigo|historia|memoria|'
                            r'inicio|media|misterio|necessario|robo|ja|la|ate|apos|tres|mes|pais|alem|\w{2,}(?:cao|coes|soes))\b', re.IGNORECASE)
AMBIGUOUS_WITHOUT = {'la', 'pais', 'media', 'inicio'}  # words of their own too
EUROPEAN = re.compile(r'\b(?:ecrã|telemóvel|utilizador(?:es)?|ficheiros?|autocarro|facto|acção|acções|direcção|óptimo|contacto|equipa|rapariga|connosco|'
                      r'(?:estou|estás|está|estamos|estão) a \w{2,}[aei]r)\b', re.IGNORECASE)
ARTICLES = {'f': ('o', 'os', 'um', 'do', 'no', 'ao', 'pelo', 'este', 'esse', 'aquele', 'meu', 'seu'), 'm': ('as', 'uma', 'da', 'na', 'à', 'pela', 'esta', 'essa', 'aquela', 'minha', 'sua')}
OPEN_PAIRS = (('(', ')'), ('“', '”'), ('[', ']'))
CHOICE = '\uff1e'
CAPTION = re.compile(r'<.*>', re.S)
KEPT_WORDS = 3  # an equal text of more words than this was not translated


def _words(text):
    return WORD.findall(markup.visible(text))


def _of_words(source, text):
    """Problems of the words alone."""
    mine, its = _words(text), _words(source)
    if text == source and len(its) > KEPT_WORDS and any(word.islower() for word in its):
        yield FAILURE, 'untranslated', 'the text is still the original'
    elif text == source and any(word.islower() and len(word) > 3 for word in its):
        yield ALERT, 'untranslated', 'the text is still the original'
    for found in WITHOUT_ACCENT.findall(markup.visible(text)):
        if found.lower() not in AMBIGUOUS_WITHOUT:
            yield ALERT, 'accent', 'a word without its accent: ' + found
    european = EUROPEAN.search(markup.visible(text))
    if european:
        yield ALERT, 'european', 'European Portuguese: ' + european.group(0)
    if len(its) > 5 and len(mine) * 3 < len(its):
        yield ALERT, 'cut', '%d words for %d' % (len(mine), len(its))
    elif re.search(r'[.!?\u2026"\u201d]\s*$', markup.visible(source)) and mine and not re.search(r'[.!?\u2026"\u201d)]\s*$', markup.visible(text)):
        yield ALERT, 'cut', 'the original ends with a mark and the translation does not'
    if any(text.count(first) != text.count(last) for first, last in OPEN_PAIRS if source.count(first) == source.count(last)):
        yield ALERT, 'cut', 'a bracket or a quote is left open'


def _caption_marks(text):
    """The marks of a caption, with an opening one put back where the game's own text lacks it."""
    found, depth = [], 0
    for mark in re.findall('[<>*]', text):
        if mark == '>' and not depth:
            found.append('<')
            depth += 1
        depth += (mark == '<') - (mark == '>')
        found.append(mark)
    return found


def _of_marks(record, text):
    """What a menu or a caption loses with a mark of its layout."""
    source = record['source']
    if source.count(CHOICE) != text.count(CHOICE):
        yield FAILURE, 'choices', 'the original offers %d choices and the translation %d' % (source.count(CHOICE), text.count(CHOICE))
    if CAPTION.match(source) and _caption_marks(source) != re.findall('[<>*]', text):
        yield FAILURE, 'caption', 'the marks of the caption are not those of the original'


def _of_terms(record, text, terms):
    source = record['source']
    for term in terms:
        many = kn.mentions(term['source'] + 's', source)
        if not many and not kn.mentions(term['source'], source):
            continue
        for word in term['forbidden']:
            if kn.mentions(word, text):
                yield FAILURE, 'forbidden', '%s: "%s" is not to be used' % (term['id'], word)
        forms = [form for form in [term['translation'], term['singular'], term['plural'], term['abbreviation']] + term['allowed'] if form]
        if many and term['translation'] == term['source']:
            forms.append(term['translation'] + 's')
        if not any(kn.mentions(form, text) for form in forms):
            yield ALERT, 'name' if term['category'] in ('character', 'nickname', 'place') else 'term', '%s: "%s" is not there' % (term['id'], term['translation'])
            continue
        if many and term['plural'] and term['plural'] != term['translation'] and not kn.mentions(term['plural'], text):
            yield ALERT, 'number', '%s: the original has the plural' % term['id']
        wrong = '|'.join(ARTICLES.get(term['gender'], ()))
        if wrong and re.search(r'(?<!\w)(?:%s) %s(?!\w)' % (wrong, re.escape(term['translation'].lower())), text.lower()):
            yield ALERT, 'gender', '%s: an article of the other gender' % term['id']


def _of_people(record, text, held, listeners):
    """The way of address, where a scene has exactly two speakers and their relation is written down."""
    speaker = record['speaker']['person']
    others = listeners.get((record['event'], record['uses'][0]['function'] if record['uses'] else ''), set()) - {speaker}
    if speaker and len(others) == 1:
        for one in held.relations:
            if one['from'] == speaker and one['to'] in others:
                for word in one['avoid']:
                    if kn.mentions(word, text):
                        yield ALERT, 'treatment', '%s does not say "%s" to %s' % (speaker, word, one['to'])


def _of_decisions(record, text, held):
    for one in held.decisions:
        if one['state'] == 'approved' and one['avoid'] and kn.reaches(one, record, held):
            for word in one['avoid']:
                if kn.mentions(word, text):
                    yield FAILURE, 'decision', '%s: "%s" is not to be used' % (one['id'], word)
    for one in held.characters:
        for hidden in one['spoilers']:
            if record['event'] in hidden['events']:
                for word in hidden['words']:
                    if kn.mentions(word, text) and not kn.mentions(word, record['source']):
                        yield FAILURE, 'spoiler', '%s is told too early: "%s"' % (one['id'], word)


def _listeners(records):
    found = defaultdict(set)
    for record in records.values():
        if record['speaker']['person'] and record['uses']:
            found[record['event'], record['uses'][0]['function']].add(record['speaker']['person'])
    return found


def _together(records, texts):
    """Problems that only show between texts."""
    same_source, same_text = defaultdict(lambda: defaultdict(list)), defaultdict(set)
    for name, text in texts.items():
        record = records[name]
        same_source[record['source'], record['speaker']['person'], record['subcategory'], record['year']][text].append(name)
        if len(_words(text)) > KEPT_WORDS:
            same_text[text].add(record['source'])
    for found in same_source.values():
        if len(found) > 1:
            for name in (name for names in found.values() for name in names):
                yield name, ALERT, 'contradictory', 'the same words of the same speaker have %d translations' % len(found)
    for name, text in texts.items():
        if len(same_text.get(text, ())) > 1:
            yield name, ALERT, 'same text', '%d different originals have this translation' % len(same_text[text])


SIZES = (('width', 'wider than every line'), ('lines', 'more lines than every text'), ('bytes', 'longer than every text'))


def size(text, widths):
    """(the widest line, the lines, the bytes) of a text."""
    return markup.width(text, widths), text.count('\n') + 1, len(text.encode('utf-8'))


def largest(records, widths, official=None):
    """{(table, subcategory): the largest of each size that the game itself shows there}, which is the most that is known to fit.
    'official' has the same of the game's own French, German, Italian and Spanish tables."""
    found = {(table, kind): tuple(sizes) for table, kinds in ((official or {}).get('places') or {}).items() for kind, sizes in kinds.items()}
    for record in records.values():
        place = record['table'], record['subcategory']
        found[place] = tuple(map(max, found.get(place, (0, 0, 0)), size(record['source'], widths)))
    return found


def shape(text, widths):
    """[the widest line of the text] once for each line it has."""
    return [markup.width(text, widths)] * (text.count('\n') + 1)


def wider(one, other):
    """Two lists by the number of lines, joined: the widest text of the game with at least so many lines."""
    return [max(pair) for pair in zip_longest(one, other, fillvalue=0)]


def shapes(records, widths, official=None):
    """{(table, subcategory): [the widest text with one line or more, with two or more, ...]}."""
    found = {(table, kind): list(held) for table, kinds in ((official or {}).get('shapes') or {}).items() for kind, held in kinds.items()}
    for record in records.values():
        place = record['table'], record['subcategory']
        found[place] = wider(found.get(place, []), shape(record['source'], widths))
    return found


SAME_LINES, FEWER_LINES, SEEN_LINES, UNSEEN_LINES = 'as many lines', 'fewer lines', 'more lines, as large as a text of the game there', 'larger than every text of the game there'


def layout(record, text, widths, seen):
    """How the lines of a translation stand to what the game shows in the same place. The game breaks a line that is too long
    and cuts none, so more lines only take more height."""
    lines, known = text.count('\n') + 1, seen[record['table'], record['subcategory']]
    if len(known) < lines or known[lines - 1] < markup.width(text, widths):
        return UNSEEN_LINES
    return SAME_LINES if lines == record['source'].count('\n') + 1 else FEWER_LINES if lines < record['source'].count('\n') + 1 else SEEN_LINES


def layouts(records, translations, widths, seen):
    """{layout: {subcategory: [ids]}} of every translation that is shown."""
    found = defaultdict(lambda: defaultdict(list))
    for entries in translations.values():
        for name, entry in sorted(entries.items()):
            if name in records and entry['state'] in cat.SHOWN:
                for text in {entry['text'], *entry.get('builds', {}).values()} - {''}:
                    found[layout(records[name], text, widths, seen)][records[name]['subcategory']].append(name)
    return {how: dict(sorted(kinds.items())) for how, kinds in sorted(found.items())}


def too_large(record, text, widths, most):
    """[(code, why)]: what is larger than anything the game shows in such a place. No box size is known, so none of it is proof."""
    known = most[record['table'], record['subcategory']]
    return [(code, what + ' of the game there; an estimate, not proof') for (code, what), own, fits in zip(SIZES, size(text, widths), known) if own > fits]


def findings(records, translations, held, drawable=None, widths=None, most=None, seen=None, everything=True):
    """[{id, level, code, detail}] in a fixed order. Without `everything` a text may belong to a version that is not here."""
    out, texts, listeners = [], {}, _listeners(records)
    terms = [term for term in held.terms if term['state'] == 'approved']
    for table, entries in sorted(translations.items()):
        for name, entry in sorted(entries.items()):
            if name not in records:
                if everything:
                    out.append({'id': name, 'level': FAILURE, 'code': 'orphan', 'detail': 'no text of the game has this id'})
                continue
            if entry['state'] == 'stale':
                out.append({'id': name, 'level': FAILURE, 'code': 'stale', 'detail': 'the original changed'})
            if entry['state'] not in cat.SHOWN:
                continue
            record = records[name]
            for text in [entry['text']] + list(entry.get('builds', {}).values()):
                found = [(FAILURE if level == markup.ERROR else ALERT, code, why) for level, code, why in markup.check(record['source'], text, drawable) if code != 'lines' or not seen]
                if text:
                    found += list(_of_words(record['source'], text)) + list(_of_marks(record, text)) + list(_of_terms(record, text, terms)) + list(_of_people(record, text, held, listeners)) + \
                        list(_of_decisions(record, text, held))
                if seen and text and layout(record, text, widths, seen) == UNSEEN_LINES:
                    found.append((ALERT, 'lines', '%d lines, %s; an estimate, not proof' % (text.count('\n') + 1, UNSEEN_LINES)))
                if widths and most:
                    found += [(ALERT, code, why) for code, why in too_large(record, text, widths, most)]
                out += [{'id': name, 'level': level, 'code': code, 'detail': why} for level, code, why in found]
            texts[name] = entry['text']
    out += [{'id': name, 'level': level, 'code': code, 'detail': why} for name, level, code, why in _together(records, texts)]
    unique = {(one['id'], one['code'], one['detail']): one for one in out}
    return [unique[key] for key in sorted(unique)]


# ------------------------------------------------------------------- the review queue

def queue(former, found, translations, records):
    """The queue with what was found now. A settled question stays settled until its basis changes; what a person put in
    stays until a person settles it."""
    before = {(one['id'], one['code'], one['detail']): one for one in (former or {}).get('items', [])}
    items, texts = [], {name: entry['text'] for entries in translations.values() for name, entry in entries.items()}
    for one in found:
        # What an answer was given on: another text or another finding opens the question again.
        basis, old = kn.digest([texts.get(one['id'], ''), one['code'], one['detail']])[:12], before.get((one['id'], one['code'], one['detail']), {})
        settled = old.get('state') == 'settled' and old.get('basis') == basis
        items.append(dict(one, basis=basis, state='settled' if settled else 'open', batch=planner.owner(records[one['id']]) if one['id'] in records else '',
                          **({'answer': old['answer']} if settled and old.get('answer') else {})))
    # The answers about a text that no version here has wait for the version that has it.
    items += [one for key, one in before.items() if key not in {(i['id'], i['code'], i['detail']) for i in items} and
              (one['code'] == BY_HAND or one['state'] == 'settled' and one['id'] not in records and one.get('basis') == kn.digest([texts.get(one['id']), one['code'], one['detail']])[:12])]
    order = {name: index for index, name in enumerate(planner.IDS)}
    items.sort(key=lambda one: (one['state'] != 'open', one['level'] != FAILURE, order.get(one['batch'], 9), one['code'], one['id'], one['detail']))
    return {'format': 1, 'items': items}


def settle(review, name, code, answer):
    if not (answer or '').strip():
        raise kn.KnowledgeError('a question is settled with an answer')
    chosen = [one for one in review['items'] if one['id'] == name and (not code or one['code'] == code) and one['state'] == 'open']
    if not chosen:
        raise kn.KnowledgeError('%s has no open question%s' % (name, ' of the kind ' + code if code else ''))
    for one in chosen:
        if one['level'] == FAILURE and one['code'] != BY_HAND:
            raise kn.KnowledgeError('%s: a broken rule is repaired, not settled: %s' % (name, one['detail']))
        one.update(state='settled', answer=answer)
    return len(chosen)


def ask(review, name, detail, batch):
    review['items'].append({'id': name, 'level': ALERT, 'code': BY_HAND, 'detail': detail, 'basis': '', 'state': 'open', 'batch': batch})


def counts(found):
    return dict(sorted(Counter('%s: %s' % (one['level'], one['code']) for one in found).items()))
