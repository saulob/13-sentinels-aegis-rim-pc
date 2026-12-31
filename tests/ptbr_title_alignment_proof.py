"""The title menu in Brazilian Portuguese as pictures, composed offline from the game's own title textures, the port's resources
and the frames that tsr-ptbr-title-alignment-tests wrote on Windows, on Linux or on both. Each row is measured in the composed
picture and its letters against the ones of the original atlas; the menu as it was before has to be refused, and so has a
picture with a black rectangle, a filled letter, light beside the letters, a text drawn twice or a solid band. No picture is a
capture of the running game: what is seen here is told of the port's files and of this composition. Pictures stay in the
folder given.

The game draws the plates and the light of a selected row on black, apart from the picture, and adds the result to it; the
frames have those quads as "group". Blended straight on the picture, the plates' black would show as a rectangle.

    ptbr_title_alignment_proof.py folder     exit 0: every picture holds, 1: one does not, 2: nothing to compose
"""
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parent.parent / 'scripts' / 'prompts'))

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

import ftex
import ultrawide_title_proof as offline

ROWS = {'NOVO JOGO': 288, 'CARREGAR JOGO': 352, 'SAIR DO JOGO': 416}  # the bands' middles, canvas units
BAND = 64
MOST_OFF = 1.0  # pixels
SELECTED = {'selected-new-game': 'NOVO JOGO', 'selected-load-game': 'CARREGAR JOGO', 'selected-exit-game': 'SAIR DO JOGO'}
REACH = 9  # canvas units from the middle of a thin line to the end of the same letter's light and shadow
NARROW = 480
LEVEL = 2.5 / 255
LIT = 44  # the frame in the middle of the light's way
STATES = {'new-game': 'NOVO JOGO', 'load-game': 'CARREGAR JOGO', 'exit-game': 'SAIR DO JOGO'}
SHOWS = dict(SELECTED, **{'after': 'CARREGAR JOGO', 'ultrawide': 'CARREGAR JOGO', 'title-screen': 'NOVO JOGO'})  # the row each picture has selected
MENU = 640, 790, 1280, 1030
NATIVE_LOAD = 392  # the middle of its band in the original menu of two rows
VERSIONS = {'native': 'Original', 'before': 'Before', 'after': 'After'}
NATIVE = (('NEW', (-160, -20), 328), ('GAME', (0, 190), 392), ('LOAD', (-190, -10), 392))  # dim or main, where the original menu draws them


def decoded(path, only_text):
    blob = path.read_bytes()
    textures = ftex.textures(blob)
    wanted = [offline.TEXT_TEXTURE] if only_text else range(len(textures))
    with ThreadPoolExecutor(4) as pool:
        return dict(zip(wanted, pool.map(lambda i: np.asarray(ftex.decode(blob, textures[i])), wanted)))


def text_of(frame, middle):
    """The white letters of a row, without its shadow and plate."""
    row = [quad for quad in frame['after'] if quad['texture'] == offline.TEXT_TEXTURE and abs(quad['at'][:, 1].mean() - middle) < BAND / 2]
    return [quad for quad in row if quad['colour'][:, 0].min() > 0.5]


def runs(ink):
    """(first, last + 1) of each run of columns with ink."""
    edges = np.flatnonzero(np.diff(np.concatenate([[0], ink.any(axis=0).astype(np.int8), [0]])))
    return list(zip(edges[::2].tolist(), edges[1::2].tolist()))


def measured(frame, textures):
    """Per phrase, in pixels of the picture: how far its ink is from the screen's middle and from its band's, and its size."""
    out = {}
    scale, half = frame['scale'], frame['half']
    for name, middle in ROWS.items():
        quads = [dict(quad, colour=np.ones((4, 4), np.float32), mode=0) for quad in text_of(frame, middle)]
        if not quads:
            out[name] = None
            continue
        rgb, _ = offline.paint(quads, textures, half, scale)
        ink = rgb[..., 0] > 0.25
        rows, columns = np.flatnonzero(ink.any(axis=1)), np.flatnonzero(ink.any(axis=0))
        box = columns[0], rows[0], columns[-1] + 1, rows[-1] + 1
        out[name] = dict(box=box, across=(box[0] + box[2] - ink.shape[1]) / 2, down=(box[1] + box[3]) / 2 - (middle - offline.TOP) * scale,
                         width=box[2] - box[0], height=box[3] - box[1])
    return out


