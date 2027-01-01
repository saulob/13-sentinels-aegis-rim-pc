"""Picture check of the wider title, composed offline from the game's own title textures and the frames that
tsr-ultrawide-title-tests wrote with --proof on Windows, on Linux or on both. It only shows and measures what the program's
code made; it is not a capture of the running game. Pictures stay in the folder given.

    ultrawide_title_proof.py folder     exit 0: every frame holds, 1: one does not, 2: nothing to check
"""
import hashlib
import os
import shutil
import sys
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / 'scripts' / 'prompts'))

import numpy as np
from PIL import Image, ImageDraw

import ftex

ADDITIVE, SOLID = 1, 3
TEXT_TEXTURE = 4
PETALS = 3
EDGE = 960  # canvas units from the middle to where 16:9 ends
CUT = 1.5  # units before it where the original's cut pieces are transparent at the end of the opening
TOP = -540
LUMA = np.array([0.299, 0.587, 0.114], np.float32)
DAMAGES = 10  # of `damages`
REFERENCE = '5120x1440_waiting'  # the frame that is damaged on purpose to try the measurements
SHOWN = '3414x1440_waiting', REFERENCE, '3414x1440_exit_game', '3414x1440_logo'  # in the summary picture


# ------------------------------------------------------------------------------------------ frames and pictures ---

def read_frame(path):
    lines = path.read_text().splitlines()
    _, _, height, canvas, drawn = lines[0].split()
    quads = {'before': [], 'after': []}
    for line in lines[1:]:
        fields = line.split()
        numbers = np.array(fields[4:], np.float64)
        quads.setdefault(fields[0], []).append(dict(added=fields[1] == '1', texture=int(fields[2]), mode=int(fields[3]), at=numbers[0:8].reshape(4, 2),
                                     uv=numbers[8:16].reshape(4, 2), colour=(numbers[16:32].reshape(4, 4) / 255).astype(np.float32)))
    return dict(half=int(canvas) / 2, scale=int(height) / -2 / TOP, textures=Path(drawn).stem, **quads)


def load_textures(folder, name):
    return [np.load(folder / f'{name}.{i}.npy', mmap_mode='r') for i in range(len(list(folder.glob(f'{name}.*.npy'))))]


def neighbours(place, size):
    """The two texels a place lies between and the share of the second."""
    place = np.clip(place * size - 0.5, 0, size - 1)
    first = place.astype(np.int32)
    return first, np.minimum(first + 1, size - 1), (place - first).astype(np.float32)


def sample(texture, u, v):
    height, width, _ = texture.shape
    (x0, x1, fx), (y0, y1, fy) = neighbours(u, width), neighbours(v, height)
    fx, fy = fx[:, None], fy[:, None]
    upper = texture[y0, x0] * (1 - fx) + texture[y0, x1] * fx
    lower = texture[y1, x0] * (1 - fx) + texture[y1, x1] * fx
    return (upper * (1 - fy) + lower * fy) / 255


def sample_box(texture, u, v):
    """The same for every pair of a column's u and a row's v."""
    height, width, _ = texture.shape
    (x0, x1, fx), (y0, y1, fy) = neighbours(u, width), neighbours(v, height)
    first = min(y0.min(), y1.min())
    rows = np.asarray(texture[first:max(y0.max(), y1.max()) + 1])
    fx, fy = fx[None, :, None], fy[:, None, None]
    across = rows[:, x0] * (1 - fx) + rows[:, x1] * fx
    return (across[y0 - first] * (1 - fy) + across[y1 - first] * fy) / 255


def tint_at(corner, s, t):
    if not np.ptp(corner, axis=0).any():
        return corner[0]
    s, t = s.astype(np.float32)[..., None], t.astype(np.float32)[..., None]
    return (corner[0] * (1 - s) + corner[3] * s) * (1 - t) + (corner[1] * (1 - s) + corner[2] * s) * t


