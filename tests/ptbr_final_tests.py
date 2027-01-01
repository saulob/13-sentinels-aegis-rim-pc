"""The Portuguese (Brazil) translation as players get it: offered by the program and carried by the packages, every picture and
video decided and translated where the official Spanish translates, every pack of redrawn blocks whole and small, the bytes all
of it adds, nothing of the game in the repository, and documents that tell the same; then each check against a defect. Needs no
installed game; versions that are here have their pictures counted. Leaves ptbr-size-report.json and .md in cache/localization.
Prints one "STATE ptbr-final: text" line for tools\\test.ps1."""
import contextlib
import copy
import io
import json
import os
import re
import subprocess
import sys
import tempfile
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools' / 'localization'))
import picture_pack  # noqa: E402
import size_report  # noqa: E402
import telemetry  # noqa: E402
import visual  # noqa: E402

LANGUAGE = ROOT / 'localization' / 'pt-BR'
NAME = 'Exclusive Brazilian Portuguese Translation'
MOST_A_PACK, MOST_PACKS = 1 << 20, 12 << 20
OF_THE_GAME = {'.ftx', '.fms', '.mbs', '.usm', '.cpk', '.pkg', '.rsc', '.png', '.jpg', '.tga', '.dds'}

# What the documents and the program said while there was no translation. Each has a sentence it must catch.
OUTDATED = {
    r'no (finished|complete|brazilian portuguese|portuguese) translation': 'There is no finished translation in this repository.',
    r'no translations? (is|are) (included|bundled|available)': 'No translation is included.',
    r'(translation|portuguese|localization)[^.|]{0,60}\b(is|are) (not (yet )?(finished|available|supported|included|offered|complete)|planned|experimental|a placeholder)': 'The Portuguese translation is not yet available.',
    r'(future|planned|unfinished) (brazilian portuguese|portuguese|translation)': 'the rules for a future Brazilian Portuguese one',
    r'(translation|portuguese)[^.|]{0,40}(coming soon|work in progress|in progress)': 'Brazilian Portuguese: coming soon',
    r'translation infrastructure only': 'Translation infrastructure only.',
    r'download (the )?(brazilian |portuguese )[^.]{0,30}separately': 'Download the Brazilian Portuguese translation separately.',
    r'a release does not offer the language|first of five batches': 'The first of five batches is translated.',
    r'TSR_PTBR_PREVIEW': 'set TSR_PTBR_PREVIEW to 1',
    r'(quatro|tr\u00eas|dois|um) de cinco lotes|faltam o encerramento': 'Quatro de cinco lotes est\u00e3o traduzidos.',
    r'visual/[^\s`]*\.dcpx': '`visual/*.dcpx`',
}
# What each document has to say, in its own words.
TOLD = {
    'README.md': ('## ' + NAME, 'original artwork', 'Text\nLanguage', 'all 13 protagonists', 'voice tracks remain available', 'No separate translation download', 'not an official', 'not a dub'),
    'packaging/README.txt': (NAME.upper(), 'Text Language', 'official Western releases'),
    'packaging/README-linux.txt': (NAME.upper(), 'Text Language', 'official Western releases'),
    'packaging/release-notes.md': ('Exclusive built-in Brazilian Portuguese translation', 'official Western releases'),
    'docs/LOCALIZATION.md': ('exclusive built-in translation', 'LOCALIZATION-PTBR.md'),
    'docs/LOCALIZATION-PTBR.md': ('built-in language of this port', '## Pictures and videos', 'follow the official Spanish localization', 'SPANISH_PARITY.json', 'ptbr-size-report.md', '`"released": true`'),
    'docs/MODS.md': ('Brazilian Portuguese',),
    'docs/LINUX.md': (NAME,),
}
NOT_FOR_PLAYERS = re.compile(r'\b(AI-translated|machine translation|prompts? (for|to) |Claude|GPT|PTBR-T0\d)\b')
PLAYERS = ('README.md', 'packaging/README.txt', 'packaging/README-linux.txt', 'packaging/release-notes.md')
WORLDWIDE = re.compile(r'(only|first) brazilian portuguese translation (in the world|of the game|ever)|world(wide)? exclusive', re.I)


def read(path):
    return (ROOT / path).read_text(encoding='utf-8')


