"""Who says a text. Three things are kept apart: the actor a script puts on the stage, the person the voice recording is
named after, and the name the game shows. They may differ on purpose, and then all of them are kept."""
import re
from collections import Counter

from game import GameError, UtfTable

VOICES = 'sound/voice.acb'
PROVEN, LIKELY, AMBIGUOUS, UNKNOWN = 'proven', 'likely', 'ambiguous', 'unknown'
PROTAGONISTS = {
    'kurabe': 'Juro Kurabe', 'fuyusaka': 'Iori Fuyusaka', 'yakushiji': 'Megumi Yakushiji', 'sekigahara': 'Ei Sekigahara', 'gouto': 'Renya Gouto',
    'minami': 'Natsuno Minami', 'miura': 'Keitaro Miura', 'hijiyama': 'Takatoshi Hijiyama', 'ogata': 'Nenji Ogata', 'kisaragi': 'Tomi Kisaragi',
    'amiguchi': 'Shu Amiguchi', 'takamiya': 'Yuki Takamiya', 'shinonome': 'Ryoko Shinonome'}
OTHERS = {
    'morimura': 'Chihiro Morimura', 'shiba': 'Kyuta Shiba', 'izumi': 'Juro Izumi', 'ida': 'Tetsuya Ida', 'aiba': 'Erika Aiba', 'sawatari': 'Miwako Sawatari',
    'okino': 'Tsukasa Okino', 'shippo': 'Fluffy', 'bj': 'BJ', 'wajima': 'Takemi Wajima', 'douji': 'Kiriko Douji', 'tamao': 'Tamao Kurabe', 'inaba': 'Miyuki Inaba',
    'nozomu': 'Nozomu Yakushiji', 'onishi': 'Detective'}
NAMES = dict(PROTAGONISTS, **OTHERS)
ENDING = 'ending'
RADIO = 'battle radio'  # the kind of a text shown on the radio of a battle
# Other spellings of the voice files and the scripts.
ALIASES = {'takamya': 'takamiya', 'shipo': 'shippo', 'miuraai': 'miura', 'inabaai': 'inaba', 'chihiro': 'morimura', 'detective': 'onishi', 'ei': 'sekigahara', 'hiji': 'hijiyama',
           'kisaroid': 'kisaragi', 'tamaroid': 'tamao', '426izumi': 'izumi', 'bjmiura': 'bj', 'yakushiji-nozomu': 'nozomu', 'yankee_a': 'wajima'}
# The family names some scripts have in Japanese, as the game's own table of names has them.
JAPANESE = {'\u978d\u90e8\u7389\u7dd2': 'tamao', '\u7389\u7dd2': 'tamao', '\u978d\u90e8': 'kurabe', '\u51ac\u5742': 'fuyusaka', '\u85ac\u5e2b\u5bfa\u671b': 'nozomu',
            '\u85ac\u5e2b\u5bfa': 'yakushiji', '\u95a2\u30f6\u539f': 'sekigahara', '\u90f7\u767b': 'gouto', '\u5357\u5948\u6d25\u4e43': 'minami', '\u4e09\u6d66': 'miura',
            '\u6bd4\u6cbb\u5c71': 'hijiyama', '\u7dd2\u65b9': 'ogata', '\u5982\u6708': 'kisaragi', '\u7db2\u53e3': 'amiguchi', '\u9df9\u5bae': 'takamiya',
            '\u6771\u96f2': 'shinonome', '\u68ee\u6751': 'morimura', '\u548c\u6cc9': 'izumi', '\u4e95\u7530': 'ida', '\u76f8\u8449': 'aiba',
            '\u6ca2\u6e21': 'sawatari', '\u6c96\u91ce': 'okino'}
# People without a name of their own, by the start of their names in the voice files and the scripts.
ROLES = {'rikujo-manager': 'Track Team Manager', 'rikujo': 'Track Member', 'joshirikujo': 'Track Member', 'jinmonkan': 'Interrogator', 'newscaster': 'News Anchor', 'kurofuku': 'Black Suit',
         'kurohuku': 'Black Suit', 'keisatsu': 'Policeman', 'police': 'Policeman', 'reporter': 'Reporter', 'announcer': 'Announcer', 'danshikousei': 'a student (male voice)',
         'joshikousei': 'a student (female voice)', 'shikishima-term': 'a terminal'}
MANNERS = {'MN': 'thought', 'MN_READ': 'thought', 'COMM': 'radio', 'COMM2188': 'radio', 'TRANSCEIVER': 'radio', 'TEL': 'telephone', 'REC': 'recording', 'REC2188': 'recording', 'TV': 'television',
           'INABA_TV': 'television', 'BRAIN': 'inner voice', 'PC': 'computer', 'TERMINAL': 'computer', 'DROID': 'android', 'RADIO': 'radio', 'NAVI': 'vehicle', 'BIKE': 'vehicle', 'SHIPPO': 'speech'}
