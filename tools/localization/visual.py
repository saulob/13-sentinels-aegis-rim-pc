"""The game's pictures that may hold words: which ones each language replaces, previews, and the pack of one that was
redrawn. A pack (picture_pack.py) has the redrawn blocks alone, never the game's picture."""
import hashlib
import io
import sys
from collections import defaultdict
from pathlib import Path

import catalog as cat
import picture_pack
import storage
from game import PROFILES, Archive, GameError, Pack, ROOT, archives_of, build_of, stored, suffix

sys.path.insert(0, str(ROOT / 'scripts' / 'prompts'))
import ftex  # noqa: E402

FONTS = ('other/font.ftx', 'other/fontbt.ftx', 'other/fontdigi.ftx')
HELD_BY_THE_PORT = ('gui/title.mbs',)  # Exit Game and True Ultrawide change it while the game runs
SHARED_WITH_THE_PORT = ('gui/title.ftx',)  # only its letters may be redrawn; the port refuses anything else
REDRAWN, KEPT, OTHER = 'redrawn', 'kept', 'other language'
ORIGINAL, TRANSLATED, ADDED = 'original art kept', 'kept in Portuguese', 'added'  # what the comparison with the official Spanish decided
REPLACED = ('english', 'japanese', 'schinese', 'tchinese')  # the languages Portuguese takes the place of
LEFT_ALONE = ('prop', 'scenery')  # reasons that say so of every western language
STATES = ('redrawn', 'kept', 'other language', 'no words')
CERTAIN, LIKELY, UNKNOWN = 'another picture in another language', 'in a folder of menus or manuals', 'needs a look'
MENU_FOLDERS = ('gui/', 'manual/')


def _stored(archive, entry):
    return hashlib.sha256(stored(archive.where(entry))).hexdigest()


def candidates(key, folder):
    """[{path, archives, evidence, held}] of the pictures of an installed version, by what its languages have in their place."""
    held = defaultdict(dict)
    names = [build_of(key)['regional_archive']] + [name for name in build_of(key)['extra_files'] if name.endswith('.CPK')]
    for name in names:
        file = Path(folder) / name
        if not file.is_file():
            continue
        archive = Archive(file)
        for path, entry in archive.by_path.items():
            if path.endswith('.ftx') and path not in FONTS:
                held[path][name] = (entry['size'], archive, entry)
    rows = []
    for path, places in sorted(held.items()):
        languages = {suffix(name) for name in places}
        differs = len(languages) > 1 and (len({size for size, _, _ in places.values()}) > 1 or len({_stored(a, e) for _, a, e in places.values()}) > 1)
        evidence = CERTAIN if differs else LIKELY if path.startswith(MENU_FOLDERS) else UNKNOWN
        rows.append({'path': path, 'archives': sorted(places), 'evidence': evidence, 'held_by_the_port': path in HELD_BY_THE_PORT, 'letters_only': path in SHARED_WITH_THE_PORT})
    return rows


def preview(game, path, out):
    """Every picture of a texture file as PNG; needs Pillow, which only this command does."""
    data, made = game.read(path), []
    for texture in ftex.textures(data):
        if texture['dfmt'] not in ftex.DXGI:
            continue
        name = '%s-%s.png' % (path.replace('/', '_').rsplit('.', 1)[0], texture['name'].replace('.gnf', ''))
        held = io.BytesIO()
        ftex.decode(data, texture).save(held, 'PNG')
        storage.write(Path(out) / name, held.getvalue())
        made.append(name)
    return made


def redrawn(data, name, picture):
    """The texture file with one of its pictures redrawn; blocks that stay the same keep their bytes."""
    import numpy
    import patch_ftx
    from PIL import Image
    texture = next((t for t in ftex.textures(data) if t['name'].replace('.gnf', '') == name.replace('.gnf', '')), None)
    if texture is None:
        raise GameError('no picture %s in the file' % name)
    if ftex.DFMT.get(texture['dfmt']) != 'BC7':
        raise GameError('only BC7 pictures can be redrawn')
    old, new = numpy.asarray(ftex.decode(data, texture)), numpy.asarray(Image.open(str(picture)).convert('RGBA'))
    if old.shape != new.shape:
        raise GameError('the redrawn picture has another size')
    changed = numpy.any(old != new, axis=2)
    if not changed.any():
        raise GameError('nothing was redrawn')
    return patch_ftx.patch(data, texture, new, changed)[0]


def write_visual(out, path, versions):
    """versions: [(icons, the game's file, the redrawn one)]. Those of other versions that the pack already has stay."""
    path = path.lower()
    if path in HELD_BY_THE_PORT or path in FONTS:
        raise GameError('%s is made by the port itself' % path)
    try:
        made = [picture_pack.target(icons, old, new) for icons, old, new in versions]
        before = []
        if Path(out).is_file():
            held, before = picture_pack.read(Path(out).read_bytes())
            if held != path:
                raise GameError('%s is the pack of %s' % (Path(out).name, held))
        new = {(one['icons'], one['before']) for one in made}
        data = picture_pack.write(path, [one for one in before if (one['icons'], one['before']) not in new] + made)
    except picture_pack.PackError as problem:
        raise GameError('%s: %s' % (path, problem)) from problem
    storage.write(out, data, durable=True)
    return len(data)


def packs(language):
    """{path: its targets} of every pack of a language's folder."""
    out = {}
    for file in sorted((Path(language) / 'visual').glob('*.pic')):
        try:
            path, targets = picture_pack.read(file.read_bytes())
        except picture_pack.PackError as problem:
            raise GameError('%s: %s' % (file.name, problem)) from problem
        if path in out:
            raise GameError('%s has two packs' % path)
        out[path] = targets
    return out