def documents():
    """The project's own documents: what Git has or would take, without the code of others and what is generated."""
    listed = subprocess.run(['git', '-C', str(ROOT), 'ls-files', '-co', '--exclude-standard'], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, check=False).stdout.decode('utf-8', 'replace').splitlines()
    named = [path for path in listed if path.endswith(('.md', '.txt')) and not path.endswith('CMakeLists.txt')] or \
        ['README.md'] + [path.relative_to(ROOT).as_posix() for folder in ('docs', 'packaging', 'localization', 'scripts', 'assets', 'server') for path in (ROOT / folder).rglob('*.md') if 'node_modules' not in path.parts]
    return sorted(path for path in named if (ROOT / path).is_file() and not re.search(r'third_party|/licenses/|^gpu/|/context/batches/', path))


def outdated(text):
    plain = ' '.join(text.split())
    return [pattern for pattern in OUTDATED if re.search(pattern, plain, re.I)]


def anchors(text):
    return {re.sub(r'[^\w\- ]', '', line.lstrip('# ').strip().lower()).replace(' ', '-') for line in text.splitlines() if line.startswith('#')}


def broken_links(path, text, exists=lambda target: target.exists(), of=lambda target: anchors(target.read_text(encoding='utf-8'))):
    out = []
    for link in re.findall(r'\]\(([^)\s]+)\)', re.sub(r'```.*?```', '', text, flags=re.S)):
        name, _, anchor = link.partition('#')
        if re.match(r'[a-z]+:', link):
            continue
        target = (ROOT / path).parent / name if name else ROOT / path
        if not exists(target):
            out.append(link)
        elif anchor and target.suffix == '.md' and anchor not in of(target):
            out.append(link)
    return out


def offered(settings, texts, pictures):
    """What keeps the program from listing the language, as PortugueseBrazilOffered and the build decide it."""
    out = [] if settings.get('released') is True else ['released is not true']
    out += [] if settings.get('language') == 'pt-BR' and settings.get('letters') else ['the language has no name or letters']
    out += [] if texts else ['no texts']
    return out + ([] if pictures else ['no pictures'])


def packed(script, guard):
    """Whether a package script refuses a program without the translation."""
    return any('"released": true,' in line and guard in line for line in script.splitlines() if not line.lstrip().startswith('#'))


def stamped(script, guard):
    """Whether a package script refuses a program with an older translation than the repository's."""
    lines = [line for line in script.splitlines() if not line.lstrip().startswith('#')]
    return all(any(name in line for line in lines) for name in ('kPortugueseCorpusFiles', 'kPortugueseVisualFiles')) and any('has another Portuguese (Brazil) translation' in line and guard in line for line in lines)


def embedded(cmake):
    """Whether the build embeds the texts, compressed, and the pictures, and nothing else of the translation."""
    named = set(re.findall(r'localization/(pt-BR/[^\s)]+)', '\n'.join(line for line in cmake.splitlines() if not line.lstrip().startswith('#'))))
    if named != {'pt-BR/texts/*.json', 'pt-BR/sources/*.json', 'pt-BR/visual/*.pic', 'pt-BR/language.json'} or 'texts=kPortugueseCorpusFiles=ON' not in cmake or '-DCOMPRESS=${compress}' not in cmake:
        return False
    return all(re.search(r'file\(GLOB[^)]*%s' % re.escape(place), cmake) for place in ('pt-BR/texts/*.json', 'pt-BR/visual/*.pic')) and 'pt-BR/sources/*.json' in cmake and 'pt-BR/language.json' in cmake


def wrong_case(paths):
    """Files that Linux finds under another name than Windows does: capitals in what the build embeds, two names that differ in them alone."""
    held = Counter(path.lower() for path in paths)
    return sorted({path for path in paths if held[path.lower()] > 1 or (path != path.lower() and re.match(r'(texts|sources|visual)/', path))})


def pack_problems(name, data):
    try:
        path, targets = picture_pack.read(data)
    except picture_pack.PackError as error:
        return ['%s: %s' % (name, error)]
    out = []
    if name != path.replace('/', '-').rsplit('.', 1)[0] + '.pic':
        out.append('%s is named for another file than %s' % (name, path))
    if not targets or any(target['before'] == target['after'] or not target['blocks'] for target in targets):
        out.append('%s redraws nothing' % name)
    if len({(target['icons'], target['size'], target['before']) for target in targets}) != len(targets):
        out.append('%s has one version two times' % name)
    if any(at % 16 or at + len(drawn) > target['size'] for target in targets for at, drawn in target['blocks']):
        out.append('%s writes outside of the picture' % name)
    if len(data) > MOST_A_PACK:
        out.append('%s has %d bytes: more than redrawn blocks' % (name, len(data)))
    return out