def letters(quad, atlas):
    """[(width, height)] in texels of a sprite's letters, apart from each other in the thin rows."""
    height, width = atlas.shape[:2]
    x0, y0, x1, y1 = [round(v) for v in (quad['uv'][0, 0] * width, quad['uv'][0, 1] * height, quad['uv'][2, 0] * width, quad['uv'][2, 1] * height)]
    ink = atlas[y0:y1, x0:x1, 3] > 64
    found = []
    for left, right in runs(ink):
        rows = np.flatnonzero(ink[:, left:right].any(axis=1))
        found.append((right - left, int(rows[-1] - rows[0] + 1)))
    return found


def native_letters(frame, atlas):
    known = {}
    for word, (left, right), middle in NATIVE:
        quads = [q for q in frame['after'] if q['texture'] == offline.TEXT_TEXTURE and q['colour'][:, 0].min() > 0.5
                 and left <= q['at'][:, 0].mean() <= right and abs(q['at'][:, 1].mean() - middle) < BAND / 2]
        sizes = letters(quads[0], atlas) if quads else []
        if len(sizes) == len(word):
            known.update(zip(word, sizes))
    return known


def proportion_problems(frame, atlas, known):
    """Letters on the canvas against the original atlas's: what a squeezed or scaled word shows."""
    out = []
    compared = 0
    for name, middle in ROWS.items():
        sizes = []
        for quad in sorted(text_of(frame, middle), key=lambda q: q['at'][:, 0].min()):
            width = np.ptp(quad['at'][:, 0]) / (np.ptp(quad['uv'][:, 0]) * atlas.shape[1]) / 0.4
            height = np.ptp(quad['at'][:, 1]) / (np.ptp(quad['uv'][:, 1]) * atlas.shape[0]) / 0.4
            sizes += [(w * width, h * height) for w, h in letters(quad, atlas)]
        spelled = name.replace(' ', '')
        if len(sizes) != len(spelled):
            out.append(f'{name}: {len(sizes)} letters apart, not {len(spelled)}')
            continue
        for letter, (width, height) in zip(spelled, sizes):
            if letter in known:
                compared += 1
                if abs(width - known[letter][0]) > 2 or abs(height - known[letter][1]) > 2:
                    out.append(f'{name}: {letter} is {width:.0f}x{height:.0f} texels, {known[letter][0]}x{known[letter][1]} in the original atlas')
    if compared < 12 and not out:
        out.append(f'only {compared} letters could be compared')
    return out


def problems(rows):
    out = []
    for name, row in rows.items():
        if row is None:
            out.append(f'{name}: not drawn')
            continue
        if abs(row['across']) > MOST_OFF:
            out.append(f'{name}: {row["across"]:+.1f} px from the middle of the screen')
        if abs(row['down']) > MOST_OFF:
            out.append(f'{name}: {row["down"]:+.1f} px from the middle of its band')
    sizes = [row['height'] for row in rows.values() if row]
    if sizes and max(sizes) - min(sizes) > MOST_OFF:
        out.append(f'letters of {min(sizes)} and {max(sizes)} px')
    return out


def over(quads, textures, frame, behind):
    rgb, alpha = offline.paint(quads, textures, frame['half'], frame['scale'])
    return rgb + behind * (1 - alpha[..., None])


def composed(frame, textures, scene):
    """The menu over the title: its text and bands blended, what is of a group drawn on black and then added."""
    picture = over(frame['after'], textures, frame, scene)
    light = offline.paint(frame['group'], textures, frame['half'], frame['scale'])[0] if frame.get('group') else np.zeros_like(picture)
    return np.minimum(1, picture + light), light


def middle_part(frame, scene):
    """The frame and the scene between NARROW canvas units on both sides of the middle: a menu's row with room beside it."""
    cut = (scene.shape[1] - int(2 * NARROW * frame['scale'] + 0.5)) // 2
    part = scene[:, cut:scene.shape[1] - cut]
    return dict(frame, half=part.shape[1] / 2 / frame['scale']), part


def seen_through(frame, textures, middle):
    """How much of the illustration the selected band lets through behind its text."""
    rows = slice(int((middle - 26 - offline.TOP) * frame['scale']), int((middle + 26 - offline.TOP) * frame['scale']))
    bands = [quad for quad in frame['after'] if quad['texture'] == -1]
    return 1 - float(offline.paint(bands, textures, NARROW, frame['scale'])[1][rows].mean())