def blend(rgb, alpha, place, colour, quad):
    source, seen = colour[..., 0:3], colour[..., 3:4]
    if quad['mode'] == SOLID:
        rgb[place], alpha[place] = source, 1
    elif quad['mode'] == ADDITIVE:
        rgb[place] = np.minimum(1, rgb[place] + source * seen)
    else:
        rgb[place] = source * seen + rgb[place] * (1 - seen)
        alpha[place] = seen[..., 0] + alpha[place] * (1 - seen[..., 0])


def paint(quads, textures, half, scale, seen_to=None):
    """`seen_to`: canvas units from the middle beyond which nothing is drawn."""
    width, height = int(2 * half * scale + 0.5), int(round(-2 * TOP * scale))
    rgb, alpha = np.zeros((height, width, 3), np.float32), np.zeros((height, width), np.float32)
    margin = 0 if seen_to is None else max(0, int(np.ceil((half - seen_to) * scale - 0.5)))
    for quad in quads:
        at, uv, corner, texture = (quad['at'] + [half, -TOP]) * scale, quad['uv'], quad['colour'], textures[quad['texture']]
        a, b = at[3] - at[0], at[1] - at[0]
        det = a[0] * b[1] - a[1] * b[0]
        if abs(det) < 1e-9 or not corner[:, 3].any():
            continue
        (x0, y0), (x1, y1) = np.maximum(np.ceil(at.min(axis=0) - 0.5), 0).astype(int), np.ceil(at.max(axis=0) - 0.5).astype(int)
        x0, x1, y1 = max(x0, margin), min(x1, width - margin), min(y1, height)
        if x1 <= x0 or y1 <= y0:
            continue
        x, y = np.arange(x0, x1) + 0.5, np.arange(y0, y1) + 0.5
        if not a[1] and not b[0] and at[2, 0] == at[3, 0] and uv[0, 1] == uv[3, 1] and uv[0, 0] == uv[1, 0]:
            s, t = (x - at[0, 0]) / a[0], (y - at[0, 1]) / b[1]
            colour = sample_box(texture, uv[0, 0] + s * (uv[3, 0] - uv[0, 0]), uv[0, 1] + t * (uv[1, 1] - uv[0, 1]))
            blend(rgb, alpha, (slice(y0, y1), slice(x0, x1)), colour * tint_at(corner, *np.meshgrid(s, t)), quad)
            continue
        x, y = np.meshgrid(x, y)
        inside = np.ones(x.shape, bool)
        for k in range(4):
            start, along = at[k], at[(k + 1) % 4] - at[k]
            inside &= ((x - start[0]) * along[1] - (y - start[1]) * along[0]) * np.sign(det) >= 0
        rows, columns = np.nonzero(inside)
        if not rows.size:
            continue
        x, y = x[inside] - at[0, 0], y[inside] - at[0, 1]
        s, t = (x * b[1] - y * b[0]) / det, (y * a[0] - x * a[1]) / det
        place = uv[0] + s[:, None] * (uv[3] - uv[0]) + t[:, None] * (uv[1] - uv[0])
        blend(rgb, alpha, (rows + y0, columns + x0), sample(texture, place[:, 0], place[:, 1]) * tint_at(corner, s, t), quad)
    return rgb, alpha


def save(path, rgb):
    Image.fromarray((np.clip(rgb, 0, 1) * 255 + 0.5).astype(np.uint8)).save(path, compress_level=1)


def columns_of(rgb, half):
    return -half + (np.arange(rgb.shape[1]) + 0.5) * 2 * half / rgb.shape[1]


# ------------------------------------------------------------------------------------------------ measurements ---
# Each gives the worst value of a picture, LIMITS how far it may go. The limits lie between what the title gives and what the
# damaged pictures of `damages` give, which every run has to see refused; what a measurement cannot tell is said beside it.