def inventory_problems(known):
    """What is wrong with the list of pictures itself."""
    places = Counter((at, archive) for row in known['pictures'] for at, archives in row['at'].items() for archive in archives)
    out = ['%s of %s has two decisions' % place for place, count in places.items() if count > 1]
    for row in known['pictures']:
        at = next(iter(row['at']))
        if row['state'] == visual.KEPT and row.get('why') not in known['why']:
            out.append('%s: kept without a reason' % at)
    out += ['%s: a video with words and no subtitles' % next(iter(row['at'])) for row in known['videos'] if row['state'] != 'no words']
    return out


def spanish_scope(known, held, want, unseen):
    """The pictures are those that the official Spanish localization translates, and three it has no need of."""
    decided = visual.decisions(LANGUAGE)
    if decided is None:
        return want(False, 'no comparison with the official Spanish')
    wrong = visual.against_spanish(known, held, decided)
    want(not wrong, 'against the official Spanish: %s' % wrong[:5])
    want(len(visual.spanish_places(known)) == 55, '%d pictures of the official Spanish' % len(visual.spanish_places(known)))
    original = {path for path, row in decided.items() if row['decision'] == visual.ORIGINAL}
    want(original and not original & set(held), 'original art with a pack: %s' % sorted(original & set(held)))
    want(all(row['bytes_saved'] == row['bytes_before'] - row['bytes_after'] for row in decided.values()), 'the bytes of the comparison do not add up')

    sign, card = 'gui/mystery935.ftx', 'gui/battleicon.ftx'
    want(decided.get(sign, {}).get('decision') == visual.ORIGINAL and card in held, 'a label and a word of the combat are not decided as the official Spanish does')

    def seen(what, path, held=held, decided=decided, known=known):
        unseen(what, any(line.startswith(path) for line in visual.against_spanish(known, held, decided)))

    def with_row(path, **changes):
        return dict(decided, **{path: dict(decided[path], **changes)})

    seen('a decorative label translated again', sign, held=list(held) + [sign])
    seen('a label called translated without its pack', sign, decided=with_row(sign, decision=visual.TRANSLATED))
    seen('a functional picture that lost its pack', card, held=[path for path in held if path != card])
    seen('a functional picture called original art', card, held=[path for path in held if path != card], decided=with_row(card, decision=visual.ORIGINAL))
    seen('a wrong word about the official Spanish', card, decided=with_row(card, spanish_translates=False))
    seen('a decision without a reason', card, decided=with_row(card, why=''))
    seen('a pack that nobody compared', card, decided={path: row for path, row in decided.items() if path != card})
    english = copy.deepcopy(known)
    for row in english['pictures']:
        if row['state'] == visual.REDRAWN and any(at.startswith(card) for at in row['at']):
            row['state'] = 'no words'
    seen('a picture that Spanish translates and Portuguese leaves in English', card, known=english)
    others = copy.deepcopy(known)
    for row in others['pictures']:
        row['at'] = {at: [archive.replace('_SP.CPK', '_FR.CPK') for archive in archives] for at, archives in row['at'].items()}
    unseen('another language\'s pictures taken for the Spanish ones', not visual.spanish_places(others))
    return None


