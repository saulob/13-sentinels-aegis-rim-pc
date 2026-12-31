#!/usr/bin/env python3
"""The title menu in Brazilian Portuguese: NOVO JOGO, CARREGAR JOGO, SAIR DO JOGO and APERTE UM BOTÃO.

The words are set from the title's own letters at their own size. NOVO, CARREGAR and SAIR DO JOGO have sprites as wide as
they are, in atlas space the title does not sample; the layout edits that draw them, each phrase centred on the menu's
axis, are entries of assets/exit_game/title-labels.bin, tried before the original languages' ones. The bold
sprites of NEW and LOAD and the thin NEW keep words that fit them, for a title.mbs those entries do not know.

    portuguese.py <USA 1.00 folder> --japan DIR --japan-update DIR... --asia DIR [--cache DIR] [--asset FILE] [--pack FILE]
"""
import argparse
import copy
import math
import struct
import sys
import zlib
from pathlib import Path

import numpy as np
from PIL import Image
from scipy import ndimage

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parent / 'prompts'))
sys.path.insert(0, str(HERE.parents[1] / 'tools' / 'localization'))
import bc7  # noqa: E402
import build_exit_game as bx  # noqa: E402
import ftex  # noqa: E402
import labels as lb  # noqa: E402
import picture_pack  # noqa: E402
import title_layout as tl  # noqa: E402

WORDS = {'NEW': 'NOVO', 'LOAD': 'CARREGAR', 'GAME': 'JOGO', 'PRESS ANY BUTTON': 'APERTE UM BOTÃO'}
EXIT_LABEL = 'SAIR DO JOGO'
KEY = 'ptbr-'
STROKE = {lb.BOLD: 15, lb.THIN: 5.5}
WIDENED = {lb.BOLD: .38, lb.THIN: .8}  # how much of a squeezed letter's lost stroke is given back
LETTER_EDGE = 3
THIN_MARGIN, PLATE_MARGIN, PLATE_OVERLAP = 6, 28, 2
SHADOW = 1.0  # layout units right and down
ROWS = {'NEW': 0, 'LOAD': 1}
LIGHT_STEPS = 4  # places a letter's light stops at between two frames of the layout
LIGHT_FRAMES, LOOP_START = 17, 4


def resized(cover, width, height):
    image = Image.fromarray((np.clip(cover, 0, 1) * 255).astype(np.uint8))
    return np.asarray(image.resize((width, height), Image.LANCZOS)).astype(np.float32) / 255


def tilde(style, width):
    scale, height, swing = 4, 60, 3 if style == lb.BOLD else 5
    xs, ys = np.arange(width * scale) / scale / width * 2 * np.pi, np.arange(height * scale)[:, None] / scale
    slope = np.cos(xs) * 2 * np.pi * 5 / width
    line = abs(ys - (height / 2 - np.sin(xs) * swing)[None]) < STROKE[style] * .42 * np.sqrt(1 + slope ** 2)[None]
    cover = resized(line.astype(np.float32), width, height)
    rows = np.nonzero(cover.max(1) > .3)[0]
    return cover[rows[0]:rows[-1] + 1]


def add_a_tilde(pool, style):
    a = pool.glyphs['A']
    mark = tilde(style, int(a.width * .62))
    above = mark.shape[0] + (1 if style == lb.BOLD else 5)
    cover = np.zeros((above + a.cover.shape[0], a.width), np.float32)
    left = (a.width - mark.shape[1]) // 2
    cover[:mark.shape[0], left:left + mark.shape[1]] = mark
    cover[above:] = np.maximum(cover[above:], a.cover)
    pool.glyphs['Ã'] = lb.Glyph('Ã', cover, a.top - above, 'A with a tilde')
    pool.sides['Ã'] = pool.side('A')


