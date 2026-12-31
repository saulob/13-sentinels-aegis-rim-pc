"""What a translated text has to keep: the values the game fills in, its own markup, and characters its fonts can draw."""
import math
import re
import unicodedata
from collections import Counter

# As FormatSpecifiers of launcher/mods/text_table.cpp reads them.
FORMAT = re.compile(r'%(?:%|[-+#0]*\d*(?:\.\d*)?[lh]{0,2}[diouxXcsfFeEgG])')
# @c(14)..@/c colour, @s(0.95)..@/s size, @X(-3) position, @i..@/i italics, @#(2) button picture, ##(POW) filled-in number.
MARKUP = re.compile(r'@(?:[#csXY]\([^()]*\)|/[a-zA-Z]|[a-zA-Z])|##\([A-Za-z0-9_]+\)')

SCALE = re.compile(r'@s\((\d+(?:\.\d+)?)\)')

ERROR, WARNING = 'error', 'warning'
FULL_WIDTH = 44  # how far an ideograph moves the next character


def formats(text):
    return FORMAT.findall(text)


def markup(text):
    return MARKUP.findall(text)


def visible(text):
    """The text as it is read: without markup, line breaks kept."""
    return MARKUP.sub('', text)


def width(text, widths):
    """The widest line of a text, with the sizes its @s(..) give it; an accented letter the font lacks is as wide as the letter
    it is composed on. launcher/localization/game_translation.cpp measures the same way."""
    def of(letter):
        if letter > '\xff':
            return FULL_WIDTH if unicodedata.east_asian_width(letter) in 'WF' else widths.get(letter) or FULL_WIDTH
        return widths.get(letter) or widths.get(unicodedata.normalize('NFD', letter)[0], 0)
    widest, line, scale, at = 0, 0, 1, 0
    for mark in list(MARKUP.finditer(text)) + [None]:
        for letter in text[at:mark.start() if mark else len(text)]:
            line = 0 if letter == '\n' else line + of(letter) * scale
            widest = max(widest, line)
        if mark:
            at = mark.end()
            size = SCALE.fullmatch(mark.group(0))
            scale = 1 if mark.group(0) == '@/s' else float(size.group(1)) if size else scale
    return math.ceil(widest - 1e-6)


def unbalanced(tokens):
    """The first markup pair that is closed before it is opened, or left open."""
    depth = Counter()
    for token in tokens:
        name = token[2] if token.startswith('@/') else token[1]
        depth[name] += -1 if token.startswith('@/') else 1
        if depth[name] < 0:
            return '@/' + name
    closed = {token[2] for token in tokens if token.startswith('@/')}
    return next(('@' + name for name in sorted(closed | {'i'}) if depth[name] > 0), None)


def stray(source, text):
    """Whether the translation has an @ too many that is no markup."""
    return visible(text).count('@') > visible(source).count('@')


def check(source, text, drawable=None):
    """[(level, code, message)] of a translation; `drawable` tells whether the game's fonts have a character."""
    found = []

    def problem(level, code, message):
        found.append((level, code, message))
    if not isinstance(text, str):
        return [(ERROR, 'encoding', 'the translation is not text')]
    if not text:
        return [] if not source else [(ERROR, 'missing', 'the translation is empty')]
    if not source:
        return [(ERROR, 'empty', 'the game has no text here')]
    try:
        text.encode('utf-8')
    except UnicodeEncodeError:
        return [(ERROR, 'encoding', 'the translation holds half of a character')]
    controls = sorted({c for c in text if (c < ' ' and c != '\n') or '\x7f' <= c <= '\x9f'})
    if controls:
        problem(ERROR, 'control', 'control characters: ' + ', '.join('U+%04X' % ord(c) for c in controls))
    wanted, got = formats(source), formats(text)
    if wanted != got:
        problem(ERROR, 'format', 'the game fills in %s here, the translation has %s' % (' '.join(wanted) or 'nothing', ' '.join(got) or 'nothing'))
    before, after = markup(source), markup(text)
    italics = ('@i', '@/i')
    kept_before, kept_after = (Counter(t for t in tokens if t not in italics) for tokens in (before, after))
    if kept_before != kept_after:
        lost, extra = kept_before - kept_after, kept_after - kept_before
        problem(ERROR, 'markup', '; '.join(filter(None, ['missing ' + ' '.join(sorted(lost.elements())) if lost else '',
                                                        'not in the original ' + ' '.join(sorted(extra.elements())) if extra else ''])))
    elif unbalanced(after) and not unbalanced(before):
        problem(ERROR, 'markup', '%s has no partner' % unbalanced(after))
    if stray(source, text):
        problem(ERROR, 'markup', 'an @ that is no markup of the game')
    if drawable:
        absent = sorted({c for c in visible(text) if c not in '\n ' and not drawable(c)})
        if absent:
            problem(ERROR, 'glyph', "the game's fonts have no " + ' '.join('%s (U+%04X)' % (c, ord(c)) for c in absent))
    if text.count('\n') != source.count('\n'):
        problem(WARNING, 'lines', '%d lines, the original has %d' % (text.count('\n') + 1, source.count('\n') + 1))
    return found