def sizes(want, unseen, notes):
    """The size report: written, its sums right, and each thing it must refuse seen."""
    report = size_report.make()
    size_report.write(report)
    wrong = size_report.problems(report)
    want(not wrong, 'the sizes: %s' % wrong[:5])
    if report['states']['now'] is None:
        notes.append('Git, for the sizes of the project')
        return
    told = size_report.as_markdown(report)
    want('Projeto fonte completo' in told and str(report['states']['now']['files']) in told and str(size_report.OUT) not in told, 'the size report does not tell the project')
    stored = {key: held['stored'] for key, held in report['embedded'].items()}
    want(sum(stored.values()) < report['embedded_before_the_comparison'], 'the program would grow more than before the comparison: %s' % stored)
    want(report['embedded']['texts']['stored'] * 3 < report['embedded']['texts']['raw'], 'the texts are not compressed')
    want(report['player'] == dict(report['player'], loose_files=0, downloads=0, cache_bytes=0), 'files for the player beside the program')

    def seen(what, part, change):
        other = copy.deepcopy(report)
        change(other)
        unseen(what, any(part in line for line in size_report.problems(other)))

    def drop(other):
        other['states']['now']['categories']['tests']['bytes'] -= 1

    seen('a category that was counted wrong', 'do not add up', drop)
    seen('a file less in the count', 'do not add up', lambda other: other['states']['now'].update(files=other['states']['now']['files'] - 1))
    seen('a pack that is not in the comparison', 'does not name', lambda other: other['embedded']['graphics'].update(raw=1))
    seen('the same picture two times', 'there twice', lambda other: other['same_twice'].append(['a.pic', 'b.pic']))
    seen('a giant file', 'a.bin has', lambda other: other['too_large'].update({'a.bin': 9 << 20}))
    seen('copies of games', 'copies of games', lambda other: other['cache'].update(games=True))
    seen('a cache without a limit', 'cache/localization has', lambda other: other['cache'].update(bytes=21 << 30))
    for key, line in (('twice', 'there twice'), ('absent', 'is not in it'), ('of_authoring', 'only the authors')):
        seen('a program with resources that are ' + key, line, lambda other, key=key: other['programs'].update(P={key: ['a.pic']}))

    # A made-up program with the pictures as the build puts them, then with one more, one less, and the notes of the authors.
    own = {'texts_sha256': 'a' * 64, 'pictures_sha256': 'b' * 64}
    stamps = b''.join(symbol + b' ' + own[name].encode() + b'\0' for name, symbol in size_report.LISTS.items())
    packs = [file.read_bytes() for file in sorted((LANGUAGE / 'visual').glob('*.pic'))]
    sound = size_report.program(stamps + b''.join(packs), own)
    want(not (sound['absent'] or sound['twice'] or sound['of_authoring']) and sound['resources'] == len(packs), 'a sound program is refused: %s' % {key: sound[key] for key in ('absent', 'twice', 'of_authoring')})
    unseen('a picture two times in the program', len(size_report.program(stamps + b''.join(packs) + packs[0], own)['twice']) == 1)
    unseen('a program without a picture', len(size_report.program(stamps + b''.join(packs[1:]), own)['absent']) == 1)
    unseen('the authors\' notes in the program', 'PICTURES.json' in size_report.program(stamps + b''.join(packs) + (LANGUAGE / 'context' / 'PICTURES.json').read_bytes(), own)['of_authoring'])
    unseen('a program with another translation', size_report.program(stamps, dict(own, texts_sha256='c' * 64))['translation'] == 'de outra vers\u00e3o da tradu\u00e7\u00e3o')
    unseen('a program without the translation', size_report.program(b'MZ' + bytes(200), own)['translation'] == 'sem PT-BR')
    held = {size_report.WINDOWS: {'bytes': 900, 'loaded': 700, 'translation': size_report.CURRENT}, size_report.ZIP: {'bytes': 9, 'program_bytes': 700, 'translation': 'sem PT-BR'}}
    want(len(size_report.as_lines(held, {'loaded': 500})) == 2 and '200 bytes' in size_report.as_lines(held, {'loaded': 500})[1], 'how much the program grew')
    before = {'bytes': 1000, 'loaded': 600, 'sections': {'.text': 100}}
    now = {'bytes': 1600, 'loaded': 900, 'sections': {'.text': 130}, 'text_bytes': 100, 'picture_bytes': 150}
    want(size_report.growth(now, before) == {'file': 600, 'loaded': 300, 'resources': 250, 'rest': 50, 'code': 30}, 'what the program gained, by part')
    want(size_report.growth(dict(now, bytes=5000, loaded=600), before)['loaded'] == 0, 'debug information counted as growth')
    want(size_report.growth(None, before) is None and size_report.growth(now, None) is None, 'a growth told without both programs')
    # What a build prints: the terminal showed the accents as other letters.
    for state in (size_report.CURRENT, 'de outra vers\u00e3o da tradu\u00e7\u00e3o', 'sem PT-BR'):
        lines = size_report.as_lines({size_report.WINDOWS: {'bytes': 900, 'loaded': 700, 'translation': state}, size_report.LINUX: {'bytes': 900, 'loaded': 700, 'translation': state}}, {'loaded': 500})
        want(len(lines) >= 2 and '\n'.join(lines).isascii() and '?' not in ''.join(lines) and 'Executavel Windows compilado' in lines[0] and 'sem depuracao, traducao: ' in lines[0], 'the size of a build in plain letters: %s' % ascii(lines))
    unseen('accents left for the terminal', not size_report.WINDOWS.isascii() and size_report.in_ascii(size_report.WINDOWS) == 'Executavel Windows compilado')
    held[size_report.WINDOWS]['translation'] = 'sem PT-BR'
    unseen('the growth of a program without this translation', len(size_report.as_lines(held, {'loaded': 500})) == 1)
    built_programs(want, unseen, notes, own, report)
    want(all((one['kind'] == size_report.MEASURED) == (one['translation'] == size_report.CURRENT) for one in report['programs'].values()), 'an older program told as the current one')
    if not size_report.files_of(report['before_commit']):
        print('optional: the history of the commit before the translation is not here; its kept measures are used')


