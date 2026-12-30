"""The port's own English texts, from its sources: what the launcher and the in-game menus draw. Texts given to a drawing
call are certain; other sentences of the same files are candidates that need a look."""
import hashlib
import json
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PLACES = ('launcher', 'gpu/shim')
OUTSIDE = ('third_party', 'localization', 'updater/third_party')
LITERAL = r'"((?:[^"\\\n]|\\.)*)"'
JOINED = re.compile(LITERAL + r'(?:\s*' + LITERAL + ')*')
DRAWING = re.compile(r'\b(?:Tr|TrValue|Row|Combo|Toggle|Button|Help|Section|Header|Link|Choice|Slider|Text|SetStatus|status)\s*\(\s*$')
SENTENCE = re.compile(r'[A-Z][^{}<>]* [^{}<>]*')
SHOWN, CANDIDATE = 'drawn by the port', 'candidate, needs a look'
TSV = ROOT / 'launcher' / 'localization' / 'pt_br_ui_text.cpp'
REVIEWED = ROOT / 'localization' / 'pt-BR' / 'context' / 'PORT_REVIEW.json'
KEPT = ROOT / 'localization' / 'pt-BR' / 'context' / 'KEPT.json'


def _unescaped(text):
    def byte(match):
        code = match.group(1)
        return bytes([int(code[1:], 16)]) if len(code) > 1 else {b'n': b'\n', b'r': b'\r', b't': b'\t'}.get(code, code)
    return re.sub(rb'\\(x[0-9A-Fa-f]{1,2}|.)', byte, text.encode('utf-8')).decode('utf-8', 'replace')


def _without_comments(source):
    return re.sub(r'(' + LITERAL + r')|//[^\n]*|/\*.*?\*/', lambda m: m.group(1) or ' ', source, flags=re.S)


def texts_of(source):
    """{text: SHOWN or CANDIDATE} of a source file."""
    found = {}
    source = _without_comments(source)
    for match in JOINED.finditer(source):
        text = _unescaped(''.join(part for part in re.findall(LITERAL, match.group(0))))
        if not re.search('[A-Za-z]{2}', text) or source[:match.start()].rstrip().endswith(('#include', 'extern')):
            continue
        if DRAWING.search(source[max(0, match.start() - 60):match.start()]):
            found[text] = SHOWN
        elif SENTENCE.fullmatch(text):
            found.setdefault(text, CANDIDATE)
    return found


def collect(root=ROOT):
    """{text: [(file, SHOWN or CANDIDATE)]}, the certain ones first."""
    out = {}
    for place in PLACES:
        for path in sorted((Path(root) / place).rglob('*.cpp')):
            name = path.relative_to(root).as_posix()
            if any('/%s/' % part in '/' + name for part in OUTSIDE):
                continue
            for text, how in texts_of(path.read_text(encoding='utf-8')).items():
                out.setdefault(text, []).append((name, how))
    return {text: sorted(places, key=lambda place: (place[1] != SHOWN, place[0])) for text, places in sorted(out.items())}


def pairs():
    """{English: Portuguese (Brazil)} of the port's own table."""
    raw = re.search(r'R"PTBR\((.*?)\)PTBR"', TSV.read_text(encoding='utf-8'), re.S)

    def plain(text):
        return re.sub(r'\\(.)', lambda m: {'n': '\n', 's': ' ', 't': '\t'}.get(m.group(1), m.group(1)), text)
    return dict(map(plain, line.split('\t', 1)) for line in (raw.group(1).splitlines() if raw else ()) if '\t' in line)


def translated():
    """The English texts the port's Portuguese (Brazil) table has."""
    return set(pairs())


def basis(english, portuguese):
    """What a review was of: another text on either side needs another reading."""
    return hashlib.sha256((english + '\t' + portuguese).encode('utf-8')).hexdigest()[:12]


def reviewed():
    """The English texts whose translation somebody read as it is now (PORT_REVIEW.json)."""
    read = json.loads(REVIEWED.read_text(encoding='utf-8'))['read'] if REVIEWED.is_file() else {}
    return {english for english, portuguese in pairs().items()
            if read.get('port-%s-0' % hashlib.sha256(english.encode('utf-8')).hexdigest()[:10]) == basis(english, portuguese)}


def kept():
    """The ids of the port's records that stay in English on purpose."""
    records = json.loads(KEPT.read_text(encoding='utf-8'))['records'] if KEPT.is_file() else {}
    return {name for name in records if name.startswith('port-')}
