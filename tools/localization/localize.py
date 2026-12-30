#!/usr/bin/env python3
"""Translating the game's texts: from the player's own copy to a mod folder the launcher installs. docs/LOCALIZATION.md
describes the whole way. Python 3.8 or newer, standard library only. The game is only read, and its texts are written to
the work folder alone, which must not be shared or committed.

    localize.py extract  --target BUILD GAME [UPDATE...] --work WORK [--language LANG]   catalogs to translate in
    localize.py import   --work WORK --language LANG                                     their translations into LANG
    localize.py validate --work WORK [--work WORK2...] --language LANG                   every rule, on what LANG holds
    localize.py build    --target BUILD GAME [UPDATE...] --language LANG --out FOLDER [--allow-missing]   the mod folder
    localize.py report   --work WORK [--language LANG] [--against WORK2] [--json FILE]   counts and coverage

BUILD is a game folder's name, such as CUSA19620-1.00; GAME is the folder with eboot.bin and the .CPK files, UPDATE an
extracted update of it. LANG is a folder of localization/, such as localization/pt-BR.
"""
import argparse
import re
import shutil
import sys
import tempfile
from collections import Counter
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import catalog as cat  # noqa: E402
import fmsb  # noqa: E402
import glyphs  # noqa: E402
import markup  # noqa: E402
from game import Game, GameError, LANGUAGES, ROOT, sha256  # noqa: E402

MANIFEST_FORMAT = 1  # launcher/mods/mod_manifest.h
WORD = re.compile(r"[^\W\d_]+(?:['\u2019-][^\W\d_]+)*")
SHOWN = 40  # problems printed; the rest is counted


class Failed(Exception):
    pass


def inside(path, folder):
    path, folder = Path(path).resolve(), Path(folder).resolve()
    return path == folder or folder in path.parents


def keep_private(folder, what):
    """The game's texts, letters and textures never end up in the repository."""
    if inside(folder, ROOT) and not inside(folder, ROOT / 'cache'):
        raise Failed('%s holds the game\'s own files: put it outside of the repository, or in cache/' % what)


def words(text):
    return len(WORD.findall(markup.visible(text)))


# ------------------------------------------------------------------------ extract

def open_target(target, language='english'):
    if len(target) < 2:
        raise Failed('--target needs a build and its game folder')
    return Game(target[1:], target[0], language)


def font_letters(pages):
    """{font: the letters below U+0100 it draws}."""
    return {name: ''.join(chr(code) for code in range(0x20, 0x100) if glyphs.has(page, chr(code)))
            for (name, _), page in zip(glyphs.FONTS, pages)}


def drawn_by(fonts, punctuation, characters, settings):
    """Whether the game can show a character once the language's letters are added to its fonts."""
    letters = set(fonts['font']) & set(fonts['fontbt']) | set(punctuation) | set(characters) | set(settings.get('letters', ''))
    return letters.__contains__


def widest_lines(target, game, texts, widths):
    """{table: the widest line any of the game's own languages has there}, which is known to fit."""
    widest = {}
    for language in LANGUAGES:
        try:
            own = texts if language == game.language else Game(target[1:], target[0], language).text_tables()[0]
        except GameError:
            continue  # this copy does not have the language
        for table, records in own.items():
            if table in texts:
                widest[table] = max([widest.get(table, 0)] + [markup.width(record, widths) for record in records])
    return widest


def shown_characters(texts):
    return {c for records in texts.values() for record in records for c in markup.visible(record)} - {'\n'}