FORMS = {'kodomo': 'child', 'otona': 'adult', 'gakusei': 'student', 'seinen': 'young adult', '2188': '2188', '426': '426', 'droid': 'android'}
# A battle script names who is on the radio by number: inside a Sentinel, on foot or anywhere else.
PILOTS = ('ogata', 'gouto', 'kurabe', 'shinonome', 'fuyusaka', 'kisaragi', 'minami', 'miura', 'yakushiji', 'takamiya', 'amiguchi', 'sekigahara', 'hijiyama')
ON_THE_RADIO = {first + index: who for first in (0, 104, 117) for index, who in enumerate(PILOTS)}
ON_THE_RADIO.update({100: 'okino', 101: 'inaba', 102: 'morimura', 103: 'inaba'})
# The thousands of a battle voice's number.
BATTLE_VOICES = {160: 'ogata', 161: 'sekigahara', 162: 'hijiyama', 163: 'kurabe', 164: 'shinonome', 165: 'fuyusaka', 166: 'kisaragi', 167: 'minami', 168: 'miura',
                 169: 'amiguchi', 170: 'takamiya', 171: 'gouto', 172: 'yakushiji'}
CUE = re.compile(r'(\d+)(.*)')


def _table(data):
    """The version of a sound table takes the place the archives' tables have a zero in."""
    return UtfTable(data[:8] + bytes(2) + data[10:])


def voices(game):
    """{number of a voice: what its recording is named after}, empty when the version has no such file here."""
    try:
        head = _table(game.read(VOICES)).rows[0]
        found = {}
        for row in _table(head['CueNameTable']).rows:
            match = CUE.match(row['CueName'])
            if match:
                found.setdefault(int(match.group(1)), match.group(2).lstrip('_'))
        return found
    except (GameError, LookupError):
        return {}


def person(token):
    """The person a name of the voice files or the scripts stands for, '' when it names nobody known."""
    token = token.lower()
    if token in ALIASES:
        return ALIASES[token]
    written = next((who for name, who in JAPANESE.items() if name in token), '')
    if written:
        return written
    words = re.split(r'[-_]', token)
    word = words[1] if words[0] == 'bike' and len(words) > 1 else words[0]
    for name in (word, word.rstrip('0123456789'), ALIASES.get(word, ''), word.rstrip('0123456789')[1:] if word.startswith('a') else ''):
        name = ALIASES.get(name, name)
        if name in NAMES:
            return name
    return ''


def cue(name):
    """(person or '', manner, form) of a recording's name, such as morimura-otona_COMM."""
    parts = [part for part in re.split(r'[-]|_(?=COMM|TEL)', name) if part]
    manner = next((MANNERS[part] for part in parts if part in MANNERS), 'speech' if parts else '')
    form = next((FORMS[part] for part in parts if part in FORMS), '')
    who = 'nozomu' if 'nozomu' in parts else person(parts[0]) if parts and parts[0] == parts[0].lower() else ''
    return who, manner, form


def role(*tokens):
    """What a voice or an actor without a name is, '' when that is not known either."""
    return next((what for token in tokens for start, what in ROLES.items() if token.lower().startswith(start)), '')


def route(script):
    """The protagonist whose story a script belongs to, 'ending' for the last scenes, '' for any other script."""
    word = re.match(r'[a-z]*', script.rsplit('/', 1)[-1].lower()).group(0)
    return word if word in PROTAGONISTS or word == ENDING else ''


def _acting(uses):
    """The people the scripts have say a text; the player's own actor is the protagonist of the script's story."""
    return Counter(route(use['script']) if use['actor'] == 'PLAYER' else person(use['actor']) for use in uses if use['actor'])


def acting_as(uses):
    return sorted({use['actor'] for use in uses if use['actor'] and use['actor'] != 'PLAYER'})


def of_battle_voice(number):
    """Who says a subtitle of a battle voice, by the voice's number."""
    who = BATTLE_VOICES.get(number // 1000, '') if number is not None else ''
    return dict(speaker([], None, ''), **({'person': who, 'name': NAMES[who], 'by': 'voice', 'confidence': PROVEN, 'manner': 'radio'} if who else {}))


def speaker(uses, voice, shown):
    """Everything known of who says a text: {person, name, by, confidence, manner, form, actor, voice, shown, differs}."""
    acting = _acting(uses)
    actors = sorted(who for who in acting if who in NAMES)
    voiced, manner, form = cue(voice or '')
    if not manner and any(use['kind'] == RADIO for use in uses):
        manner = 'radio'
    out = {'person': '', 'by': '', 'confidence': UNKNOWN, 'manner': manner, 'form': form, 'actors': actors, 'voice': voice or '', 'shown': shown or '',
           'differs': bool(voiced and actors and voiced not in actors)}
    if voiced:
        out.update(person=voiced, by='voice', confidence=PROVEN)
    elif len(actors) == 1 and '' not in acting:
        out.update(person=actors[0], by='actor', confidence=LIKELY)
    elif actors:
        out.update(by='actor', confidence=AMBIGUOUS)
    if shown and not out['person']:
        named = next((who for who, name in NAMES.items() if name == shown), '')
        out.update(person=named, by='shown name', confidence=PROVEN if out['confidence'] == UNKNOWN else out['confidence'])
    out['name'] = NAMES.get(out['person'], '') or shown or role(voice or '', *acting_as(uses))
    return out
