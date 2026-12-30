"""The translation memory: what was translated before, offered with the reasons to use it or not. Nothing here is ever put into
a translation by itself, equal words included."""
import re
from collections import Counter, defaultdict

import catalog as cat
import markup

SAME, ELSEWHERE, SIMILAR = 'the same words, speaker and kind', 'the same words in another context', 'similar words'
MOST_SIMILAR, LEAST_ALIKE = 2, 0.5
LETTERS = re.compile(r"[^\W\d_]+(?:['\u2019-][^\W\d_]+)*")


def _plain(text):
    return ' '.join(markup.visible(text).lower().split())


def _words(text):
    return frozenset(word for word in LETTERS.findall(_plain(text)) if len(word) > 3)


def differences(record, other):
    """What sets the context of two texts apart."""
    pairs = (('speaker', record['speaker']['person'], other['speaker']['person']), ('kind', record['subcategory'], other['subcategory']), ('year', record['year'], other['year']),
             ('manner', record['speaker']['manner'], other['speaker']['manner']), ('form', record['speaker']['form'], other['speaker']['form']))
    found = [name for name, mine, its in pairs if mine != its]
    if not record['speaker']['person'] and record['character']:
        found.append('speaker not known')
    return found


class Memory:
    def __init__(self, records, translations):
        self.records, self.held, self.exact, self.by_word = records, {}, defaultdict(list), defaultdict(set)
        for table, entries in translations.items():
            for name, entry in entries.items():
                if entry['state'] in cat.SHOWN and name in records:
                    self.held[name] = entry
                    self.exact[_plain(records[name]['source'])].append(name)
                    for word in _words(records[name]['source']):
                        self.by_word[word].add(name)

    def _offer(self, record, name, how):
        entry = self.held[name]
        return {'id': name, 'how': how, 'source': self.records[name]['source'], 'translation': entry['text'], 'state': entry['state'], 'differs_in': differences(record, self.records[name])}

    def find(self, record):
        """Earlier translations of a text's words, the most alike first; one is SAME only when nothing sets them apart."""
        same = [name for name in self.exact.get(_plain(record['source']), ()) if name != record['id']]
        offers = [self._offer(record, name, ELSEWHERE if differences(record, self.records[name]) else SAME) for name in same]
        return sorted(offers, key=lambda one: (one['how'] != SAME, -cat.STATES.index(one['state']), one['id'])) + self._similar(record, set(same))

    def _similar(self, record, without):
        mine = _words(record['source'])
        shared = Counter(name for word in mine if len(self.by_word.get(word, ())) < 400 for name in self.by_word.get(word, ()))
        alike = sorted(((count / len(mine | _words(self.records[name]['source'])), name) for name, count in shared.items() if name not in without and name != record['id']),
                       key=lambda one: (-one[0], one[1]))
        return [self._offer(record, name, SIMILAR) for share, name in alike[:MOST_SIMILAR] if share >= LEAST_ALIKE and len(mine) > 1]

    def several_senses(self):
        """{words: {translation: [ids]}} of equal words translated in more than one way."""
        out = {}
        for words, names in self.exact.items():
            texts = defaultdict(list)
            for name in names:
                texts[self.held[name]['text']].append(name)
            if len(texts) > 1:
                out[words] = dict(texts)
        return out
