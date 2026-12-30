"""What is known of a text beyond its words: its category, the scene and the command that show it, who says it, and the same
text in another region. Everything is read from the game's own files; what they do not tell stays unknown."""
import hashlib
import struct
from collections import Counter, defaultdict

import catalog as cat
import fmsb
import markup
import people
import rsc
from game import GameError

SYSTEM, REMEMBRANCE, DESTRUCTION, ANALYSIS, PORT, UNKNOWN = 'SYSTEM', 'REMEMBRANCE', 'DESTRUCTION', 'ANALYSIS', 'PORT', 'UNKNOWN'
# {table: (category, subcategory)}
TABLES = {
    'sysmsg': (SYSTEM, 'menus and messages'), 'tips': (SYSTEM, 'tutorial'), 'staffroll': (SYSTEM, 'credits'),
    'dbtrophylist': (SYSTEM, 'trophy'), 'transcloud': (SYSTEM, 'trophy'), 'saveplacelist': (SYSTEM, 'save place'),
    'scripttext': (REMEMBRANCE, 'story'), 'branch': (REMEMBRANCE, 'story flow and goals'), 'charaname': (REMEMBRANCE, 'character name'),
    'stagename': (REMEMBRANCE, 'place name'), 'cloudfixname': (REMEMBRANCE, 'Thought Cloud word'),
    'historylist': (ANALYSIS, 'Event Archive'), 'mysterylist': (ANALYSIS, 'Mystery File'),
    'battlesubtitle': (DESTRUCTION, 'battle voice subtitle'), 'battlewaveplanexplain': (DESTRUCTION, 'mission briefing'),
    'battlebonuslabel': (DESTRUCTION, 'battle result'), 'battlebonusname': (DESTRUCTION, 'battle result'),
    'battleranklabel': (DESTRUCTION, 'battle result'), 'unitinfotext': (DESTRUCTION, 'Sentinel or enemy'), 'weaponname': (DESTRUCTION, 'weapon'),
    'weaponhelp': (DESTRUCTION, 'weapon'), 'metaskillname': (DESTRUCTION, 'Meta-System'), 'metaskillhelp': (DESTRUCTION, 'Meta-System'),
}
STORY, STORY_FACTS, COMMANDS = 'fms/scripttext.fms', 'other/scripttext.bin', 'dramascript/scriptformat.rsf'
NAMES = 'fms/charaname.fms'
# {command: (subcategory, position of the text's number)}
SHOWING = {name: (what, 0) for name, what in (
    ('amsg_id', 'dialogue'), ('msg_id', 'dialogue'), ('atext_id', 'dialogue'), ('text_id', 'dialogue'), ('aarea_msg_id', 'dialogue nearby'),
    ('select_id', 'choice'), ('aname_id', 'name shown'), ('alogname_id', 'name in the log'), ('atext_logname_id', 'name in the log'),
    ('caption_id', 'caption'))}
SPEAKING = ('amsg_id', 'msg_id', 'atext_id', 'text_id', 'aarea_msg_id')
BATTLE_FOLDER = 'battlescript/'
BATTLE_SHAPES = ([rsc.NUMBER], [rsc.NUMBER, rsc.NUMBER])  # the arguments of a battle command that shows a story text
OWN_TEXT_COMMANDS = (169, 172)  # of Japan's first version; 181 and 185 in every other one
# Texts battle scripts show, by the numbers the 1.00 story table keeps for them. A battle script's commands have no names.
BATTLE_RANGES = ((540, 623, 'tutorial or objective'), (22755, 24029, people.RADIO))
SUBTITLES, SUBTITLE_FACTS = 'fms/battlesubtitle.fms', 'other/battlesubtitle.bin'
SUBTITLE_ROWS = (16, 20)  # bytes: i32 number of the text, i32 number of the voice, then what is not known


def category(table):
    return TABLES.get(cat.stem(table), (UNKNOWN, ''))


def _battle_kind(number):
    return next((what for first, last, what in BATTLE_RANGES if first <= number <= last), None)