def portuguese_pools(pools):
    out = {}
    for style, pool in pools.items():
        own = out[style] = copy.copy(pool)
        own.glyphs, own.sides = dict(pool.glyphs), dict(pool.sides)
        j = lb.derive_j(own.glyphs['U'])
        height, width = j.cover.shape
        j.cover[:int(height - .62 * width - 1), :width // 2] = 0
        own.glyphs['J'], own.sides['J'] = j, own.side('U')
        add_a_tilde(own, style)
    return out


def fitted(pool, style, text, width):
    """(coverage no wider than `width`, its cap row): a long word is squeezed, its upright strokes less than the rest."""
    cover, cap, left, right = lb.set_text(pool, text)
    if right - left > width * 1.4:
        airy = copy.copy(pool)
        airy.sides = {c: (a + 7, b + 7) for c, (a, b) in pool.sides.items()}
        cover, cap, left, right = lb.set_text(airy, text)
    line = cover[:, left:right]
    if right - left <= width:
        return line, cap
    k = width / (right - left)
    grow = max(1, int(round(STROKE[style] * (1 - k) / k * WIDENED[style] * 4)))
    return resized(ndimage.maximum_filter1d(ndimage.zoom(line, (1, 4), order=1), grow, axis=1), width, line.shape[0]), cap


def redrawn_row(crop, kind, text, pools):
    """One sprite of the title with its word in Portuguese."""
    thin = kind == lb.THIN
    style = lb.BOLD if kind == lb.BOLD else lb.THIN
    alpha = crop[:, :, 3].astype(np.float32) / 255
    ink = np.nonzero(lb.ink_of(crop, lb.THIN if thin else lb.BOLD).max(0) > .25)[0]
    if thin:
        left, right = max(1, ink[0] - 2), min(crop.shape[1] - 1, ink[-1] + 3)
    else:
        top, bottom, plate_left, plate_right = lb.plate_box(alpha)
        left, right = max(plate_left + 16, ink[0] - 8), min(plate_right - 16, ink[-1] + 9)
    line, cap = fitted(pools[style], style, WORDS[text], int(right - left))
    widths = {c: g.width - 4 for c, g in pools[style].glyphs.items()}
    row = lb.segment(crop, lb.THIN if thin else lb.BOLD, text, '', widths)['cap'] - cap
    x = int(left + (right - left - line.shape[1]) // 2)
    letters = np.zeros(alpha.shape, np.float32)
    letters[row:row + line.shape[0], x:x + line.shape[1]] = line
    if thin:
        return lb.to_rgba(letters)
    plate = alpha.copy()
    plate[top + 1:bottom - 1, plate_left + 1:plate_right - 1] = 1
    return lb.to_rgba(plate * (1 - letters))


def letter_spans(crop):
    return bx.letters(bx.holes(crop)[0])


def widen_strokes(lay, original, plates):
    """The write-on strokes follow the old letters: each edge at a letter's side goes out to the middle of the gap, so no
    column of the new letters is left without its stroke, and those at the cap line go up to a tilde."""
    moved = {}
    for e in range(lay.count(tl.ELEMENTS)):
        sprites = lay.element_sprites(e)
        for plate in (s for s in sprites if s['kind'] == tl.TEXTURED and s['tex'] == bx.TEXT_TEXTURE and s['uv'] in plates):
            crop = original.crop(plate['uv'])
            px0, py0, px1, py1 = lay.bounds(tl.POSITIONS, plate['pos'])
            sx, sy = crop.shape[1] / (px1 - px0), crop.shape[0] / (py1 - py0)
            spans = plates[plate['uv']]
            edges = [0] + [(a[1] + b[0]) / 2 for a, b in zip(spans, spans[1:])] + [crop.shape[1]]
            for s in sprites:
                if s['kind'] == tl.TEXTURED:
                    continue
                x0, y0, x1, y1 = lay.bounds(tl.POSITIONS, s['pos'])
                if x1 <= x0 or y1 <= y0 or x1 < px0 or x0 > px1 or y1 < py0 or y0 > py1:
                    continue
                left, right, top = (x0 - px0) * sx, (x1 - px0) * sx, (y0 - py0) * sy
                for i, (a, b, cap, _) in enumerate(spans):
                    if abs(left - a) <= LETTER_EDGE:
                        x0 = min(x0, px0 + edges[i] / sx)
                    if abs(right - b) <= LETTER_EDGE:
                        x1 = max(x1, px0 + edges[i + 1] / sx)
                    if abs(top - cap) <= LETTER_EDGE and original.text(plate['uv']) == 'PRESS ANY BUTTON':
                        y0 = min(y0, py0)
                moved.setdefault(s['pos'], set()).add((x0, y0, x1, y1))
    for quad, rects in moved.items():
        lefts, tops, rights, bottoms = zip(*rects)
        rect = (min(lefts), min(tops), max(rights), max(bottoms))
        if rect != lay.bounds(tl.POSITIONS, quad) and bx.axis_aligned(lay, tl.POSITIONS, quad):
            lay.set_quad(tl.POSITIONS, quad, tl.rect_points(*rect))


def reference_of(lang, original, others, labels):
    """Blocks that hold a word of the translation and tell the atlas from every other one."""
    plate = next(uv for uv, src in lang.sources.items() if src == (lb.BOLD, 'LOAD'))
    x0, y0, x1, y1 = lang.uv_rect(plate)
    own = (x0 // 4, y0 // 4, (x1 - x0) // 4, (y1 - y0) // 4)
    sprites = [lang.layout.sprite(i) for i in range(lang.layout.count(tl.SPRITES))]
    rects = {lang.uv_rect(s['uv']) for s in sprites if s['kind'] == tl.TEXTURED and s['tex'] == bx.TEXT_TEXTURE}
    joined = [(min(x0, a) // 4, min(y0, b) // 4, max(x1, c) // 4, max(y1, d) // 4) for a, b, c, d in rects if c > a and d > b]
    candidates = [own] + sorted(((a, b, c - a, d - b) for a, b, c, d in joined), key=lambda r: r[2] * r[3])
    meets = lambda r, q: r[0] < q[0] + q[2] and q[0] < r[0] + r[2] and r[1] < q[1] + q[3] and q[1] < r[1] + r[3]
    for rect in (r for r in candidates if not any(meets(r, label) for label in labels)):
        crc = zlib.crc32(bx.tiled_blocks(lang, rect))
        if all(zlib.crc32(bx.tiled_blocks(o, rect)) != crc for o in others + [original]):
            return rect, crc
    raise SystemExit(f'{lang.key}: no blocks tell its atlas from the others')


def ink_box(rgba, style):
    """The visible letters of a sprite: (left, top, right, bottom) in texels."""
    ink = lb.ink_of(rgba, style) > .25
    xs, ys = np.nonzero(ink.any(0))[0], np.nonzero(ink.any(1))[0]
    return int(xs[0]), int(ys[0]), int(xs[-1]) + 1, int(ys[-1]) + 1


def native_sprites(lang, text):
    """{style: UV record} of a word of the menu."""
    return {kind: uv for uv, (kind, word) in lang.sources.items() if word == text}


def word_gap(pool, word, game):
    """Texels between the word and JOGO as the title's own letters space them; `game` is JOGO's own width."""
    _, _, left, right = lb.set_text(pool, f'{word} {WORDS["GAME"]}')
    _, _, word_left, word_right = lb.set_text(pool, word)
    return right - left - (word_right - word_left) - game


def full_size_art(lang, pools):
    """{(style, text): sprite} of the words that need more room than the native sprites."""
    out = {}
    for style, pool in pools.items():
        game = lang.redrawn[0][slice(*lang.uv_rect(native_sprites(lang, 'GAME')[style])[1::2]), slice(*lang.uv_rect(native_sprites(lang, 'GAME')[style])[0::2])]
        left, _, right, _ = ink_box(game, style)
        template = lang.crop(native_sprites(lang, 'LOAD')[style])
        cap = ink_box(template, style)[1]
        for text in (WORDS['NEW'], WORDS['LOAD'], EXIT_LABEL):
            line = lb.set_text(pool, text)
            if style == lb.THIN:
                out[style, text] = lb.thin_row(template, cap, *line, THIN_MARGIN, THIN_MARGIN)
                continue
            after = PLATE_MARGIN
            if text != EXIT_LABEL:  # its plate goes on to JOGO's
                after = word_gap(pool, text, right - left) - (left - lb.plate_box(game[:, :, 3] / 255.)[2]) + PLATE_OVERLAP
            out[style, text] = lb.bold_row(template, cap, *line, PLATE_MARGIN, after)
    return out


def put(atlas, rect, image):
    x0, y0, x1, y1 = rect
    atlas[y0 // 4 * 4:(y1 + 3) // 4 * 4, x0 // 4 * 4:(x1 + 3) // 4 * 4] = 0
    atlas[y0:y1, x0:x1] = image


def place_art(variants, art):
    """{(style, text): atlas rect} in space no layout samples. The thin Exit Game label is wider than all of it: it also takes
    the place of the thin LOAD, which the edited layouts do not sample."""
    lang = variants[0]
    thin_load = native_sprites(lang, 'LOAD')[lb.THIN]
    used = np.logical_or.reduce([bx.used_texels(v) for v in variants])
    freed = np.logical_or.reduce([bx.used_texels(v, {native_sprites(v, 'LOAD')[lb.THIN]}) for v in variants])
    rects = {}
    order = [(lb.THIN, EXIT_LABEL)] + sorted((k for k in art if k != (lb.THIN, EXIT_LABEL)), key=lambda k: -art[k].shape[1])
    for key in order:
        height, width = art[key].shape[:2]
        ((x, y),) = bx.place(lang, freed if key == order[0] else used, [art[key]])
        rects[key] = (x, y, x + width, y + height)
        for taken in (used, freed):
            taken[max(0, y - 8):y + height + 8, max(0, x - 8):x + width + 8] = True
    assert lang.uv_rect(thin_load)[2] > lang.uv_rect(thin_load)[0]
    return rects


def redraw(variants, pools):
    """(the atlas, the whole texture file, the new sprites' rects and art): the native sprites and the new ones in Portuguese."""
    lang = variants[0]
    atlas = lang.rgba.copy()
    for uv, (kind, text) in lang.sources.items():
        if text in WORDS:
            row = redrawn_row(lang.crop(uv), kind, text, pools)
            put(atlas, lang.uv_rect(uv), row * ((kind, text) != (lb.THIN, 'LOAD')))  # the label goes there, with nothing around it
    lang.redrawn = (atlas,)
    art = full_size_art(lang, pools)
    rects = place_art(variants, art)
    for key, image in art.items():
        x0, y0, x1, y1 = rects[key]  # unused art lies in the free space: filtering would show it at the sprite's edge
        atlas[max(0, y0 - 4):y1 + 4, max(0, x0 - 4):x1 + 4] = 0
        if key[1] != EXIT_LABEL:
            put(atlas, rects[key], image)
    data = bytearray(lang.ftx)
    blocks = lambda a: a.reshape(lang.H // 4, 4, lang.W // 4, 4, 4).transpose(0, 2, 1, 3, 4)
    old, new = blocks(lang.rgba), blocks(atlas)
    changed = np.argwhere((old != new).any((2, 3, 4)))
    coded = bc7.encode_blocks(new[changed[:, 0], changed[:, 1]].reshape(-1, 16, 4))
    for k, (by, bx4) in enumerate(changed):
        at = lang.tex['data'] + ftex.tiled_offset(int(bx4), int(by), lang.tex['pitch'] // 4)
        data[at:at + 16] = coded[16 * k:16 * k + 16]
    return atlas, bytes(data), rects, art


def centred(parts, middle):
    """Layout rects of sprites set side by side: [(sprite size, its ink box, texels before its ink)], their ink as a whole
    centred on the axis and on the band's middle."""
    unit = bx.PX_PER_UNIT
    total = sum(box[2] - box[0] + gap for _, box, gap in parts)
    top, bottom = min(box[1] for _, box, _ in parts), max(box[3] for _, box, _ in parts)
    x, y0, out = -total / 2, middle - (top + bottom) / 2 / unit, []
    for (width, height), box, gap in parts:
        x0 = (x + gap - box[0]) / unit
        out.append((x0, y0, x0 + width / unit, y0 + height / unit))
        x += gap + box[2] - box[0]
    return out


def band_middles(lay, geo):
    """The middle of each row's band."""
    first = [s for s in lay.element_sprites(bx.layer_elements(lay, lay.part_index('NEW_GAME_00'), 0)[0]) if s['kind'] != tl.TEXTURED]
    bands = [lay.bounds(tl.POSITIONS, s['pos']) for s in first]
    rows = [(y0 + y1) / 2 for x0, y0, x1, y1 in bands if x0 < 0 < x1 and y1 - y0 == geo['pitch'] and y0 <= geo['origin'] <= y1]
    assert len(set(rows)) == 1, bands
    return [rows[0] + r * geo['pitch'] for r in range(3)]


def native_waves(lang, lay, name, spans):
    """How a row of the title lights up: [per span, a word and the part of its width, [per frame, how much of the letters
    there each group of strokes covers, white and black in turn]]."""
    native = copy.copy(lang)
    native.layout = lay
    frames = bx.plate_frames(lay, lay.part_index(name))
    white, _ = bx.colour_roles(lay)
    plates = sorted((s for s in lay.element_sprites(frames[0]) if s['kind'] == tl.TEXTURED), key=lambda s: lay.bounds(tl.POSITIONS, s['pos'])[0])
    grids = []
    for plate in plates:
        hole, _ = bx.holes(native.crop(plate['uv']))
        x0, y0, x1, y1 = lay.bounds(tl.POSITIONS, plate['pos'])
        columns = np.nonzero(hole.any(0))[0]
        grids.append((hole, x0, y0, hole.shape[1] / (x1 - x0), hole.shape[0] / (y1 - y0), columns[0], columns[-1] + 1))
    waves = [[] for _ in spans]
    for e in frames:
        covered, last = [], None
        for s in (s for s in lay.element_sprites(e) if s['kind'] != tl.TEXTURED):
            if (s['colour'] in white) != last:
                last = s['colour'] in white
                covered.append([np.zeros(hole.shape, bool) for hole, *_ in grids])
            x0, y0, x1, y1 = lay.bounds(tl.POSITIONS, s['pos'])
            for lit, (_, left, top, sx, sy, _, _) in zip(covered[-1], grids):
                c0, c1, r0, r1 = (max(0, round(v)) for v in ((x0 - left) * sx, (x1 - left) * sx, (y0 - top) * sy, (y1 - top) * sy))
                lit[r0:r1, c0:c1] = True
        for wave, (word, start, end) in zip(waves, spans):
            hole, *_, first, past = grids[word]
            part = slice(int(first + start * (past - first)), int(math.ceil(first + end * (past - first))))
            wave.append([float(lit[word][:, part][hole[:, part]].mean()) for lit in covered])
    return waves


def light_steps(waves):
    """The waves in steps of LIGHT_STEPS. A stroke only grows, black after white, and the two frames after the loop are the
    ones it starts again with."""
    steps = [[round(LIGHT_STEPS * share) for share in frame] for frame in waves]
    if len(steps) == LIGHT_FRAMES:
        for again, start in ((-2, LOOP_START), (-1, LOOP_START + 1)):
            white, black, *later = steps[start]
            assert not any(later), steps
            steps[again] = [LIGHT_STEPS, LIGHT_STEPS, white, black][:len(steps[again])]
            assert len(steps[again]) == 4 or not black, steps
    turned = steps if len(steps) == LIGHT_FRAMES else steps[::-1]  # chosen, the light goes out
    assert all(a <= b for before, after in zip(turned, turned[1:]) for a, b in zip(before, after)), steps
    assert all(black <= white for frame in steps for white, black in zip(frame[::2], frame[1::2])), steps
    return steps


def light_row(lang, lay, original, name, plates, suffixes=('_00', '_01', '_P00', '_P01')):
    """The write-on of a row for its new letters, each swept from its left side in the native rhythm at its place in the word.
    The game moves every sprite of a frame towards the one with its number in the next, so all frames list the same strokes."""
    parts = [lay.part_index(name + suffix) for suffix in suffixes]
    drawn = [e for p in parts for e in bx.plate_frames(original, p)]
    strokes = [s for e in drawn for s in original.element_sprites(e) if s['kind'] != tl.TEXTURED]
    taken = {s['pos'] for e in drawn for s in lay.element_sprites(e) if s['kind'] == tl.TEXTURED}
    free = sorted({s['pos'] for s in strokes} - taken)
    others = lay.users(set(range(lay.count(tl.PARTS))) - set(parts))
    assert not set(free) & {lay.sprite(i)['pos'] for i in others}, name
    assert len({(s['kind'], s['info'], s['tex'], s['uv']) for s in strokes}) == 1, name
    colours = [min(role) for role in bx.colour_roles(lay)]
    letters, spans = [], []
    native_words = sum(s['kind'] == tl.TEXTURED for s in original.element_sprites(drawn[0]))
    whole = min(r[0] for _, r in plates), max(r[2] for _, r in plates)
    for word, (image, rect) in enumerate(plates):
        hole, _ = bx.holes(image)
        unit = (rect[2] - rect[0]) / hole.shape[1]
        runs = bx.letters(hole)
        first, past = runs[0][0], runs[-1][1]
        for x0, x1, y0, y1 in runs:
            quads = [free.pop(0) for _ in range(LIGHT_STEPS + 1)]
            for step, quad in enumerate(quads):
                right = x0 + (x1 - x0) * step / LIGHT_STEPS
                lay.set_quad(tl.POSITIONS, quad, tl.rect_points(rect[0] + x0 * unit, rect[1] + y0 * unit, rect[0] + right * unit, rect[1] + y1 * unit))
            letters.append(quads)
            spans.append((min(word, native_words - 1), (x0 - first) / (past - first), (x1 - first) / (past - first)))
    bounds = [whole[0], min(r[1] for _, r in plates), whole[1], max(r[3] for _, r in plates)]
    done = {}
    for suffix in suffixes:
        waves = [light_steps(wave) for wave in native_waves(lang, original, name + suffix, spans)]
        for k, e in enumerate(bx.plate_frames(original, original.part_index(name + suffix))):
            lit = [(quads[wave[k][group]], colours[group % 2]) for group in range(len(waves[0][k])) for quads, wave in zip(letters, waves)]
            assert done.setdefault(e, lit) == lit, (name, e)
            first, count = original.element(e)
            start = first + count - native_words - len(lit)
            assert start >= first, (name, e)
            for slot, (quad, colour) in enumerate(lit):
                lay.set_sprite(start + slot, pos=quad, colour=colour)
            lay.write(tl.ELEMENTS, e, 0, struct.pack('<4f', *bounds))
            lay.write(tl.ELEMENTS, e, 16, struct.pack('<I', start))
            lay.write(tl.ELEMENTS, e, 22, struct.pack('<H', first + count - start))


def set_menu(lang, rects, art):
    """The layout of one version with the three rows in Portuguese."""
    original = tl.Layout(lang.layout.original)
    lay = lang.layout = tl.Layout(lang.layout.original)
    geo = bx.geometry(original)
    middles = band_middles(original, geo)
    game_uv = native_sprites(lang, 'GAME')
    crop = lambda uv: (lambda r: lang.redrawn[0][r[1]:r[3], r[0]:r[2]])(lang.uv_rect(uv))
    size = lambda image: (image.shape[1], image.shape[0])
    for text, row in ROWS.items():
        uvs, name, plates = native_sprites(lang, text), f'{text}_GAME', []
        for style in (lb.THIN, lb.BOLD):
            word, game = art[style, WORDS[text]], crop(game_uv[style])
            word_box, game_box = ink_box(word, style), ink_box(game, style)
            gap = word_gap(lang.pools[style], WORDS[text], game_box[2] - game_box[0])
            word_rect, game_rect = centred([(size(word), word_box, 0), (size(game), game_box, gap)], middles[row])
            if style == lb.THIN:
                for uv, rect in ((uvs[style], word_rect), (game_uv[style], game_rect)):
                    shown = geo['rows'][row][uv]
                    lay.set_quad(tl.POSITIONS, shown['main']['pos'], tl.rect_points(*rect))
                    lay.set_quad(tl.POSITIONS, shown['shadow']['pos'], tl.rect_points(*(v + SHADOW for v in rect)))
            else:
                for uv, rect in ((uvs[style], word_rect), (game_uv[style], game_rect)):
                    (plate,) = [s for s in geo['plates'][row] if s['uv'] == uv]
                    lay.set_quad(tl.POSITIONS, plate['pos'], tl.rect_points(*rect))
                plates = [(word, word_rect), (game, game_rect)]
            lay.set_quad(tl.UVS, uvs[style], bx.uv_points(lang, rects[style, WORDS[text]]))
        light_row(lang, lay, original, name, plates)
    bold, thin = art[lb.BOLD, EXIT_LABEL], art[lb.THIN, EXIT_LABEL]
    (plate3,), (main3,) = (centred([(size(image), ink_box(image, style), 0)], middles[2]) for style, image in ((lb.BOLD, bold), (lb.THIN, thin)))
    plate2 = next(s for s in geo['plates'][1] if s['uv'] == native_sprites(lang, 'LOAD')[lb.BOLD])
    bx.edit_layout(lang, geo, bx.uv_points(lang, rects[lb.BOLD, EXIT_LABEL]), bx.uv_points(lang, rects[lb.THIN, EXIT_LABEL]),
                   plate3, main3, tuple(v + SHADOW for v in main3), plate2, bold, bx.native_rhythm(lang, original))
    light_row(lang, lay, original, 'EXTRA_GAME', [(bold, plate3)], ('_P00', '_P01'))
    return plate3, main3


def check_atlas_use(lang, rects):
    """Nothing the edited layout still samples lies under the label's own regions."""
    own = {rects[lb.BOLD, EXIT_LABEL], rects[lb.THIN, EXIT_LABEL]}
    sprites = [lang.layout.sprite(i) for i in range(lang.layout.count(tl.SPRITES))]
    for x0, y0, x1, y1 in {lang.uv_rect(s['uv']) for s in sprites if s['kind'] == tl.TEXTURED and s['tex'] == bx.TEXT_TEXTURE} - own:
        assert not any(x0 < c and a < x1 and y0 < d and b < y1 for a, b, c, d in own), (lang.key, (x0, y0, x1, y1))


def entry_of(variants, pools):
    """The asset entry of one atlas: Exit Game's label, and per layout its edits."""
    atlas, ftx, rects, art = variants[0].redrawn
    drawn, placed = [], []
    for lang in variants:
        lang_pt = copy.copy(lang)
        lang_pt.key, lang_pt.pools = KEY + lang.suffix, pools
        placed.append(set_menu(lang_pt, rects, art))
        plates = {uv: letter_spans(lang.crop(uv)) for uv, (kind, text) in lang.sources.items() if kind != lb.THIN and text == 'PRESS ANY BUTTON'}
        widen_strokes(lang_pt.layout, lang, plates)
        check_atlas_use(lang_pt, rects)
        lang_pt.rgba, lang_pt.ftx = atlas, ftx
        drawn.append(lang_pt)
    labels = [(rects[style, EXIT_LABEL], art[style, EXIT_LABEL]) for style in (lb.BOLD, lb.THIN)]
    with_label = atlas.copy()
    for rect, image in labels:
        put(with_label, rect, image)
    return drawn, dict(atlas=with_label, regions=[bx.encode_region(drawn[0], with_label, rect) for rect, _ in labels],
                       edits=[lang.layout.byte_edits() for lang in drawn], bold=labels[0][1], thin=labels[1][1], rects=placed,
                       bold_rect=labels[0][0], thin_rect=labels[1][0])


def without_portuguese(asset):
    """The other languages' entries as the asset stores them, and how many they are."""
    assert asset[:8] == bx.MAGIC and zlib.crc32(asset[:-4]) == struct.unpack_from('<I', asset, len(asset) - 4)[0]
    at, kept, count = 12, b'', 0
    for _ in range(struct.unpack_from('<I', asset, 8)[0]):
        start = at
        at += 12 + 16 + 20
        regions = struct.unpack_from('<I', asset, at)[0]
        at += 4
        for _ in range(regions):
            pool, runs = struct.unpack_from('<2I', asset, at + 20)
            at += 28 + 16 * pool + 4 * runs
        layouts = struct.unpack_from('<I', asset, at)[0]
        at += 4
        for _ in range(layouts):
            edits = struct.unpack_from('<I', asset, at + 60)[0]
            at += 64
            for _ in range(edits):
                at += 8 + 2 * asset[at + 1]
        if not asset[start:start + 12].startswith(KEY.encode()):
            kept, count = kept + asset[start:at], count + 1
    assert at == len(asset) - 4
    return kept, count


def write_asset(path, results):
    kept, count = without_portuguese(path.read_bytes())
    scratch = path.with_suffix('.tmp')
    bx.write_asset(scratch, results)
    own = scratch.read_bytes()[12:-4]
    scratch.unlink()
    out = bx.MAGIC + struct.pack('<I', len(results) + count) + own + kept
    path.write_bytes(out + struct.pack('<I', zlib.crc32(out)))


def titles(a):
    """Per atlas its versions: (suffix, layouts tagged as the other languages' ones)."""
    usa = bx.title_files(a.cache, 'english', bx.usa_title(a.folder, None, 'english', 'US'))
    japan = bx.title_files(a.cache, 'japanese', bx.japan_title(a.japan, a.japan_update))
    asia = [(s, bx.title_files(a.cache, k, bx.asia_title(a.asia, s))) for k, s in (('schinese', 'CN'), ('tchinese', 'TW'))]
    make = lambda suffix, title, i, tag, shift: bx.Language('english', 'EXIT', bx.english_rows(shift), title[0], title[1][i], title[2], tag, True)
    out = [('us', [make('us', usa, 0, '', 0)]),
           ('jp', [make('jp', japan, 0, 'base', -2), make('jp', japan, 1, 'update', 0)])]
    out += [(s.lower(), [make(s.lower(), title, 0, '', 0)]) for s, title in asia]
    for suffix, variants in out:
        for lang in variants:
            lang.suffix = suffix
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('folder')
    ap.add_argument('--japan', required=True)
    ap.add_argument('--japan-update', action='append', required=True)
    ap.add_argument('--asia', required=True)
    ap.add_argument('--pack', default=str(HERE.parents[1] / 'localization' / 'pt-BR' / 'visual' / 'gui-title.pic'))
    ap.add_argument('--cache')
    ap.add_argument('--asset', default=str(HERE.parents[1] / 'assets' / 'exit_game' / 'title-labels.bin'))
    ap.add_argument('--preview')
    a = ap.parse_args()
    letters = []
    for k, s, label, src in bx.LANGUAGES:
        ftx, layouts, rgba = bx.title_files(a.cache, k, bx.usa_title(a.folder, None, k, s))
        letters.append(bx.Language(k, label, src, ftx, layouts[0], rgba, joined=k == 'english'))
    pools, _ = bx.build_pools(letters)
    pools = portuguese_pools(pools)
    versions, results, redrawn = titles(a), [], []
    for _, variants in versions:
        art = redraw(variants, pools)
        for lang in variants:
            lang.redrawn = art
        redrawn.append(picture_pack.target(picture_pack.OWN_ICONS, bytes(variants[0].ftx), art[1]))
        results.append(entry_of(variants, pools))
    for i, (drawn, plan) in enumerate(results):
        others = letters + [v[0] for _, v in versions] + [d[0] for j, (d, _) in enumerate(results) if j != i]
        others = [o for o in others if o.tex['width'] == drawn[0].tex['width']]
        plan['reference'] = reference_of(drawn[0], versions[i][1][0], others, [r for r, _, _ in plan['regions']])
        print(f'{drawn[0].key}: label at {plan["bold_rect"][:2]}, reference {plan["reference"][0]}, {[len(e) for e in plan["edits"]]} layout records')
        if a.preview:
            bx.preview(Path(a.preview), drawn, plan)
    write_asset(Path(a.asset), results)
    Path(a.pack).write_bytes(picture_pack.write('gui/title.ftx', redrawn))


if __name__ == '__main__':
    main()