def built_programs(want, unseen, notes, own, report):
    """The programs tsr-ptbr-product-tests looked into on each platform: this translation in both, and what they grew by."""
    current = telemetry.stamps(LANGUAGE)
    for platform, name in size_report.PLATFORMS.items():
        if platform not in report['products']:
            notes.append('the built %s program with this translation (tsr-ptbr-product-tests builds it and looks into it)' % platform.capitalize())
    stamps = {name: size_report.LISTS[key].decode() + ' ' + own[key] for name, key in (('texts', 'texts_sha256'), ('pictures', 'pictures_sha256'))}
    made = dict(stamps, whole=True, bytes=900, loaded=700, text_bytes=60, picture_bytes=40, sections={'.text': 300, '.rdata': 200})
    grown = size_report.growth(made, {'bytes': 500, 'loaded': 550, 'sections': {'.text': 280}})
    want(grown == {'file': 400, 'loaded': 150, 'resources': 100, 'rest': 50, 'code': 20}, 'the parts of the growth: %s' % grown)
    want(size_report.growth(made, None) is None and size_report.growth(None, made) is None, 'a growth without two programs')
    want(own != current and report['growth']['linux'] is None, 'a growth of the Linux program, which was never measured before')
    with tempfile.TemporaryDirectory() as folder:
        file = Path(folder) / 'product-windows.json'
        def told(**changes):
            file.write_text(json.dumps(dict(made, **changes)), encoding='utf-8')
            return size_report.products(own, folder)
        want(list(told()) == ['windows'], 'the measures of a sound program')
        unseen('a program with older texts', not told(texts=made['texts'][:-1] + 'c'))
        unseen('a program that is not whole', not told(whole=False))
    # The Linux program is built in UbuntuBuild: its file is not here, its measures are.
    linux = dict(made, bytes=154905984, loaded=35196933)
    held = size_report.with_products({size_report.WINDOWS: {'bytes': 900, 'loaded': 700, 'translation': size_report.CURRENT, 'kind': size_report.MEASURED},
                                      size_report.ZIP: {'bytes': 77, 'translation': size_report.CURRENT, 'kind': size_report.MEASURED}}, {'windows': dict(made, bytes=1), 'linux': linux})
    rows = {line.split(' | ')[0].strip('| '): [cell.strip(' |') for cell in line.split(' | ')] for line in size_report.program_rows(held)}
    want(rows[size_report.LINUX][1].startswith('154.905.984 bytes') and rows[size_report.LINUX][2].startswith('35.196.933 bytes') and rows[size_report.LINUX][3] == '-' and
         rows[size_report.LINUX][5] == size_report.MEASURED, 'the measured Linux program: %s' % rows[size_report.LINUX])
    want(rows[size_report.WINDOWS][1].startswith('900 bytes'), 'the file that is here is told, not older measures: %s' % rows[size_report.WINDOWS])
    want(rows[size_report.ZIP][1:3] == ['-', '-'] and rows[size_report.ZIP][3].startswith('77 bytes'), 'a package told as a program: %s' % rows[size_report.ZIP])
    want(any(size_report.LINUX in line and size_report.NEEDS_BUILD in line for line in size_report.program_rows({})), 'a program that nobody measured')
    for platform, one in report['products'].items():
        name = size_report.PLATFORMS[platform]
        lines = [line for line in size_report.as_markdown(report).splitlines() if name in line]
        want(len(lines) >= 3 and not any(size_report.NEEDS_BUILD in line or '| n/d' in line for line in lines), 'the report contradicts itself about the %s program: %s' % (platform, lines))
    other = copy.deepcopy(report)
    other['products'], other['growth'] = {'linux': linux}, {'linux': None}
    other['programs'].pop(size_report.LINUX, None)
    unseen('a measured program told as not built', any('told as not built' in line for line in size_report.problems(other)))
    for what, part, change in (
            ('a program that grew by more than its resources', 'more than its texts and pictures', {'loaded': 9 << 20}),
            ('a program too small for its translation', 'smaller than the translation', {'sections': {'.text': 300, '.rdata': 90}})):
        other = copy.deepcopy(report)
        other['products'] = {'windows': dict(made, **change)}
        other['growth'] = {'windows': size_report.growth(other['products']['windows'], {'bytes': 500, 'loaded': 550, 'sections': {}})}
        unseen(what, any(part in line for line in size_report.problems(other)))


