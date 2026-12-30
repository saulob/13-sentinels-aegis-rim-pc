"""What the files no other tool here reads may hold for the player, by their bytes and never by their names alone."""
import concurrent.futures
import hashlib
import os
import re
from collections import Counter, defaultdict
from pathlib import Path

import fmsb
import storage
from game import stored, unpacked

SOUND = ('.acb', '.awb', '.acf')
KNOWN = {'.ftx': 'texture', '.usm': 'video', '.otf': 'font', '.ttf': 'font', '.rsc': 'script', '.rsf': 'script', '.mbs': 'sprite', '.png': 'picture'}
OTHER, ELSEWHERE = 'other data', 'text table of another official language'
WORDLESS, OWN_NAMES, WORDS, OFFICIAL = 'without words', 'names its makers gave', 'words', 'an official translation'
MOST_WORKERS = 4

_LATIN = re.compile(rb"[a-z'](?:,? (?:[A-Za-z][a-z']+|[aAI])){2},? [A-Za-z][a-z']")
_WIDE = re.compile(rb"[a-z]\x00 \x00[A-Za-z]\x00(?:[a-z']\x00)+ \x00[A-Za-z]\x00[a-z]\x00")
_LETTER = rb'[\x81-\x83\x88-\x97][\x40-\x7e\x80-\xfc]'
_JAPANESE = re.compile(_LETTER * 4)
_KANA = re.compile(rb'\x82[\x9f-\xf1]|\x83[\x40-\x7e\x80-\x96]')
_UTF8_KANA = re.compile(rb'(?:\xe3[\x81-\x83][\x80-\xbf]){4}')
_LANGUAGE_FOLDER = re.compile(r'(?:fr|ge|it|sp)/fms/')
_STREAMS = {b'@SFV': 'video', b'@SFA': 'sound', b'@SBT': 'subtitles', b'@ALP': 'transparency', b'@CUE': 'cues'}


def identity():
    return hashlib.sha256(Path(__file__).read_bytes()).hexdigest()[:16]


def words_in(data):
    """(places with four Latin words, places with four Japanese letters), in the encodings the game's files use."""
    japanese = [run for run in _JAPANESE.findall(data) if _KANA.search(run) and len({run[at:at + 2] for at in range(0, 8, 2)}) > 2]
    return len(_LATIN.findall(data)) + len(_WIDE.findall(data)), len(japanese) + len(_UTF8_KANA.findall(data))


def kind_of(path):
    """The kind a name is enough for; anything else has to be looked into."""
    ending = '.' + path.rsplit('.', 1)[-1]
    if ending == '.fms':
        if _LANGUAGE_FOLDER.match(path):
            return ELSEWHERE
        return 'text table' if path.startswith(('fms/', 'battlescript/')) else OTHER
    if ending in SOUND or path.startswith('sound/'):
        return 'sound'
    return 'data' if ending == '.bin' else KNOWN.get(ending, OTHER)


def streams(data):
    """{what a CRI video holds: its number of parts}; 'broken' when its parts do not end where the file does."""
    at, found = 0, Counter()
    while at + 8 <= len(data):
        tag, size = bytes(data[at:at + 4]), int.from_bytes(data[at + 4:at + 8], 'big')
        if tag != b'CRID':
            found[_STREAMS.get(tag, 'unknown')] += 1
        at += 8 + size
    if at != len(data):
        found['broken'] = 1
    return dict(sorted(found.items()))


def _table(data):
    """{'records': how many texts} of a text table, or the words of a file that only has the name of one."""
    try:
        return {'records': sum(map(bool, fmsb.parse(data)))}
    except fmsb.TableError:
        return words_in(data)


def _look(task):
    where, extract_size, kind = task
    data = unpacked(stored(where), extract_size)
    return streams(data) if kind == 'video' else _table(data) if kind == ELSEWHERE else words_in(data)


def _look_in_a_worker(task):
    return _look(task), storage.tell()


def _digests(archive, known):
    """{path: (kind, SHA-256 of its bytes as they are stored, or None for one that is not here)} of the files to look into,
    without reading an archive again that is still the same."""
    held = {path: kind_of(path) for path in sorted(archive.by_path)}
    held = {path: kind for path, kind in held.items() if kind in (OTHER, ELSEWHERE, 'video', 'data')}
    digests = known.get(archive.identity, ())
    if not archive.identity or len(digests) != len(held):
        places = [archive.where(archive.by_path[path]) for path in held]
        digests = [where and hashlib.sha256(stored(where)).hexdigest() for where in places]
    else:
        storage.counts['archives not read again'] += 1
    return {path: (kind, digest) for (path, kind), digest in zip(held.items(), digests)}


def look(versions, known, workers=MOST_WORKERS):
    """({path: {kind, holds, versions}}, {'seen': what each file holds, by its bytes as they are stored, 'archives': the
    files' digests of each archive} for the next run, what is not here). `versions` is [(version, whether it shows Japanese,
    its archives)]."""
    places, tasks, left, seen, archives_seen = defaultdict(list), {}, Counter(), known.get('seen', {}), dict(known.get('archives', {}))
    used_archives = {}
    for key, japanese, archives in versions:
        for archive in archives:
            files = _digests(archive, archives_seen)
            if archive.identity:
                archives_seen[archive.identity] = used_archives[archive.identity] = [digest for _, digest in files.values()]
            for path, (kind, digest) in files.items():
                if digest is None:
                    left[key] += 1
                    continue
                places[path].append((key, japanese, digest))
                if digest not in seen:
                    entry = archive.by_path[path]
                    tasks[digest] = archive.where(entry), entry['extract_size'], kind
    order = sorted(tasks, key=lambda digest: -tasks[digest][1])
    if workers > 1 and len(order) > 1:
        found = []
        with concurrent.futures.ProcessPoolExecutor(min(workers, os.cpu_count() or 1), initializer=storage.start_worker, initargs=(storage.guarded(),)) as pool:
            for one, told in pool.map(_look_in_a_worker, [tasks[digest] for digest in order]):
                found.append(one)
                storage.took(told)
    else:
        found = [_look(tasks[digest]) for digest in order]
    seen = {**seen, **{digest: one if isinstance(one, dict) else list(one) for digest, one in zip(order, found)}}
    used = {digest for held in places.values() for _, _, digest in held}
    return {path: _verdict(path, held, seen) for path, held in sorted(places.items())}, {'seen': {d: seen[d] for d in sorted(used)}, 'archives': used_archives}, dict(left)


def _verdict(path, held, known):
    out = {'kind': kind_of(path), 'versions': sorted({key for key, _, _ in held})}
    if out['kind'] == 'video':
        return dict(out, holds=known[held[0][2]] if len({digest for *_, digest in held}) == 1 else [known[digest] for *_, digest in held])
    if out['kind'] == ELSEWHERE:
        whole = all(isinstance(known[digest], dict) and 'records' in known[digest] for *_, digest in held)
        return dict(out, holds=OFFICIAL if whole else WORDS)
    latin = any(known[digest][0] for *_, digest in held)
    elsewhere = any(known[digest][1] for _, japanese, digest in held if not japanese)
    japanese = any(known[digest][1] for *_, digest in held)
    # A version in English never shows the Japanese a file has there too.
    return dict(out, holds=WORDS if latin or japanese and not elsewhere else OWN_NAMES if japanese else WORDLESS)