def faults(frame, textures, scene, selected, through):
    """What a selected row must not show, whatever the moment of its light. `through`: what the original band lets through."""
    out = []
    frame, scene = middle_part(frame, scene)
    half, scale, middle = frame['half'], frame['scale'], ROWS[selected]
    for name, at in ROWS.items():
        texts = text_of(frame, at)
        row = [q for q in frame['after'] + frame.get('group', []) if q['texture'] == offline.TEXT_TEXTURE and abs(q['at'][:, 1].mean() - at) < BAND / 2]
        kinds = [(tuple(q['uv'].ravel().round(5)), bool(q['colour'][:, 0].min() > 0.5)) for q in row]
        if len(kinds) != len(set(kinds)):
            out.append(f'{name}: a text drawn twice')
        inks = [offline.paint([dict(q, colour=np.ones((4, 4), np.float32), mode=0)], textures, half, scale)[0][..., 0] > 0.25 for q in texts]
        if sum(inks, np.zeros(scene.shape[:2], int)).max(initial=0) > 1:
            out.append(f'{name}: letters over each other')
    texts = [dict(q, colour=np.ones((4, 4), np.float32), mode=0) for q in text_of(frame, middle)]
    if not texts:
        return out + [f'{selected}: not drawn']
    strong = offline.paint(texts, textures, half, scale)[0][..., 0] > 0.6
    near = np.zeros(strong.shape, bool)
    around = slice(int((middle - 60 - offline.TOP) * scale), int((middle + 60 - offline.TOP) * scale))
    near[around] = np.asarray(Image.fromarray(strong[around].astype(np.uint8) * 255).filter(ImageFilter.MaxFilter(2 * round(REACH * scale) + 1))) > 0
    whole, light = composed(frame, textures, scene)
    bands = over([quad for quad in frame['after'] if quad['texture'] == -1], textures, frame, scene)
    rows = slice(int((middle - 30 - offline.TOP) * scale), int((middle + 30 - offline.TOP) * scale))
    apart = np.where(near[rows, :, None], 0, whole[rows] - bands[rows])
    if apart.min() < -LEVEL:
        out.append(f'{selected}: a black rectangle, {-apart.min() * 255:.0f} levels darker than its band beside the letters')
    if apart.max() > LEVEL:
        out.append(f'{selected}: {apart.max() * 255:.0f} levels lighter than its band beside the letters')
    if (light.max(axis=2) > LEVEL)[~near].any():
        out.append(f'{selected}: light beside the letters')
    if (whole - over(frame['after'], textures, frame, scene)).min() < -LEVEL:
        out.append(f'{selected}: its light darkens the picture')
    seen = seen_through(frame, textures, middle)
    if abs(seen - through) > 0.02:
        out.append(f'{selected}: {seen:.0%} of the illustration behind the band, {through:.0%} in the original')
    return out


def damages(frame, textures, selected):
    """[(what is damaged, what has to be told of it, the frame, its textures)]."""
    middle = ROWS[selected]
    texts, texture = text_of(frame, middle), textures[offline.TEXT_TEXTURE]
    word = min(texts, key=lambda quad: quad['at'][:, 0].min())
    height, width = texture.shape[:2]
    x0, y0, x1, y1 = [round(v) for v in (word['uv'][0, 0] * width, word['uv'][0, 1] * height, word['uv'][2, 0] * width, word['uv'][2, 1] * height)]
    filled = np.array(texture)
    filled[y0:y1, x0:x1, 3] = np.maximum(filled[y0:y1, x0:x1, 3], 90)
    plates = [quad for quad in frame['group'] if quad['texture'] != -1]
    strokes = [quad for quad in frame['group'] if quad['texture'] == -1]
    solid = lambda quad: dict(quad, colour=np.concatenate([quad['colour'][:, :3], np.ones((4, 1), np.float32)], axis=1)) if quad['texture'] == -1 else quad
    moved = lambda quad, by: dict(quad, at=quad['at'] + [by, 0])
    aside = [moved(quad, 60) if quad is word else quad for quad in frame['after']]
    past = [moved(quad, 330) for quad in strokes if quad['colour'][0, 0] > 0]
    return [('the plates blended on the picture', 'black rectangle', dict(frame, after=frame['after'] + frame['group'], group=[]), textures),
            ('the empty part of a word filled', 'lighter than its band', frame, [filled if i == offline.TEXT_TEXTURE else each for i, each in enumerate(textures)]),
            ('the light over the plates', 'light beside the letters', dict(frame, group=plates + strokes), textures),
            ('light past the plates', 'light beside the letters', dict(frame, group=frame['group'] + past), textures),
            ('an outline drawn twice', 'drawn twice', dict(frame, after=frame['after'] + [moved(word, 5)]), textures),
            ('a word over the next one', 'letters over each other', dict(frame, after=aside), textures),
            ('a band that hides the illustration', 'of the illustration behind the band', dict(frame, after=[solid(quad) for quad in frame['after']]), textures)]