def extract(args):
    keep_private(args.work, 'the work folder')
    settings = cat.read_language(args.language) if args.language else {}
    game = open_target(args.target, settings.get('replaces_language', 'english'))
    if any(inside(args.work, folder) for folder in game.folders):
        raise Failed('the work folder cannot be in the game\'s folder')
    done = cat.read_translations(args.language) if args.language else {}
    old = Path(args.work) / 'catalog'
    if old.is_dir() and not args.replace:
        raise Failed('%s already has catalogs; --replace writes them again and loses what was not imported' % args.work)
    texts, left = game.text_tables()
    pages = glyphs.read_pages(game.boot_image(args.image), game.key, game.language)
    punctuation = glyphs.punctuation(game.boot_image(args.image), game.key, game.language)
    widths = dict(glyphs.widths(pages[0]), **punctuation)
    widest = widest_lines(args.target, game, texts, widths)
    if old.is_dir():
        shutil.rmtree(str(old))
    tables = {}
    for table, records in texts.items():
        names = cat.ids(table, records)
        tables[table] = {'sha256': sha256(game.read(table)), 'records': len(records), 'widest_line': widest[table],
                         'ids': [n for n, text in zip(names, records) if text]}
        cat.write_json(Path(args.work) / 'catalog' / (cat.stem(table) + '.json'),
                       cat.make(table, records, done.get(table, {}), game.key, settings.get('language', '')))
    cat.write_json(Path(args.work) / 'inventory.json', {
        'format': cat.FORMAT, 'game': game.key, 'source_language': game.language, 'tables': tables,
        'left_in_japanese': left, 'characters': ''.join(sorted(shown_characters(texts))), 'fonts': font_letters(pages),
        'punctuation': ''.join(sorted(punctuation)), 'widths': widths,
        'textures': game.paths('.ftx'), 'font_files': game.paths('.otf', '.ttf')})
    print('%s: %d tables, %d texts in %s' % (game.key, len(tables), sum(len(t['ids']) for t in tables.values()), Path(args.work) / 'catalog'))
    print('These are the game\'s own texts: keep the folder to yourself.')


# ----------------------------------------------------------------------- validate

class Work:
    def __init__(self, folder):
        self.folder = Path(folder)
        self.inventory = cat.read_json(self.folder / 'inventory.json')
        self.tables = cat.read_work(folder)
        self.known = {table: set(info['ids']) for table, info in self.inventory['tables'].items()}

    def drawable(self, settings):
        return drawn_by(self.inventory['fonts'], self.inventory['punctuation'], self.inventory['characters'], settings)

    def width_problems(self, table, text):
        width, most = markup.width(text, self.inventory['widths']), self.inventory['tables'][table]['widest_line']
        if width > most:
            yield markup.WARNING, 'width', 'a line %d wide; the widest of the game here is %d' % (width, most)


def glossary_problems(terms, source, text):
    for term in terms:
        if re.search(r'\b%s\b' % re.escape(term['source']), source, re.IGNORECASE) and term['translation'].lower() not in text.lower():
            yield markup.WARNING, 'glossary', '"%s" is "%s" in the glossary' % (term['source'], term['translation'])


def text_problems(settings, drawable, source, text):
    return markup.check(source, text, drawable) + list(glossary_problems(settings['glossary'], source, text))


def work_problems(work, settings):
    """What is wrong in the catalogs themselves, and the translations they hold: ([(level, id, code, message)], {table: ...})."""
    problems, found, drawable = [], {}, work.drawable(settings)
    for table, entries in work.tables.items():
        for name, entry in entries.items():
            if name not in work.known.get(table, ()):
                problems.append((markup.ERROR, name, 'id', 'the game has no such text in %s' % table))
                continue
            if cat.ids(table, [entry['source']])[0].rsplit('-', 1)[0] != name.rsplit('-', 1)[0]:
                problems.append((markup.ERROR, name, 'source', 'the original text was edited; the translation goes in "translation"'))
                continue
            if not entry.get('translation'):
                continue
            state = entry.get('state') or 'translated'
            if state not in cat.STATES:
                problems.append((markup.ERROR, name, 'state', 'the state is one of ' + ', '.join(cat.STATES)))
                continue
            problems += [(level, name, code, text) for level, code, text in text_problems(settings, drawable, entry['source'], entry['translation'])]
            problems += [(level, name, code, text) for level, code, text in work.width_problems(table, entry['translation'])]
            found.setdefault(table, {})[name] = {'text': entry['translation'], 'state': state}
    return problems, found