def installed_versions(known, want, unseen, notes):
    """The installed versions, by the names in their archives; a picture missing from the list is seen, also one of a shared record."""
    import inventory
    import ptbr
    shared = {at.partition('#')[0] for row in known['pictures'] if len({at.partition('#')[0] for at in row['at']}) > 1 for at in row['at']}
    with contextlib.suppress(ptbr.Failed), contextlib.redirect_stdout(io.StringIO()):
        run = ptbr.Run(ptbr.parser().parse_args(['visual']))
        for build in inventory.builds():
            folders, why = run.place_of(build)
            if why:
                notes.append(build)
                continue
            for folder in folders:
                new = visual.undecided(known, build, folder)
                want(not new, '%s has pictures or videos nobody decided about: %s' % (build, new[:5]))
                own = visual.undecided(dict(known, pictures=[], videos=[]), build, folder)
                want(own or folder != folders[0], '%s has no pictures of its own' % build)
                for path in sorted(set(own[:1] + own[-1:] + [path for path in own if path in shared][:1])):
                    less = {kind: [dict(row, at={at: held for at, held in row['at'].items() if at.partition('#')[0] != path}) for row in known[kind]] for kind in ('pictures', 'videos')}
                    unseen('%s, which %s has and the list does not' % (path, build), visual.undecided(dict(known, **less), build, folder) == [path])


def verdict(checks, failures, summary, notes):
    for note in notes:
        print('skipped: ptbr-final: %s is not here' % note)
    for failure in failures[:40]:
        print('  [ptbr-final] %s' % failure)
    if failures:
        print('FAIL ptbr-final: %d checks, %d failed' % (checks, len(failures)))
        return 1
    print('PASS ptbr-final: %d checks; %s' % (checks, summary))
    return 0