def moments_sheet(pictures):
    """A row a moment, a column a version, the menu alone at its own size."""
    versions = [version for version in ('native', 'before', 'after') if any(key[0] == version for key in pictures)]
    moments = sorted({key[1] for key in pictures})
    left, top, right, bottom = MENU
    sheet = Image.new('RGB', ((right - left) * len(versions), (bottom - top + 20) * len(moments)), 'black')
    draw = ImageDraw.Draw(sheet)
    for row, moment in enumerate(moments):
        for column, version in enumerate(versions):
            x, y = column * (right - left), row * (bottom - top + 20)
            draw.text((x + 8, y + 4), f'{VERSIONS[version]}, frame {moment}', fill='white')
            if (version, moment) in pictures:
                sheet.paste(as_image(pictures[version, moment]), (x, y + 20))
    return sheet


def as_image(rgb):
    return Image.fromarray((np.clip(rgb, 0, 1) * 255 + 0.5).astype(np.uint8))


def with_lines(image, rows, scale, top):
    """The screen's middle, each phrase's own middle and its visible edges."""
    out = image.copy()
    draw = ImageDraw.Draw(out)
    draw.line([(out.width / 2, 0), (out.width / 2, out.height)], fill=(255, 0, 0))
    for name, row in rows.items():
        if row is None:
            continue
        x0, y0, x1, y1 = (row['box'][0] * scale, (row['box'][1] - top) * scale, row['box'][2] * scale, (row['box'][3] - top) * scale)
        draw.rectangle([x0 - 1, y0 - 1, x1, y1], outline=(0, 255, 255))
        middle = (x0 + x1) / 2
        draw.line([(middle, y0 - 8), (middle, y1 + 8)], fill=(255, 255, 0))
        draw.text((x1 + 12, (y0 + y1) / 2 - 5), f'{name}  {row["across"]:+.1f} px, {row["width"]} px wide', fill=(255, 255, 255))
    return out


def side_by_side(before, after, height):
    sheet = Image.new('RGB', (max(before.width, after.width), before.height + after.height + 2 * height), 'black')
    draw, top = ImageDraw.Draw(sheet), 0
    for title, image in (('Before', before), ('After', after)):
        draw.text((8, top + 5), title, fill='white')
        sheet.paste(image, (0, top + height))
        top += height + image.height
    return sheet


def menu_part(image):
    """The three bands down to the end of the picture, with the copyright, twice as large."""
    top, bottom = 780, image.height
    part = image.crop((480, top, 1440, bottom))
    return part.resize((part.width * 2, part.height * 2), Image.LANCZOS), top