def language_problems(works, settings, translations):
    """The same for a language folder. A text only another version has is no problem; one no version has is."""
    problems = []
    for table, entries in translations.items():
        for name, entry in entries.items():
            holder = next((work for work in works if name in work.tables.get(table, {})), None)
            if holder is None:
                problems.append((markup.ERROR, name, 'id', 'no version of the game given has this text in %s' % table))
                continue
            source = holder.tables[table][name]['source']
            problems += [(level, name, code, text) for level, code, text in text_problems(settings, holder.drawable(settings), source, entry['text'])]
            problems += [(level, name, code, text) for level, code, text in holder.width_problems(table, entry['text'])]
    return problems


def show(problems):
    order = sorted(problems, key=lambda p: (p[0] != markup.ERROR, p[1]))
    for level, name, code, message in order[:SHOWN]:
        print('%s: %s [%s] %s' % (level, name, code, message))
    if len(order) > SHOWN:
        print('... %d more' % (len(order) - SHOWN))
    errors = sum(level == markup.ERROR for level, *_ in problems)
    print('%d errors, %d warnings' % (errors, len(problems) - errors))
    return errors


def import_work(args):
    settings = cat.read_language(args.language)
    problems, found = work_problems(Work(args.work[0]), settings)
    if show(problems):
        raise Failed('nothing was imported')
    current = cat.read_translations(args.language)
    changed = 0
    for table, entries in found.items():
        merged = dict(current.get(table, {}))
        changed += sum(merged.get(name) != entry for name, entry in entries.items())
        merged.update(entries)
        cat.write_translations(args.language, table, merged)
    print('%d translations, %d new or changed, in %s' % (sum(map(len, found.values())), changed, Path(args.language) / 'texts'))


def validate(args):
    settings = cat.read_language(args.language)
    works = [Work(folder) for folder in args.work]
    translations = cat.read_translations(args.language)
    errors = show(language_problems(works, settings, translations))
    missing = {table: len(info['ids']) - sum(name in info['ids'] for name in translations.get(table, {}))
               for table, info in ((t, dict(ids=set(i['ids']))) for t, i in works[0].inventory['tables'].items())}
    print('%d texts of %s are not translated' % (sum(missing.values()), works[0].inventory['game']))
    if errors:
        raise Failed('the translation has errors')


# -------------------------------------------------------------------------- build

def translate_tables(game, texts, translations, settings, allow_missing, drawable):
    """({table: bytes} of the tables a translation changes in one build, how many texts it leaves)."""
    out, missing, problems = {}, 0, []
    for table, records in texts.items():
        entries = translations.get(table, {})
        translated = list(records)
        for index, name in enumerate(cat.ids(table, records)):
            if not records[index]:
                continue
            if name not in entries or entries[name]['state'] not in cat.SHOWN:
                missing += 1
                continue
            text = entries[name]['text']
            problems += [(level, name, code, why) for level, code, why in text_problems(settings, drawable, records[index], text)]
            translated[index] = text
        if translated != records:
            out[table] = fmsb.build(translated)
            if fmsb.parse(out[table]) != translated:
                raise Failed('%s does not read back as it was written' % table)
    if any(level == markup.ERROR for level, *_ in problems):
        show(problems)
        raise Failed('the translation has errors')
    if missing and not allow_missing:
        raise Failed('%d texts of %s are not translated; --allow-missing leaves them in %s' % (missing, game.key, game.language))
    return out, missing


def add_letters(game, image, letters):
    """({font file: bytes}, [glyph records]) that give the game's fonts the letters they lack."""
    files, records = {}, []
    edition, _ = glyphs.tables(game.key, game.language)
    for (name, path), font, page in zip(glyphs.FONTS, edition.fonts, glyphs.read_pages(image, game.key, game.language)):
        if all(glyphs.has(page, letter) for letter in letters):
            continue
        files[path], added = glyphs.compose(game.read(path), page, letters, font.cell_height, edition.free_row)
        records += [{'font': name, 'code': ord(letter), 'record': data.hex()} for letter, data in sorted(added.items())]
    return files, records