def inventory(language):
    """Every picture and video of the game with what was decided about it, from context/PICTURES.json."""
    data = cat.read_json(Path(language) / 'context' / 'PICTURES.json')
    for row in data['pictures']:
        if row['state'] not in STATES or (row['state'] == KEPT and row.get('why') not in data['why']):
            raise GameError('PICTURES.json: %s has no decision' % next(iter(row['at'])))
    return data


def pictures_in(key, folder):
    """{archive: its pictures and videos} of an installed version."""
    out = {}
    for name in [build_of(key)['regional_archive']] + [name for name in build_of(key)['extra_files'] if name.endswith('.CPK')]:
        file = Path(folder) / name
        held = Archive(file).by_path if file.is_file() else Pack(file).by_path if Pack.is_here(file) else ()
        out[name] = [path for path in held if path.endswith(('.ftx', '.usm'))]
    return out


def undecided(known, key, folder):
    """The pictures and videos of an installed version that nobody decided about in the archive they are in: another archive
    may have another picture under the same name."""
    places, out = defaultdict(set), set()
    for row in known['pictures'] + known['videos']:
        for at, archives in row['at'].items():
            for archive in archives:
                places[archive].add(at.partition('#')[0])
    for name, paths in pictures_in(key, folder).items():
        own = '%s/%s' % (key, name)
        out |= set(paths) - places[own if own in places else '%s-1.00/%s' % (key.partition('-')[0], name)]
    return sorted(out)


def foreign(known):
    """Pictures left as another language's that lie in an archive the game reads while it is in Portuguese."""
    read = {(title, name) for title, held in PROFILES.items() for version in held['versions'] for language in REPLACED
            for name in archives_of('%s-%s' % (title, version), language)}
    return sorted({at for row in known['pictures'] if row['state'] == OTHER for at, archives in row['at'].items() for archive in archives
                   if (archive.partition('-')[0], archive.partition('/')[2]) in read})


def contradicted(known):
    """Pictures kept because the official languages leave them alone, where a version has another picture for that very reason."""
    held = defaultdict(set)
    for row in known['pictures']:
        if row['state'] == KEPT and row['why'] in LEFT_ALONE:
            for at in row['at']:
                held[at, row['why']].add(row['sha'])
    return sorted({at for (at, _), pictures in held.items() if len(pictures) > 1})


def disagreements(known, held):
    """Packs of pictures that the inventory does not call redrawn, and the other way round."""
    redrawn = {at.partition('#')[0] for row in known['pictures'] if row['state'] == REDRAWN for at in row['at']}
    return sorted(redrawn ^ set(held))


def spanish_places(known):
    """The places where the official Spanish has a picture of its own instead of the English one."""
    shown = defaultdict(lambda: defaultdict(set))
    for row in known['pictures']:
        for at, archives in row['at'].items():
            for archive in archives:
                build, _, name = archive.partition('/')
                if suffix(name) in ('SP', 'US'):
                    shown[at, build][suffix(name)].add(row.get('sha'))
    return {at for (at, _), held in shown.items() if held['SP'] - held['US']}


def decisions(language):
    """{picture file: what context/SPANISH_PARITY.json decided}, with everything it says; None for a language that was not compared."""
    file = Path(language) / 'context' / 'SPANISH_PARITY.json'
    return {row['original']: row for row in cat.read_json(file)['pictures']} if file.is_file() else None


def against_spanish(known, held, decided):
    """What of the Portuguese pictures differs from the scope of the official Spanish without a decision. held: the paths of the packs."""
    own = spanish_places(known)
    redrawn = {at for row in known['pictures'] if row['state'] == REDRAWN for at in row['at']}
    out = ['%s: the official Spanish translates it and Portuguese does not' % at for at in sorted(own - redrawn)]
    files = {at.partition('#')[0] for at in own}
    for path in sorted(set(held) | set(decided)):
        row = decided.get(path)
        if row is None:
            out.append('%s: redrawn without a comparison with the official Spanish' % path)
        elif row['decision'] not in (ORIGINAL, TRANSLATED, ADDED) or not row.get('why') or not row.get('function'):
            out.append('%s: no decision, function or reason' % path)
        elif (row['decision'] == ORIGINAL) == (path in held):
            out.append('%s: %s' % (path, 'art of the game that has a pack' if path in held else 'a translated picture without its pack'))
        elif row['decision'] == ORIGINAL and path in files:
            out.append('%s: left as it is where the official Spanish translates' % path)
        elif row['spanish_translates'] != (path in files) and row['spanish'] != 'layout':
            out.append('%s: what it says of the official Spanish is not so' % path)
    return out


def of_versions(known):
    """{version: {state: pictures}, with its videos}, a picture once for each place it has in the version."""
    out = {}
    for kind in ('pictures', 'videos'):
        for row in known[kind]:
            for archives in row['at'].values():
                for build in {archive.partition('/')[0] for archive in archives}:
                    count = out.setdefault(build, {})
                    state = row['state'] if kind == 'pictures' else 'videos'
                    count[state] = count.get(state, 0) + 1
    return {build: dict(sorted(count.items())) for build, count in sorted(out.items())}


def write_report(out, rows, known=None):
    decided = of_versions(known) if known else {}
    cat.write_json(Path(out) / 'visual.json', {'format': 1, 'pictures': rows, 'decided': decided}, durable=False)