def _shown_by(path, step, order, name, battle):
    """[(number of a story text, use)] of one command."""
    place = {'script': path, 'function': step.function, 'order': order}
    if battle:
        kind = _battle_kind(step.arguments[0]) if step.kinds in BATTLE_SHAPES else None
        actor = people.ON_THE_RADIO.get(step.arguments[1], '') if kind == people.RADIO and len(step.arguments) > 1 else ''
        return [(step.arguments[0], dict(place, command='', kind=kind, actor=actor))] if kind else []
    if name not in SHOWING or not step.arguments or not isinstance(step.arguments[0], int):
        return []
    actor = step.arguments[1] if name in SPEAKING and len(step.arguments) > 1 and isinstance(step.arguments[1], str) else ''
    return [(step.arguments[0], dict(place, command=name, kind=SHOWING[name][0], actor=actor))]


def own_texts(game):
    """{table: [[function, order, number]]} of the battle scripts with a text table of their own, which only Japan's first version has."""
    found = {}
    for path in game.paths('.rsc'):
        table = path[:-4] + '.fms'
        if not path.startswith(BATTLE_FOLDER) or table not in game.paths('.fms'):
            continue
        records = fmsb.parse(game.read(table))
        if any(records):
            found[table] = [[step.function, order, step.arguments[0]] for order, step in enumerate(rsc.steps(game.read(path)))
                            if step.opcode in OWN_TEXT_COMMANDS and step.kinds == [rsc.WHOLE] and 0 <= step.arguments[0] < len(records)]
    return found


def own_links(table, shown, uses, english, native):
    """({number of an own text: (story text, how)}, {number: why not}): the texts that both regions' copies of a function show, in their order."""
    ours, theirs, links, against = defaultdict(list), defaultdict(list), defaultdict(set), {}
    for function, order, number in shown:
        ours[function].append((order, number))
    for number, held in uses.items():
        for use in held:
            if use['script'] == table[:-4] + '.rsc' and use['kind'] == BATTLE_RANGES[0][2]:
                theirs[use['function']].append((use['order'], number))
    for function, held in ours.items():
        other = theirs.get(function, [])
        if len(held) == len(other):
            for (_, number), (_, index) in zip(sorted(held), sorted(other)):
                if native[number] and english[index]:
                    links[number].add(index)
    for number in [number for number, found in links.items() if len(found) > 1]:
        against[number] = 'shown where the other region shows different texts'
        del links[number]
    return {number: (next(iter(found)), STRUCTURE) for number, found in links.items()}, against


def script_uses(game, battle_numbers=True):
    """({number of a story text: [use]}, {script: why it could not be read}, {script: [its commands, its chance waits]}). A use
    has the scene, function, order, command and actor. Nothing is taken from a script that cannot be read to its end."""
    names, uses, unread, whole = rsc.commands(game.read(COMMANDS)), defaultdict(list), {}, {}
    for path in game.paths('.rsc'):
        data = game.read(path)
        if len(data) <= rsc.HEADER:
            continue
        battle, found, count = path.startswith(BATTLE_FOLDER), [], [0, 0]
        try:
            for order, step in enumerate(rsc.steps(data)):
                if not battle and step.opcode >= len(names):
                    raise rsc.ScriptError('command %d has no name' % step.opcode)
                found += _shown_by(path, step, order, '' if battle else names[step.opcode], battle)
                count = [order + 1, count[1] + (rsc.BETWEEN in step.kinds)]
        except rsc.ScriptError as error:
            unread[path] = str(error)
            continue
        whole[path] = count
        if battle and not battle_numbers:
            continue  # the table of Japan's first version has other numbers
        for number, use in found:
            uses[number].append(use)
    return dict(uses), unread, whole


def battle_voices(game, records):
    """[number of the voice or None] of the battle subtitles, empty when the version has no such file here or it is laid out otherwise."""
    try:
        data = game.read(SUBTITLE_FACTS)
    except (GameError, LookupError):
        return []
    size = len(data) // records if records and len(data) % records == 0 else 0
    if size not in SUBTITLE_ROWS:
        return []
    rows = dict(struct.unpack_from('<2i', data, at) for at in range(0, len(data), size))
    return [rows.get(number) for number in range(records)]