def main():
    folder = Path(sys.argv[1]).resolve()
    platforms = [folder / name for name in ('windows', 'linux') if list((folder / name).glob('*/after.txt'))]
    if not platforms:
        print('title menu proof: no frames; the game files were not here')
        return 2
    failed = 0

    def told(ok, what):
        nonlocal failed
        failed += not ok
        print(f'title menu proof {"PASS" if ok else "FAIL"} {what}')

    if len(platforms) == 2:
        count, wrong = offline.same_frames(*platforms)
        told(not wrong, f'Windows and Linux: {", ".join(wrong) or f"the same {count} frames"}')
        for name in ('after.ftx', 'before.ftx', 'native.ftx'):
            told((platforms[0] / name).read_bytes() == (platforms[1] / name).read_bytes(), f'Windows and Linux: {name}')
    source = platforms[0]
    frames = {path.stem: offline.read_frame(path) for path in source.glob('*/*.txt')}
    whole = decoded(source / 'after.ftx', False)
    white = np.full((2, 2, 4), 255, np.uint8)
    texts = {name: decoded(source / f'{name}.ftx', True)[offline.TEXT_TEXTURE] for name in ('before', 'native')}
    texts['after'] = whole[offline.TEXT_TEXTURE]
    # One colour has the number -1 in a frame, the last of the list.
    lists = {name: [text if i == offline.TEXT_TEXTURE else whole[i] for i in range(len(whole))] + [white] for name, text in texts.items()}

    known = native_letters(frames['native'], texts['native'])
    told(set('NEWGAMLOD') <= set(known), f'letters of the original atlas measured: {"".join(sorted(known))}')
    around = [frames[name] for name in ('before', 'after', 'native', 'ultrawide')]
    with ThreadPoolExecutor(4) as pool:
        painted = pool.map(lambda frame: offline.paint(frame['before'], lists[frame['textures']], frame['half'], frame['scale'])[0], around)
        scenes = {(frame['textures'], frame['half']): scene for frame, scene in zip(around, painted)}
    scene_of = lambda frame: scenes[frame['textures'], frame['half']]
    through = {}
    for name, frame in frames.items():
        if name.startswith('moment-native-load-game-') or name == 'native':
            moment = 'still' if name == 'native' else int(name.rsplit('-', 1)[1])
            through[moment] = seen_through(frame, lists['native'], NATIVE_LOAD)
    through['title-screen'] = through[LIT]
    rows, images = {}, {}
    for name, frame in sorted(frames.items()):
        if name == 'native' or name.startswith('moment-'):
            continue
        textures = lists[frame['textures']]
        rows[name] = measured(frame, textures)
        found = problems(rows[name]) + proportion_problems(frame, textures[offline.TEXT_TEXTURE], known)
        off = ', '.join(f'{phrase} {row["across"]:+.1f} px' for phrase, row in rows[name].items() if row)
        if name.startswith('before'):
            told(any('middle of the screen' in each for each in found) and any('original atlas' in each for each in found), f'{name}: refused as it has to be ({off})')
        else:
            found += faults(frame, textures, scene_of(frame), SHOWS[name], through.get(name, through['still']))
            told(not found, f'{name}: {"; ".join(found) or off}')
        if name in SHOWS or name == 'before':
            images[name] = as_image(composed(frame, textures, scene_of(frame))[0])
            images[name].save(folder / f'{name}.png', compress_level=1)

    left, top, right, bottom = MENU

    def shown(name):
        frame, scene = middle_part(frames[name], scene_of(frames[name]))
        cut = (scene.shape[1] - (right - left)) // 2
        return composed(frame, lists[frame['textures']], scene)[0][top:bottom, cut:cut + right - left]

    for state, phrase in STATES.items():
        names = {tuple(name.split('-', 2)[1:2]) + (int(name.rsplit('-', 1)[1]),): name for name in frames if name.startswith('moment-') and f'-{state}-' in name}
        mine = {moment: frames[name] for (version, moment), name in names.items() if version == 'after'}
        with ThreadPoolExecutor(4) as pool:
            pictures = dict(zip(names, pool.map(shown, names.values())))
            found = list(pool.map(lambda moment: faults(mine[moment], lists['after'], scene_of(mine[moment]), phrase, through[moment]), mine))
        wrong = [f'frame {moment}: {"; ".join(each)}' for moment, each in zip(mine, found) if each]
        told(mine and not wrong, f'{state}: {"; ".join(wrong) or f"{len(mine)} moments of the light without a rectangle, a filled letter or light beside the letters"}')
        moments_sheet(pictures).save(folder / f'moments-{state}.png', compress_level=1)
    lit = frames[f'moment-after-load-game-{LIT}']
    for what, wanted, frame, textures in damages(lit, lists['after'], 'CARREGAR JOGO'):
        found = faults(frame, textures, scene_of(lit), 'CARREGAR JOGO', through[LIT])
        told(any(wanted in each for each in found), f'counterproof, {what}: {"; ".join(found) or "not seen"}')
    first = rows['selected-new-game']
    same = all(rows[name][phrase]['box'] == first[phrase]['box'] for name in SELECTED for phrase in ROWS if first[phrase] and rows[name][phrase])
    told(same, 'every row stays where it is in the three states')
    (before, top), (after, _) = menu_part(images['before']), menu_part(images['after'])
    side_by_side(before, after, 24).save(folder / 'comparison.png', compress_level=1)
    shifted = lambda name: {phrase: row and dict(row, box=(row['box'][0] - 480, row['box'][1], row['box'][2] - 480, row['box'][3])) for phrase, row in rows[name].items()}
    side_by_side(with_lines(before, shifted('before'), 2, top), with_lines(after, shifted('after'), 2, top), 24).save(folder / 'comparison-guides.png', compress_level=1)
    print(f'title menu proof comparison: {folder / "comparison-guides.png"}')
    print(f'title menu proof: {len(images)} pictures composed from the files of {source.name}, {failed} problem(s); no picture is a capture of the game')
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
