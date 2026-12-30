"""LINKS.json: the texts of other editions somebody read next to the English one, and the texts only one edition has with
their translation. Neither holds a text of the game."""
from collections import Counter, defaultdict

import catalog as cat
import context
import markup

FILE = 'LINKS.json'
APPLIED, KEPT, PENDING, REJECTED, UNLINKED = 'translated', 'kept as it is', 'of a later batch', 'refused by the port', 'without a link'
STATES = (APPLIED, KEPT, PENDING, REJECTED, UNLINKED)


def table_of_version(table, records):
    """As TableOfVersion of launcher/localization/text_corpus.cpp: a table's links for the version with so many records."""
    return '%s@%d' % (table, records)


def read(path):
    """{language: {'links': {table: {its id: English id}}, 'own': {table: {its id: {text, batch, why}}}}}"""
    if not path.is_file():
        return {}
    held = cat.read_json(path)
    if held.get('format') != 1 or not isinstance(held.get('languages'), dict):
        raise cat.CatalogError('%s is not a list of links' % path.name)
    for language, one in held['languages'].items():
        for table, entries in one['own'].items():
            for name, entry in entries.items():
                if set(entry) != {'text', 'batch', 'why'} or not entry['why']:
                    raise cat.CatalogError('%s: %s of %s lacks its batch or its reason' % (path.name, name, language))
                if name in one['links'].get(table, {}):
                    raise cat.CatalogError('%s: %s of %s is linked and translated by itself' % (path.name, name, language))
    return held['languages']


def merge(links, refused, held):
    """Adds what was read to the proven links. A read link never replaces a proven one: two that differ are a conflict."""
    for language, one in held.items():
        for table, entries in one['links'].items():
            if '@' in table:
                continue
            for name, english in entries.items():
                proven = links[language][table].get(name)
                if proven and proven[1] in context.PROVEN and proven[0] != english:
                    refused.append(('', language, table, name, context.CONFLICTING))
                else:
                    links[language][table][name] = proven if proven and proven[1] in context.PROVEN else (english, context.READ)
        for table, entries in one['own'].items():
            for name, entry in entries.items():
                links[language][table][name] = name, context.OWN


def unlinked(scans, links, language):
    """The ids of a language's texts whose English text nobody knows."""
    found = set()
    for (_, spoken), one in scans.items():
        if spoken == language:
            for table, entry in one['tables'].items():
                known = links[language].get(table, {})
                found |= {name for name, text in zip(cat.ids(table, entry['records']), entry['records']) if text and known.get(name, ('', ''))[1] not in context.APPLIED}
    return sorted(found)


def refusal(native, text, drawable=None, english=False):
    """Why the port keeps the game's own text, by the rules of CheckText of launcher/localization/text_rules.cpp; empty when
    it does not."""
    def filled(one):
        return [value for value in markup.formats(one) if english or value != '%%']
    ways = {code: why for level, code, why in markup.check(native, text, drawable) if level == markup.ERROR}
    if filled(native) == filled(text):
        ways.pop('format', None)
    if not english and not (markup.unbalanced(markup.markup(text)) and not markup.unbalanced(markup.markup(native))) and not markup.stray(native, text):
        ways.pop('markup', None)
    return '; '.join(ways[code] for code in sorted(ways))


def takes(native, text, drawable=None):
    """Whether the port puts the text in the place of another edition's."""
    return not refusal(native, text, drawable)


def editions(scans, links, held, translations, batch_of, done, reference, drawable):
    """([{build, language, batch, texts, STATES...}], [(build, language, id, why)]): what the port shows of each edition, by
    the batch that owns the text, and what it refuses there. `done` are the batches whose texts are all decided and
    `drawable` tells for each edition whether its fonts have a character."""
    out, refused = [], []

    def state_of(pair, name, native, text):
        why = refusal(native, text, drawable.get(pair), pair[1] == reference)
        if why:
            refused.append(pair + (name, why))
        return REJECTED if why else APPLIED
    for (key, language), one in sorted(scans.items()):
        rows, pair = defaultdict(Counter), (key, language)
        for table, entry in one['tables'].items():
            own = held.get(language, {}).get('own', {}).get(table, {})
            here = held.get(language, {}).get('links', {}).get(table_of_version(table, len(entry['records'])), {})
            for name, native in zip(cat.ids(table, entry['records']), entry['records']):
                if not native:
                    continue
                if name in own:
                    batch, text = own[name]['batch'], own[name]['text']
                    state = state_of(pair, name, native, text) if text else KEPT if batch in done else PENDING
                else:
                    link = (name, context.OFFICIAL) if language == reference else (here[name], context.READ) if name in here else links[language].get(table, {}).get(name)
                    if not link or link[1] not in context.APPLIED:
                        rows[''][UNLINKED] += 1
                        continue
                    batch, found = batch_of.get(link[0], ''), translations.get(link[0])
                    if not found or found['state'] not in cat.SHOWN:
                        state = KEPT if found and found['state'] == 'ignored' else PENDING
                    else:
                        state = state_of(pair, link[0], native, found.get('builds', {}).get(key, found['text']))
                rows[batch][state] += 1
        out += [dict({'build': key, 'language': language, 'batch': batch, 'texts': sum(count.values())}, **{state: count[state] for state in STATES}) for batch, count in sorted(rows.items())]
    return out, sorted(set(refused))