FACT_ROWS = {8: (None, 0, 1), 12: (0, 1, 2), 16: (0, 1, 3)}  # {bytes: where the Japanese number, the voice and the shown name are}


def story_facts(game, records):
    """[(number of the text in Japan's first version or None, voice or None, number of the name shown or None)] of the story
    texts, None when the layout is unknown."""
    data = game.read(STORY_FACTS)
    size = len(data) // records if records and len(data) % records == 0 else 0
    if size not in FACT_ROWS:
        return None
    rows = (struct.unpack_from('<%di' % (size // 4), data, index * size) for index in range(records))
    return [tuple(row[at] if at is not None and row[at] >= 0 else None for at in FACT_ROWS[size]) for row in rows]


def has_western_numbers(facts):
    return bool(facts) and any(row[0] is not None for row in facts)


# {table: (file, {bytes of a row: its columns left out of the comparison}, texts of a row, or the columns with their numbers)}
COMPANIONS = {
    'fms/historylist.fms': ('other/historylist.bin', {40: (8,)}, 3), 'fms/mysterylist.fms': ('other/mysterylist.bin', {96: (6, 18), 88: ()}, 4),
    'fms/cloudfixname.fms': ('other/cloudfixdata.bin', {40: (9,)}, 1), 'fms/stagename.fms': ('other/stagelist.bin', {68: ()}, 1),
    'fms/branch.fms': ('other/branchparam.bin', {68: (12, 13)}, (14, 15))}


def companion(game, table, records):
    """[[what a row says without its texts, [the texts it goes with]]] of the file that goes with a table, or None."""
    if table not in COMPANIONS:
        return None
    path, widths, texts = COMPANIONS[table]
    try:
        data = game.read(path)
    except GameError:
        return None
    wanted = records // texts if isinstance(texts, int) else 0
    size = next((size for size in widths if (len(data) == size * wanted if wanted else len(data) % size == 0)), 0)
    if not size:
        return None
    out = []
    for number, at in enumerate(range(0, len(data), size)):
        row = struct.unpack_from('<%di' % (size // 4), data, at)
        own = [row[column] for column in texts] if not wanted else list(range(number * texts, (number + 1) * texts))
        if not wanted and row[10] < 0:
            continue  # an unused row
        left = widths[size] + (() if wanted else texts)
        kept = [value for column, value in enumerate(row) if column not in left]
        out.append([hashlib.sha256(struct.pack('<%di' % len(kept), *kept)).hexdigest()[:16], own])
    return out


EVENT_YEARS, EVENT_PLACES = 'other/saveplacelist.bin', 'other/roundlist.bin'
EVENT_ROUTE, ROUTE_NAME, ROUTE_EVENTS = 548, 32, 64
STORIES = 13  # the first routes are the protagonists', numbered the same in both files
ARCHIVE, ARCHIVE_ROW, ARCHIVE_YEAR = 'fms/historylist.fms', 40, 2


def _bytes(game, path):
    try:
        return game.read(path)
    except GameError:
        return b''


def events(game):
    """{script: {year, stage}}: when and where the game's own lists have each event. What they do not tell is left out."""
    places, years, out = _bytes(game, EVENT_PLACES), _bytes(game, EVENT_YEARS), {}
    if len(places) % EVENT_ROUTE or len(years) % 16:
        return {}
    routes = []
    for at in range(0, len(places), EVENT_ROUTE):
        name = places[at + 4:at + 4 + ROUTE_NAME].split(b'\0')[0].decode('ascii', 'replace').lower()
        routes.append(name.rsplit('/', 1)[-1].rsplit('.', 1)[0])
        for number, stage in struct.iter_unpack('<2i', places[at + 4 + ROUTE_NAME:at + EVENT_ROUTE]):
            if number >= 0 and stage >= 0:
                out.setdefault('roundscript/%s_%02d.rsc' % (routes[-1], number), {})['stage'] = stage
    for route, number, year, _ in struct.iter_unpack('<4i', years):
        if 0 <= route < min(STORIES, len(routes)) and year > 0:
            out.setdefault('roundscript/%s_%02d.rsc' % (routes[route], number), {})['year'] = year
    return out


def archive_years(game, records):
    """The year of each text of the Event Archive, None where the game shows none."""
    data = _bytes(game, COMPANIONS[ARCHIVE][0])
    if not records or len(data) != records // COMPANIONS[ARCHIVE][2] * ARCHIVE_ROW:
        return []
    years = [struct.unpack_from('<i', data, at + 4 * ARCHIVE_YEAR)[0] for at in range(0, len(data), ARCHIVE_ROW)]
    return [year if year > 0 else None for year in years for _ in range(COMPANIONS[ARCHIVE][2])]


def _shape(text):
    """What a text keeps in every language: the values filled in and its markup."""
    return markup.formats(text), sorted(token for token in markup.markup(text) if token not in ('@i', '@/i'))


# How a text of one region is known to be a text of another. The suggested ones are never used.
OFFICIAL, STRUCTURE, CONTEXT = "proven by the game's own numbers", 'proven by the structure around it', 'suggested by its place'
SIBLING = 'proven in another version of its language'  # the same words in the same table, which the port replaces here too
AMBIGUOUS, CONFLICTING, REGIONAL, TECHNICAL, NONE = ('ambiguous', 'conflicting', 'in this region alone', 'without words', 'without a known equivalent')
READ, OWN = 'read text by text', 'translated by itself'  # LINKS.json; English has no such text as the second
PROVEN, APPLIED = (OFFICIAL, STRUCTURE), (OFFICIAL, STRUCTURE, READ, OWN)
MOST_BREAKS = 0.001  # the share of contradictions at which a whole map is refused
MOST_DIFFERENT = 0.05  # the share of texts with other marks at which two tables of one size are not taken for the same


def scene_pairs(uses, other_uses):
    """{number: number} of texts that the same command shows at the same place of a scene both regions have."""
    def by_scene(found):
        scenes = defaultdict(list)
        for number, shown in found.items():
            for use in shown:
                scenes[use['script'], use['function']].append((use['order'], use['command'], use['kind'], number))
        return {scene: sorted(shown) for scene, shown in scenes.items()}
    ours, theirs, votes = by_scene(uses), by_scene(other_uses), defaultdict(Counter)
    for scene, shown in ours.items():
        other = theirs.get(scene, [])
        if [step[1:3] for step in shown] == [step[1:3] for step in other]:
            for mine, its in zip(shown, other):
                votes[mine[3]][its[3]] += 1
    return {number: next(iter(found)) for number, found in votes.items() if len(found) == 1}


def _contradicts(mine, its):
    """Two rows that tell of different voices or different names shown are not about the same text."""
    return any(a is not None and b is not None and a != b for a, b in zip(mine[1:], its[1:]))


def _official_story(own, reference, english, native):
    """({number: index}, {number: why not}) by the number of the Japanese text that the game keeps next to the western ones."""
    links, against = {}, {}
    if not own or not reference or len(own) != len(native):
        return links, against
    places = {row[0]: index for index, row in enumerate(reference) if row[0] is not None}
    western, compared = has_western_numbers(own), 0
    for number, row in enumerate(own):
        index = places.get(row[0] if western else number)
        if index is None or index >= len(english) or not native[number] or not english[index]:
            continue
        compared += 1
        if _contradicts(row, reference[index]):
            against[number] = 'another voice or name'
        else:
            links[number] = index
    if len(against) > compared * MOST_BREAKS:
        return {}, dict.fromkeys(list(links) + list(against), 'the whole map contradicts the voices')
    return links, against


def _between(anchors, count):
    """The numbers between two proven neighbours that are as far apart in both tables."""
    found, held = {}, sorted(anchors.items())
    for (left, at), (right, to) in zip(held, held[1:]):
        if right - left == to - at:
            found.update((left + step, at + step) for step in range(1, right - left))
    if held:
        (first, at), (last, to) = held[0], held[-1]
        if first == at:
            found.update((number, number) for number in range(first))
        if count[0] - last == count[1] - to:
            found.update((last + step, to + step) for step in range(1, count[0] - last))
    return found


def story_links(english, native, reference=None, own=None, scenes=None):
    """({number in `native`: (number in `english`, how)}, {number: why it was left out})."""
    official, against = _official_story(own, reference, english, native)
    links = {number: (index, OFFICIAL) for number, index in official.items()}
    if official:
        for number, index in _between(official, (len(native), len(english))).items():
            if number not in links and number not in against and native[number] and english[index] and not _contradicts(own[number], reference[index]):
                links[number] = (index, STRUCTURE)
    for number, index in (scenes or {}).items():
        if number >= len(native) or index >= len(english) or not native[number] or not english[index] or number in against:
            continue
        if number in links and links[number][0] != index and english[links[number][0]] != english[index]:
            against[number] = 'the scene shows another text'
            del links[number]
        elif number not in links:
            links[number] = (index, CONTEXT)
    return links, against


def _by_companion(english, native, ours, theirs):
    """{number: index} of the texts whose rows say the same in both regions, and of what stands between two of them."""
    def unique(rows):
        count = Counter(key for key, _ in rows)
        return {key: texts for key, texts in rows if count[key] == 1}
    mine, its, anchors = unique(ours), unique(theirs), {}
    for key, numbers in mine.items():
        if key in its and len(its[key]) == len(numbers):
            anchors.update((number, index) for number, index in zip(numbers, its[key]) if 0 <= number < len(native) and 0 <= index < len(english))
    found = _between(anchors, (len(native), len(english)))
    found.update(anchors)
    return found


def _alike(english, native):
    """story_links' answer for tables of one size with the same marks. A text is only proven where another order would be
    seen: its marks differ from both neighbours', or its words are the same in both regions."""
    shapes, others = ([(bool(text), _shape(text)) for text in table] for table in (english, native))
    different = {index for index, (a, b) in enumerate(zip(shapes, others)) if a != b}
    if len(english) != len(native) or len(different) > len(shapes) * MOST_DIFFERENT:
        return {}, {}
    links, words = {}, Counter(english)
    for index, text in enumerate(native):
        if not text or index in different:
            continue
        alone = shapes[index] not in shapes[max(0, index - 1):index] + shapes[index + 1:index + 2]
        same = text == english[index] and words[text] == 1
        links[index] = (index, STRUCTURE if same or alone and len(shapes) > 1 else CONTEXT)
    return links, {index: 'other values or marks' for index in different if native[index]}


def _without_tail(table):
    """Japan's tables have empty records after the last one in use."""
    return table[:max((index + 1 for index, text in enumerate(table) if text), default=0)]


def name_links(english, native, own, reference, story):
    """The names shown next to texts that are proven to be the same are the same names, and so are those between two of them."""
    english, native = _without_tail(english), _without_tail(native)
    pairs = {own[number][2]: reference[index][2] for number, (index, how) in story.items() if how == OFFICIAL}
    # A text that shows a name in one region alone tells nothing about that name.
    names = {number: index for number, index in pairs.items() if number is not None and index is not None and number < len(native) and index < len(english) and
             native[number] and english[index]}
    links = {number: (index, STRUCTURE) for number, index in _between(names, (len(native), len(english))).items() if native[number] and english[index]}
    links.update((number, (index, OFFICIAL)) for number, index in names.items())
    return links, {}


def table_links(english, native, ours=None, theirs=None):
    """As story_links, for a table without the game's own numbers."""
    if not ours or not theirs:
        return _alike(_without_tail(english), _without_tail(native))
    links, against = {}, {}
    for number, index in sorted(_by_companion(english, native, ours, theirs).items()):
        if not native[number]:
            continue
        if not english[index]:
            against[number] = 'there is no text in the other region'
        elif _shape(native[number]) != _shape(english[index]):
            against[number] = 'other values or marks'
        else:
            links[number] = (index, STRUCTURE)
    return links, against


def unlinked_class(text, number, own, reference):
    """Why a text without a link has none."""
    if not any(letter.isalpha() for letter in markup.visible(text)):
        return TECHNICAL
    if own and reference and not has_western_numbers(own) and len(own) > number and number not in {row[0] for row in reference}:
        return REGIONAL
    return NONE