def build_mod(args):
    settings = cat.read_language(args.language)
    translations = cat.read_translations(args.language)
    if not translations:
        raise Failed('%s has no translations yet' % args.language)
    out = Path(args.out)
    keep_private(out, 'the mod')
    images = dict(pair.split('=', 1) for pair in args.image or [])
    games = [open_target(target, settings['replaces_language']) for target in args.target]
    if any(inside(out, folder) for game in games for folder in game.folders):
        raise Failed('the mod cannot be written into the game\'s folder')
    if out.exists() and any(out.iterdir()):
        if not (out / 'manifest.json').is_file() or cat.read_json(out / 'manifest.json').get('id') != settings['mod']['id']:
            raise Failed('%s holds other files' % out)
    letters = settings.get('letters', '')
    glyph_records, versions = None, {}  # versions: {path: {bytes: [build]}}
    for game in games:
        image = game.boot_image(images.get(game.key))
        texts, _ = game.text_tables()
        drawable = drawn_by(font_letters(glyphs.read_pages(image, game.key, game.language)),
                            glyphs.punctuation(image, game.key, game.language), shown_characters(texts), settings)
        files, missing = translate_tables(game, texts, translations, settings, args.allow_missing, drawable)
        added, records = add_letters(game, image, letters)
        if glyph_records not in (None, records):
            raise Failed('the builds\' fonts differ: make a mod for each')
        glyph_records = records
        files.update(added)
        for path, data in files.items():
            versions.setdefault(path, {}).setdefault(data, []).append(game.key)
        print('%s: %d files, %d letters added, %d texts left in %s' % (game.key, len(files), len(records), missing, game.language))
    if not any(path.endswith('.fms') for path in versions):
        raise Failed('the translation changes nothing in the game')
    out.parent.mkdir(parents=True, exist_ok=True)
    holder = Path(tempfile.mkdtemp(prefix=out.name + '.', dir=str(out.parent)))
    try:
        write_mod(holder / 'new', games, settings, versions, glyph_records)
        replace(out, holder / 'new', holder / 'old')
    finally:
        if out.exists() or not (holder / 'old').exists():  # else the earlier mod is still in there
            shutil.rmtree(str(holder), ignore_errors=True)
    print('%s: install it on the launcher\'s Mods page, From extracted folder...' % out)


def replace(out, new, old):
    if out.exists():
        out.rename(old)
    try:
        new.rename(out)
    except OSError:
        if old.exists():
            old.rename(out)
        raise


def write_mod(folder, games, settings, versions, glyph_records):
    keys, resources = [game.key for game in games], []
    for path in sorted(versions):
        for data, builds in versions[path].items():
            file = 'resources/' + (path if len(versions[path]) == 1 else builds[0] + '/' + path)
            (folder / file).parent.mkdir(parents=True, exist_ok=True)
            (folder / file).write_bytes(data)
            resource = {'path': path, 'file': file, 'size': len(data), 'sha256': sha256(data)}
            if builds != keys:
                resource['builds'] = builds
            resource['sources'] = {game.key: sha256(game.read(path)) for game in games if game.key in builds}
            resources.append(resource)
    mod = settings['mod']
    manifest = {'format': MANIFEST_FORMAT, 'id': mod['id'], 'name': mod['name'], 'version': mod['version'], 'author': mod['author'],
                'description': mod['description'], 'type': 'translation', 'language': settings['language'],
                'language_name': settings['language_name'], 'replaces_language': settings['replaces_language'], 'builds': keys,
                'priority': 0, 'glyphs': glyph_records, 'resources': resources}
    if not glyph_records:
        del manifest['glyphs']
    cat.write_json(folder / 'manifest.json', manifest)
    for resource in resources:
        if sha256((folder / resource['file']).read_bytes()) != resource['sha256']:
            raise Failed('%s does not read back as it was written' % resource['file'])


# ------------------------------------------------------------------------- report

def measure(work, translations):
    rows, unique = {}, set()
    for table, entries in sorted(work.tables.items()):
        texts = [entry['source'] for entry in entries.values()]
        done = translations.get(table, {})
        states = Counter(done[name]['state'] for name in entries if name in done)
        unique.update(texts)
        rows[table] = {'kind': cat.KINDS.get(cat.stem(table), 'unknown'), 'records': work.inventory['tables'][table]['records'],
                       'texts': len(texts), 'unique': len(set(texts)), 'words': sum(map(words, texts)),
                       'characters': sum(len(markup.visible(text)) for text in texts),
                       'translated': sum(states[state] for state in cat.SHOWN), 'reviewed': states['reviewed'] + states['validated']}
    total = {key: sum(row[key] for row in rows.values()) for key in ('records', 'texts', 'words', 'characters', 'translated', 'reviewed')}
    total['unique'] = len(unique)
    total['words_of_unique'] = sum(map(words, unique))
    return rows, total