def main():
    sys.stdout.reconfigure(encoding='utf-8', errors='replace')
    checks, failures, notes = 0, [], []

    def want(passed, what):
        nonlocal checks
        checks += 1
        if not passed:
            failures.append(what)

    def unseen(what, found):
        want(found, 'counterproof not seen: ' + what)

    parts = (part.partition('=') for part in os.environ.get('TSR_TEST_ONLY', '').split(';'))
    only = [value for name, _, value in parts if name == 'ptbr_final_tests']
    if only == ['versions']:
        installed_versions(visual.inventory(LANGUAGE), want, unseen, notes)
        return verdict(checks, failures, 'the installed versions alone', notes)
    if only == ['sizes']:
        sizes(want, unseen, notes)
        return verdict(checks, failures, 'the size report alone', notes)

    # Offered by the normal program and carried by the packages.
    settings = json.loads(read('localization/pt-BR/language.json'))
    texts, pictures = sorted((LANGUAGE / 'texts').glob('*.json')), sorted((LANGUAGE / 'visual').glob('*.pic'))
    for wrong in offered(settings, texts, pictures) or ['']:
        want(not wrong, wrong)
    for name, value in (('released', False), ('released', 1), ('language', 'pt-PT'), ('letters', '')):
        unseen('language.json with %s %r' % (name, value), offered(dict(settings, **{name: value}), texts, pictures))
    unseen('a translation without texts', offered(settings, [], pictures))
    unseen('a translation without pictures', offered(settings, texts, []))
    carried = [path.relative_to(LANGUAGE).as_posix() for path in LANGUAGE.rglob('*') if path.is_file()]
    want(not wrong_case(carried), 'Linux does not find %s' % wrong_case(carried)[:5])
    unseen('a name with a capital', wrong_case(['visual/gui-Title.pic']) and wrong_case(['context/a.md', 'context/A.md']))
    launcher_build = read('launcher/CMakeLists.txt')
    want(embedded(launcher_build), 'the build does not take the whole translation')
    for place in ('pt-BR/texts/*.json', 'pt-BR/visual/*.pic', 'pt-BR/sources/*.json', 'pt-BR/language.json'):
        unseen('a build without ' + place, not embedded(launcher_build.replace(place, 'pt-BR/none')))
        unseen('the notes of the authors in the program', not embedded(launcher_build.replace(place, place + ' ${PROJECT_SOURCE_DIR}/localization/pt-BR/context/*.json')))
    unseen('texts that are not compressed', not embedded(launcher_build.replace('kPortugueseCorpusFiles=ON', 'kPortugueseCorpusFiles=OFF')))
    for script, guard in (('tools/package.ps1', 'Stop-Tool'), ('tools/package-linux.sh', 'die')):
        source = read(script)
        want(packed(source, guard), '%s packs a program without the translation' % script)
        want(stamped(source, guard), '%s packs a program with an older translation' % script)
        unseen('%s without the stamp' % script, not stamped(source.replace('kPortugueseVisualFiles', 'kOther'), guard) and not stamped(source.replace('has another Portuguese (Brazil) translation', ''), guard))
        unseen('%s without its check' % script, not packed('\n'.join(line for line in source.splitlines() if '"released"' not in line), guard))
    sources = {path: path.read_text(encoding='utf-8', errors='replace') for folder in ('launcher', 'src') for kind in ('*.cpp', '*.h', '*.c') for path in (ROOT / folder).rglob(kind) if 'third_party' not in path.parts}
    for path, source in sources.items():
        want('TSR_PTBR_PREVIEW' not in source, '%s still has a switch that offers the language to developers alone' % path.name)
        shown = ' '.join(re.findall(r'"((?:[^"\\\n]|\\.)*)"', source))
        want(not re.search(r'(portuguese|translation)[^."]{0,40}(is not (yet )?(ready|finished|available)|unfinished|coming soon|experimental)', shown, re.I), '%s tells the player that the translation is not ready' % path.name)

    # Every picture and video decided, and the packs.
    known = visual.inventory(LANGUAGE)
    for wrong in inventory_problems(known)[:20] or ['']:
        want(not wrong, wrong)
    count = Counter(row['state'] for row in known['pictures'])
    want(count[visual.REDRAWN] and sum(count.values()) == len(known['pictures']) and set(count) <= set(visual.STATES), 'the pictures: %s' % dict(count))
    want(len(known['videos']) == 13, '%d videos are decided' % len(known['videos']))
    want(not visual.foreign(known), 'pictures of another language that Portuguese shows: %s' % visual.foreign(known)[:5])
    want(not visual.contradicted(known), 'kept as the same everywhere, and redrawn by a version: %s' % visual.contradicted(known)[:5])
    slots = copy.deepcopy(known)
    for row in slots['pictures']:
        row.update({'why': 'prop'} if row.get('why') == 'prop-chinese' else {})
    unseen('a prop with a Chinese label called the same everywhere', visual.contradicted(slots))
    next(row for row in slots['pictures'] if row['state'] == visual.REDRAWN)['state'] = visual.OTHER
    unseen('a picture Portuguese shows, left as another language\'s', visual.foreign(slots))
    held = visual.packs(LANGUAGE)
    want(not visual.disagreements(known, held), 'packs and decisions disagree: %s' % visual.disagreements(known, held)[:5])
    unseen('a pack that is gone', visual.disagreements(known, [path for path in held if path != 'gui/title.ftx']) == ['gui/title.ftx'])
    unseen('a pack nobody decided', visual.disagreements(known, list(held) + ['gui/none.ftx']) == ['gui/none.ftx'])
    spanish_scope(known, held, want, unseen)
    sizes(want, unseen, notes)
    changed = copy.deepcopy(known)
    first = next(row for row in changed['pictures'] if row['state'] == visual.REDRAWN)
    changed['pictures'].append(dict(first, state='no words'))
    unseen('a picture with two decisions', inventory_problems(changed))
    changed['pictures'].pop()
    next(row for row in changed['pictures'] if row['state'] == visual.KEPT)['why'] = 'because'
    unseen('a picture kept without a reason', len(inventory_problems(changed)) == 1)
    changed['videos'][0]['state'] = 'redrawn'
    unseen('a video with words', len(inventory_problems(changed)) == 2)
    total = 0
    for file in pictures:
        data = file.read_bytes()
        total += len(data)
        for wrong in pack_problems(file.name, data) or ['']:
            want(not wrong, wrong)
    want(total <= MOST_PACKS, 'the packs have %d bytes' % total)
    whole = (LANGUAGE / 'visual' / 'gui-title.pic').read_bytes()
    unseen('a pack under another name', pack_problems('gui-other.pic', whole))
    for what, data in (('a cut pack', whole[:-9]), ('a damaged pack', whole[:-40] + bytes([whole[-40] ^ 255]) + whole[-39:]), ('an empty pack', b'')):
        with contextlib.suppress(picture_pack.PackError):  # refused, as it has to be
            path, targets = picture_pack.read(data)
            again = picture_pack.read(whole)[1]
            unseen(what, [target['blocks'] for target in targets] != [target['blocks'] for target in again])
    icons = {picture_pack.read(file.read_bytes())[0]: {target['icons'] for target in picture_pack.read(file.read_bytes())[1]} for file in pictures}
    want({picture_pack.OWN_ICONS, picture_pack.XBOX_ICONS} <= icons.get('gui/interface.ftx', set()), 'the interface is not redrawn for both sets of icons')
    want(all(picture_pack.OWN_ICONS in kinds for kinds in icons.values()), 'a picture is redrawn for the Xbox icons alone')

    installed_versions(known, want, unseen, notes)

    # Nothing of the game, and no second copy of its files.
    for file in LANGUAGE.rglob('*'):
        want(file.is_dir() or file.suffix.lower() not in OF_THE_GAME, '%s is a file of the game or a picture' % file.name)
    want(not (ROOT / 'cache' / 'localization' / 'games').exists() or not any((ROOT / 'cache' / 'localization' / 'games').iterdir()), 'copies of games are in cache/localization/games again')

    # The documents.
    listed = documents()
    want(len(listed) >= 30, 'only %d documents were found' % len(listed))
    for path in listed:
        text = read(path)
        found = outdated(text)
        want(not found, '%s still says that there is no translation: %s' % (path, found))
        want(not WORLDWIDE.search(' '.join(text.split())), '%s claims more than a translation made for this port' % path)
        if path.endswith('.md') and not path.startswith('server/'):
            bad = broken_links(path, text)
            want(not bad, '%s: links to nothing: %s' % (path, bad[:5]))
    for path, parts in TOLD.items():
        text = read(path)
        for part in parts:
            want(part in text, '%s does not say %r' % (path, part))
    for path in PLAYERS:
        told = NOT_FOR_PLAYERS.search(read(path))
        want(not told, '%s tells players how it was made: %s' % (path, told and told[0]))
    for pattern, sentence in OUTDATED.items():
        unseen('an old statement in a document: ' + sentence, pattern in outdated('It works.\n' + sentence))
    for sentence in ('Brazilian Portuguese is included as an exclusive built-in translation.', 'The translation is not a dub.', 'Direct3D 11 is not offered.'):
        want(not outdated(sentence), 'a true sentence is taken for an old one: ' + sentence)
    unseen('a link to a file that is gone', broken_links('README.md', '[a](docs/NONE.md)') == ['docs/NONE.md'])
    unseen('a link to a heading that is gone', broken_links('README.md', '[a](docs/MODS.md#none-at-all)') == ['docs/MODS.md#none-at-all'])
    unseen('a claim about the whole world', WORLDWIDE.search('The only Brazilian Portuguese translation in the world'))
    # The documents that a tool writes come from texts that are true as well.
    for path in ('tools/localization/plans.py', 'tools/localization/ptbr.py', 'tools/localization/localize.py', 'tools/localization/visual.py'):
        want(not outdated(read(path)), '%s would write an old statement again: %s' % (path, outdated(read(path))))

    return verdict(checks, failures, '%d pictures, %d redrawn, %d videos, %d documents' % (len(known['pictures']), count[visual.REDRAWN], len(known['videos']), len(listed)), notes)


if __name__ == '__main__':
    sys.exit(main())