def joins(luma, quads, half, scale):
    """Steps that keep to an edge of an added part for 60 units, against the steps beside them. An outline of the art that
    happens to follow such an edge counts too, so an edge is only looked at where it is straight up or straight across."""
    found = []
    run = int(60 * scale)
    for picture, axis, shift in ((luma, 0, (half, -TOP)), (luma.T, 1, (half, -TOP))):
        for quad in quads:
            if not quad['added']:
                continue
            for i, j in ((0, 1), (3, 2)) if axis == 0 else ((0, 3), (1, 2)):
                one, other = quad['at'][i], quad['at'][j]
                if abs(one[axis] - other[axis]) > 0.02:
                    continue
                at = int(np.ceil((one[axis] + shift[axis]) * scale - 0.5))
                low, high = sorted((one[1 - axis] + shift[1 - axis], other[1 - axis] + shift[1 - axis]))
                low, high = max(0, int(np.ceil(low * scale))), min(picture.shape[0], int(high * scale))
                if at < 4 or at > picture.shape[1] - 4:
                    continue
                for start in range(low, high - run // 2, run):
                    steps = np.median(np.abs(np.diff(picture[start:min(start + run, high), at - 4:at + 4], axis=1)), axis=0)
                    found.append((float(steps[3] - max(steps[0], steps[1], steps[5], steps[6])), axis, at, start, min(start + run, high)))
    return found


def smaller(luma, half):
    """The picture at 8 canvas units a pixel."""
    size = int(round(2 * half / 8)), 135
    return np.asarray(Image.fromarray(np.ascontiguousarray(luma)).resize(size, Image.BOX), np.float64)


def alike(small, columns, places, turned, size=10):
    """How many of the 80 unit wide parts at `columns` are at the same height at one of `places(column)`, as they are or
    turned round. The same art at another size or height is not seen as the same."""
    windows = np.lib.stride_tricks.sliding_window_view(small, size, axis=1)
    again = parts = 0
    for top in range(0, small.shape[0] - size + 1, size):
        for left in columns:
            part = small[top:top + size, left:left + size]
            part = part - part.mean()
            length = np.sqrt((part * part).sum())
            if length / size < 0.02:
                continue
            parts += 1
            others = places(left)
            if not len(others):
                continue
            there = windows[top:top + size, others]
            there = there - there.mean(axis=(0, 2), keepdims=True)
            score = np.einsum('ry,rcy->c', part[:, ::-1] if turned else part, there) / (np.sqrt((there * there).sum(axis=(0, 2))) + 1e-9)
            again += score.max() > length * 0.96
    return again / parts if parts else 0.0


def stretched(quads, textures):
    """How far the width and the height a part gives a texel are from each other."""
    worst = 1.0
    for quad in quads:
        height, width, _ = textures[quad['texture']].shape
        across, down = np.linalg.norm(quad['at'][3] - quad['at'][0]), np.linalg.norm(quad['at'][1] - quad['at'][0])
        u, v = np.linalg.norm((quad['uv'][3] - quad['uv'][0]) * [width, height]), np.linalg.norm((quad['uv'][1] - quad['uv'][0]) * [width, height])
        if quad['added'] and quad['mode'] != ADDITIVE and min(across, down) > 12:
            ratio = (across / u) / (down / v)
            worst = max(worst, ratio, 1 / ratio)
    return float(worst)


def finest(luma, select):
    """What is left of the steps between neighbours in steps over five pixels: little where a picture was blurred."""
    part = luma[:, select]
    return float(np.abs(np.diff(part, axis=1)).mean() / max(np.abs(part[:, 5:] - part[:, :-5]).mean(), 1e-6))


def framing(before, after):
    """The largest move of an original part, in canvas units: any zoom, crop or change of height shows here."""
    kept = [quad for quad in after if not quad['added']]
    worst, place = 0.0, 0
    for quad in before:
        same = place < len(kept) and all(kept[place][name] == quad[name] for name in ('texture', 'mode')) and np.array_equal(kept[place]['uv'], quad['uv'])
        moved = float(np.abs(kept[place]['at'] - quad['at']).max()) if same else float('inf')
        if may_be_gone(quad) and moved > LIMITS['framing moved']:
            continue
        if not same:
            return float('inf')
        worst, place = max(worst, moved), place + 1
    return worst if place == len(kept) else float('inf')


def may_be_gone(quad):
    """A petal wholly beside 16:9, where a wider picture fades it in and out instead of letting it appear at once."""
    return quad['texture'] == PETALS and np.abs(quad['at'][:, 0]).min() > EDGE and not np.ptp(np.sign(quad['at'][:, 0]))


def is_backdrop(quad):
    return quad['added'] and quad['texture'] == 0 and quad['mode'] != ADDITIVE and np.array_equal(quad['at'][0, 1:], quad['at'][3, 1:])


def backdrop(before, after):
    """The painting alone: its own fifteen parts and what was added to it."""
    return [quad for quad in after if is_backdrop(quad)] + [quad for quad in before if quad['texture'] == 0][:15]


def measure(case):
    """What is alike is looked for in the whole picture and in its backdrop alone, where nobody stands before the art."""
    rgb, half, scale = case['rgb'], case['half'], case['scale']
    luma = rgb @ LUMA
    x = columns_of(rgb, half)
    side, centre = np.abs(x) >= EDGE, np.abs(x) < EDGE - CUT
    beside = (np.abs(x) >= 700) & centre
    small = smaller(luma, half)
    pictures = small, smaller(case['backdrop'] @ LUMA, half)
    at = columns_of(small, half)
    parts = [c for c in range(0, small.shape[1] - 9, 5) if at[c + 9] < -EDGE or at[c] > EDGE]
    everywhere = np.arange(small.shape[1] - 9)
    mirrors = lambda c: [m for m in (small.shape[1] - 10 - c + d for d in (-1, 0, 1)) if 0 <= m < len(everywhere)]
    steps = np.abs(np.diff(luma, axis=1))[:, side[1:] & side[:-1]].mean(), np.abs(np.diff(luma, axis=1))[:, beside[1:] & beside[:-1]].mean()
    one_colour = lambda axis: max(float((np.ptp(rgb[:, s], axis=axis).max(axis=-1) < 4 / 255).mean()) for s in (x < -EDGE, x > EDGE))
    return {
        'uncovered': float((case['alpha'][:, side] < 0.999).mean()),
        'centre changed': float(np.abs(rgb - case['original'])[:, centre].max()),
        'framing moved': framing(case['before'], case['after']),
        'line or step': max((step for step, *_ in joins(luma, case['after'], half, scale)), default=0.0),
        'reflected': max(alike(p, parts, lambda c: everywhere, True) for p in pictures),
        'repeated': max(alike(p, parts, lambda c: everywhere[np.abs(everywhere - c) >= 10], False) for p in pictures),
        'symmetric': max(alike(p, parts, mirrors, True) for p in pictures),
        'dull': steps[1] / max(steps[0], 1e-6),
        'blurred': finest(luma, beside) / max(finest(luma, x > EDGE), finest(luma, x < -EDGE), 1e-6),
        'filled': max(one_colour(0), one_colour(1)),
        'stretched': stretched(case['after'], case['textures']),
    }


LIMITS = {'uncovered': 0, 'centre changed': 1.5 / 255, 'framing moved': 0.01, 'line or step': 0.055, 'reflected': 0.5, 'repeated': 0.5,
          'symmetric': 0.5, 'dull': 6, 'blurred': 1.25, 'filled': 0.02, 'stretched': 1.28}


def refused(found):
    return [name for name, limit in LIMITS.items() if found[name] > limit]


# ---------------------------------------------------------------------------------------------- damaged pictures ---

def copied(quad, move, turned=False):
    """The quad with its corners moved, as an added one; a turned one keeps its corners' order."""
    order = [3, 2, 1, 0] if turned else [0, 1, 2, 3]
    return dict(quad, added=True, at=np.array([move(*quad['at'][k]) for k in order]), uv=quad['uv'][order], colour=quad['colour'][order])


def mirrored(before, half, stretch):
    """The painting turned round at its two edges, as the version before this one did it with a stretch for 32:9."""
    painting = [quad for quad in before if quad['texture'] == 0][:15]
    left, right = min(q['at'][:, 0].min() for q in painting), max(q['at'][:, 0].max() for q in painting)
    made = []
    for edge, side in ((left, -1), (right, 1)):
        for quad in painting:
            made.append(copied(quad, lambda x, y: (edge + side * stretch * abs(x - edge), y), turned=True))
    return [quad for quad in made if np.abs(quad['at'][:, 0]).min() < half and np.abs(quad['at'][:, 0]).max() > EDGE]


def damages(before, after, half):
    """Name, the measurement that has to refuse it, and its quads."""
    added, originals = [q for q in after if q['added']], [q for q in after if not q['added']]
    rubble = [q for q in after if not is_backdrop(q)]
    dark = lambda q: dict(q, colour=q['colour'] * np.array([0.85, 0.85, 0.85, 1], np.float32)) if is_backdrop(q) and q['at'][0, 1] > 0 else q
    away = lambda q: copied(q, lambda x, y: (x + np.sign(x) * 5, y)) if q['added'] else q
    inwards = lambda q: copied(q, lambda x, y: (x - np.sign(x) * 60, y))
    tiles = [q for q in before if q['texture'] == 0][:15]
    tile = [q for q in tiles if q['at'][:, 0].min() < -900]
    wide = max(q['at'][:, 0].max() - q['at'][:, 0].min() for q in tile)
    row = [copied(q, lambda x, y: (x + side * wide * n + (0 if side < 0 else 2 * EDGE), y))
           for q in tile for side in (-1, 1) for n in range(1 if side < 0 else 0, 5)]
    seen = next(k for k, q in enumerate(after) if not q['added'] and q['texture'] == PETALS and np.abs(q['at'][:, 0]).max() < EDGE)
    beside = lambda q, distance: q if q is not after[seen] else dict(q, at=q['at'] + [distance, 0])
    return [
        ('mirrored sides', 'reflected', mirrored(before, half, 1) + rubble),
        ('sides stretched 1.8 times', 'stretched', mirrored(before, half, 1.8) + rubble),
        ('one part again and again', 'repeated', row + rubble),
        ('a step across the sides', 'line or step', [dark(q) for q in after]),
        ('parts moved apart', 'uncovered', [away(q) for q in after]),
        ('parts over the 16:9 art', 'centre changed', originals + [inwards(q) for q in added]),
        ('everything enlarged', 'framing moved', [dict(q, at=q['at'] * 1.1) for q in after]),
        ('a petal of 16:9 gone', 'framing moved', [q for q in after if q is not after[seen]]),
        ('a petal moved a little', 'framing moved', [beside(q, 0.5) for q in after]),
        ('a petal moved out of 16:9', 'framing moved', [beside(q, 2 * EDGE) for q in after]),
    ]


def painted_over(case):
    """Damage done to the finished picture."""
    x = columns_of(case['rgb'], case['half'])
    left, right = x < -EDGE, x > EDGE
    edges = (left, np.abs(x + EDGE).argmin() - 2), (right, np.abs(x - EDGE).argmin() + 2)
    flat, smear, bars, same, soft = (case['rgb'].copy() for _ in range(5))
    turned = case['backdrop'].copy()
    empty = case['alpha'].copy()
    for side, edge in edges:
        flat[:, side] = case['rgb'][:, edge].mean(axis=0)
        smear[:, side] = case['rgb'][:, edge:edge + 1]
        bars[:, side], empty[:, side] = 0, 0
        for channel in range(3):
            part = Image.fromarray(np.ascontiguousarray(case['rgb'][:, side, channel]))
            small = part.resize((max(1, part.width // 16), max(1, part.height // 16)), Image.BOX)
            soft[:, side, channel] = np.asarray(small.resize(part.size, Image.BICUBIC))
    count = int(left.sum())
    same[:, -count:], turned[:, -count:] = same[:, :count][:, ::-1], turned[:, :count][:, ::-1]
    return [('one colour', 'filled', dict(case, rgb=flat)), ('the last column drawn out', 'filled', dict(case, rgb=smear)),
            ('bars', 'uncovered', dict(case, rgb=bars, alpha=empty)), ('two equal sides', 'symmetric', dict(case, rgb=same, backdrop=turned)),
            ('blurred sides', 'blurred', dict(case, rgb=soft))]


# ----------------------------------------------------------------------------------------------- the pictures ---

def compose(frame, textures, scale):
    before, after, half = frame['before'], frame['after'], frame['half']
    original, _ = paint(before, textures, half, scale, seen_to=EDGE)
    made, alpha = paint(after, textures, half, scale)
    alone, _ = paint(backdrop(before, after), textures, half, scale)
    return dict(rgb=made, alpha=alpha, original=original, backdrop=alone, half=half, scale=scale, before=before, after=after, textures=textures)


def write_pictures(case, out, whole):
    """Every picture where `whole`, else what tells the most."""
    made, original, half, scale = case['rgb'], case['original'], case['half'], case['scale']
    x = columns_of(made, half)
    centre = np.abs(x) < EDGE
    luma = made @ LUMA
    steps = np.zeros(made.shape, np.float32)
    steps[:, 1:] += (np.abs(np.diff(luma, axis=1)) * 4)[..., None]
    steps[1:] += (np.abs(np.diff(luma, axis=0)) * 4)[..., None]
    for step, axis, at, low, high in joins(luma, case['after'], half, scale):
        if step > LIMITS['line or step'] / 2:
            steps[(slice(low, high), slice(at - 1, at + 1)) if axis == 0 else (slice(at - 1, at + 1), slice(low, high))] = (1, 0, 0)
    pictures = {'original_16x9': original[:, centre], 'session_085_bars': original, 'new': made, 'left_side': made[:, x <= -EDGE],
                'right_side': made[:, x >= EDGE], 'centre': made[:, centre], 'centre_difference': np.abs(made - original)[:, centre] * 16,
                'steps': steps, 'side_by_side': np.concatenate([original, made])}
    for name, rgb in pictures.items():
        if whole or name in ('new', 'centre_difference', 'steps'):
            save(out / f'{name}.png', rgb)


def check_frame(path, decoded):
    """Composes one frame at the size of its picture, writes the pictures and gives what was measured."""
    frame = read_frame(path)
    textures = load_textures(decoded, frame['textures'])
    case = compose(frame, textures, frame['scale'])
    out = path.parent.parent.parent / path.parent.name / path.stem
    out.mkdir(parents=True, exist_ok=True)
    write_pictures(case, out, path.stem.endswith('_waiting') or path.stem in SHOWN)
    if path.stem in SHOWN:
        # The version before drew the painting mirrored, and stretched where a side is wider than the painting is without its robot.
        stretch = max(1, (frame['half'] - EDGE) / 530)
        kept = [quad for quad in frame['after'] if not quad['added']]
        before = mirrored(frame['before'], frame['half'], stretch) + kept
        save(out / 'previous_version.png', paint(before, textures, frame['half'], frame['scale'])[0])
    return measure(case)


def check_damage(path, decoded, index):
    """What refuses the reference frame with one damage; index -1 is the sound frame and what is damaged in its picture."""
    frame = read_frame(path)
    textures = load_textures(decoded, frame['textures'])
    before, half, scale = frame['before'], frame['half'], frame['scale'] / 2
    if index >= 0:
        name, wanted, quads = damages(before, frame['after'], half)[index]
        return [(name, wanted, refused(measure(compose(dict(frame, after=quads), textures, scale))))]
    sound = compose(frame, textures, scale)
    return [('nothing', None, refused(measure(sound)))] + [(name, wanted, refused(measure(case))) for name, wanted, case in painted_over(sound)]


def decode(source, decoded, index):
    blob = source.read_bytes()
    np.save(decoded / f'{source.stem}.{index}.npy', np.asarray(ftex.decode(blob, ftex.textures(blob)[index])))


def summarize(folder, paths):
    width, rows = 1600, []
    for path in paths:
        out = folder / path.parent.name / path.stem
        for name, label in (('session_085_bars', 'Session 085: 16:9 with bars'), ('previous_version', 'Before: mirrored (rubble not reproduced)'),
                            ('new', 'New'), ('steps', 'Steps between neighbours x4; marked where an added edge shows')):
            picture = Image.open(out / f'{name}.png')
            picture = picture.resize((width, round(picture.height * width / picture.width)), Image.LANCZOS)
            row = Image.new('RGB', (width, picture.height + 22), 'black')
            row.paste(picture, (0, 22))
            ImageDraw.Draw(row).text((6, 5), f'{path.stem.replace("_", " ")}   {label}', fill='white')
            rows.append(row)
    if not rows:
        return None
    sheet = Image.new('RGB', (width, sum(row.height for row in rows)))
    top = 0
    for row in rows:
        sheet.paste(row, (0, top))
        top += row.height
    sheet.save(folder / 'comparison.png')
    return folder / 'comparison.png'


def same_frames(one, other):
    """The frames two platforms wrote, compared by value: they may round a last digit differently."""
    names = sorted(str(p.relative_to(one)) for p in one.glob('*/*.txt'))
    if names != sorted(str(p.relative_to(other)) for p in other.glob('*/*.txt')):
        return 0, ['the platforms wrote different frames']
    wrong = []
    for name in names:
        lines = [[line.split() for line in (folder / name).read_text().splitlines()] for folder in (one, other)]
        kinds = [[line[:4] for line in part[1:]] for part in lines]
        same = lines[0][0] == lines[1][0] and kinds[0] == kinds[1]
        if same:
            first, second = (np.array([line[4:] for line in part[1:]], np.float64) for part in lines)
            apart = np.abs(first - second)
            same = apart[:, :16].max() < 0.01 and apart[:, 16:].max() <= 1
        if not same:
            wrong.append(name)
    return len(names), wrong


def main():
    folder = Path(sys.argv[1]).resolve()
    platforms = [folder / name for name in ('windows', 'linux') if list((folder / name).glob('*/*.txt'))]
    if not platforms:
        print('title proof: no frames; the game files were not here')
        return 2
    failed = 0
    if len(platforms) == 2:
        count, wrong = same_frames(*platforms)
        failed += bool(wrong)
        print(f'title proof {"FAIL" if wrong else "PASS"} Windows and Linux: {", ".join(wrong) or f"the same {count} frames"}')
    source, unique, frames = platforms[0], {}, []
    for path in sorted(source.glob('*/*.txt')):
        same = unique.setdefault(hashlib.sha256(path.read_bytes()).hexdigest(), path)
        if same == path:
            frames.append(path)
        else:
            print(f'title proof PASS {path.parent.name} {path.stem}: the same frame as {same.parent.name}')
    decoded = folder / 'decoded'
    decoded.mkdir(exist_ok=True)
    reference = next((path for path in frames if path.stem == REFERENCE), None)
    try:
        with ProcessPoolExecutor(max(1, min(10, (os.cpu_count() or 2) // 2))) as pool:
            packs = [(pack, i) for pack in source.glob('textures-*.ftx') for i in range(len(ftex.textures(pack.read_bytes())))]
            for job in [pool.submit(decode, pack, decoded, i) for pack, i in packs]:
                job.result()
            # The largest first, so that none is left to run alone at the end.
            frames.sort(key=lambda path: (-int(path.stem.split('x')[0]), path))
            checks = [(path, pool.submit(check_frame, path, decoded)) for path in frames]
            trials = [pool.submit(check_damage, reference, decoded, index) for index in range(-1, DAMAGES)] if reference else []
            for path, job in checks:
                found = job.result()
                why = [f'{name} {found[name]:.4f}' for name in refused(found)]
                failed += bool(why)
                told = ', '.join(f'{name} {found[name]:.3f}' for name in ('line or step', 'reflected', 'repeated', 'symmetric', 'stretched'))
                print(f'title proof {"FAIL" if why else "PASS"} {path.parent.name} {path.stem}: {"; ".join(why) or told}')
            for name, wanted, found in (trial for job in trials for trial in job.result()):
                sound = wanted in found if wanted else not found
                failed += not sound
                print(f'title proof {"PASS" if sound else "FAIL"} damaged on purpose, {name}: refused by {", ".join(found) or "nothing"}')
        shown = reference and summarize(folder, [path for name in SHOWN for path in frames if path.stem == name and path.parent == reference.parent])
        if shown:
            print(f'title proof comparison: {shown}')
    finally:
        shutil.rmtree(decoded, ignore_errors=True)
    if not reference:
        failed += 1
        print(f'title proof FAIL no {REFERENCE} frame to try the measurements on')
    print(f'title proof: {len(frames)} frames composed from the files of {source.name}, {failed} problem(s); no picture is a capture of the game')
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