def report(args):
    work = Work(args.work[0])
    settings = cat.read_language(args.language) if args.language else {}
    translations = cat.read_translations(args.language) if args.language else {}
    rows, total = measure(work, translations)
    out = {'game': work.inventory['game'], 'tables': rows, 'total': total,
           'textures': dict(Counter(path.split('/')[0] for path in work.inventory['textures'])),
           'font_files': len(work.inventory['font_files'])}
    print('%s, %s' % (out['game'], work.inventory['source_language']))
    line = '%-24s %8s %8s %8s %8s %10s %10s %9s'
    print(line % ('table', 'records', 'texts', 'unique', 'words', 'characters', 'translated', 'reviewed'))
    for name, row in list(rows.items()) + [('total', total)]:
        print(line % (cat.stem(name), row['records'], row['texts'], row['unique'], row['words'], row['characters'], row['translated'], row['reviewed']))
    print('%d words when equal texts are counted once' % total['words_of_unique'])
    print('%d tables no version of the game translates are not counted' % len(work.inventory['left_in_japanese']))
    print('textures: ' + ', '.join('%s %d' % item for item in sorted(out['textures'].items())))
    letters = settings.get('letters', '')
    if letters:
        out['letters_missing'] = {font: ''.join(sorted(set(letters) - set(has))) for font, has in work.inventory['fonts'].items()}
        for font, missing in out['letters_missing'].items():
            print('%s: %s' % (font, 'has every letter of %s' % settings['language'] if not missing else 'lacks ' + ' '.join(missing)))
    if args.against:
        other = Work(args.against)
        out['against'] = {'game': other.inventory['game'], 'tables': {}}
        for table in sorted(set(work.known) | set(other.known)):
            mine, theirs = work.known.get(table, set()), other.known.get(table, set())
            if mine != theirs:
                out['against']['tables'][table] = {'only_here': len(mine - theirs), 'only_there': len(theirs - mine)}
                print('%s: %d texts only in %s, %d only in %s' % (table, len(mine - theirs), work.inventory['game'], len(theirs - mine), other.inventory['game']))
        out['against']['shared'] = sum(len(work.known.get(t, set()) & ids) for t, ids in other.known.items())
        print('%d texts are the same in both' % out['against']['shared'])
    if args.json:
        cat.write_json(args.json, out)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest='command', required=True)
    one = commands.add_parser('extract')
    one.add_argument('--target', nargs='+', required=True)
    one.add_argument('--work', required=True)
    one.add_argument('--language')
    one.add_argument('--image')
    one.add_argument('--replace', action='store_true')
    one.set_defaults(run=extract)
    for name, run in (('import', import_work), ('validate', validate), ('report', report)):
        one = commands.add_parser(name)
        one.add_argument('--work', action='append', required=True)
        one.add_argument('--language', required=name != 'report')
        if name == 'report':
            one.add_argument('--against')
            one.add_argument('--json')
        one.set_defaults(run=run)
    one = commands.add_parser('build')
    one.add_argument('--target', nargs='+', action='append', required=True)
    one.add_argument('--language', required=True)
    one.add_argument('--out', required=True)
    one.add_argument('--image', action='append', help='BUILD=boot.bin, when it is not next to the game')
    one.add_argument('--allow-missing', action='store_true')
    one.set_defaults(run=build_mod)
    args = parser.parse_args(argv)
    for stream in (sys.stdout, sys.stderr):
        try:
            stream.reconfigure(encoding='utf-8', errors='replace')
        except AttributeError:
            pass
    try:
        args.run(args)
    except (Failed, cat.CatalogError, GameError, glyphs.GlyphError, fmsb.TableError, OSError) as error:
        print('localize: %s' % error, file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
