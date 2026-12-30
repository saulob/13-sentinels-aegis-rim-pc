#!/usr/bin/env python3
"""The title menu in Brazilian Portuguese: NOVO JOGO, CARREGAR JOGO, SAIR DO JOGO and APERTE UM BOTÃO.

The words are set from the title's own letters inside the sprites each version's title already has, so the result works
with the game's own layout. Exit Game's row and the write-on strokes that show through the new letters are entries of
assets/exit_game/title-labels.bin, tried before the original languages' ones.

    portuguese.py <USA 1.00 folder> --japan DIR --japan-update DIR... --asia DIR [--cache DIR] [--asset FILE] [--pack FILE]
"""
import argparse
import copy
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
EXIT_WORD = 'SAIR DO'
KEY = 'ptbr-'
STROKE = {lb.BOLD: 15, lb.THIN: 5.5}
WIDENED = {lb.BOLD: .38, lb.THIN: .8}  # how much of a squeezed letter's lost stroke is given back
LETTER_EDGE = 3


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


def redraw(lang, pools):
    """(the atlas, the whole texture file) with the rows in Portuguese."""
    atlas, data = lang.rgba.copy(), bytearray(lang.ftx)
    for uv, (kind, text) in lang.sources.items():
        if text not in WORDS:
            continue
        x0, y0, x1, y1 = lang.uv_rect(uv)
        atlas[y0:y1, x0:x1] = redrawn_row(lang.crop(uv), kind, text, pools)
    blocks = lambda a: a.reshape(lang.H // 4, 4, lang.W // 4, 4, 4).transpose(0, 2, 1, 3, 4)
    old, new = blocks(lang.rgba), blocks(atlas)
    changed = np.argwhere((old != new).any((2, 3, 4)))
    coded = bc7.encode_blocks(new[changed[:, 0], changed[:, 1]].reshape(-1, 16, 4))
    for k, (by, bx4) in enumerate(changed):
        at = lang.tex['data'] + ftex.tiled_offset(int(bx4), int(by), lang.tex['pitch'] // 4)
        data[at:at + 16] = coded[16 * k:16 * k + 16]
    return atlas, bytes(data)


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


def close_set(pools):
    """The pools a little narrower and closer: the label must fit in the space the atlases have left."""
    out = {}
    for style, pool in pools.items():
        out[style] = near = copy.copy(pool)
        near.space = pool.space * .6
        near.glyphs = {c: lb.Glyph(c, resized(g.cover, round(g.width * .83), g.cover.shape[0]), g.top, g.source) for c, g in pool.glyphs.items()}
        near.sides = {c: (a - 1.5, b - 1.5) for c, (a, b) in pool.sides.items()}
    return out


def entry_of(variants, pools, own):
    """The asset entry of one atlas: Exit Game's label, and per layout its edits."""
    drawn = []
    for lang in variants:
        lang_pt = copy.copy(lang)
        lang_pt.key, lang_pt.label, lang_pt.segments = KEY + lang.suffix, EXIT_WORD, {}
        for uv, (kind, text) in lang.sources.items():
            widths = {c: g.width - 4 for c, g in pools[lb.THIN if kind != lb.BOLD else lb.BOLD].glyphs.items()}
            lang_pt.segments[uv] = lb.segment(lang.crop(uv), lb.THIN if kind == lb.THIN else lb.BOLD, text, '', widths)
        lang_pt.rgba, lang_pt.ftx = lang.redrawn
        lang_pt.layout = tl.Layout(lang.layout.original)
        lang_pt.rhythm_of = lang
        drawn.append(lang_pt)
    plan = bx.plan(drawn, close_set(pools), own)
    for lang, lang_pt in zip(variants, drawn):
        plates = {uv: letter_spans(lang.crop(uv)) for uv, (kind, text) in lang.sources.items() if kind != lb.THIN and text in WORDS}
        widen_strokes(lang_pt.layout, lang, plates)
    plan['edits'] = [lang.layout.byte_edits() for lang in drawn]
    return drawn, plan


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
        art = redraw(variants[0], pools)
        for lang in variants:
            lang.redrawn = art
        redrawn.append(picture_pack.target(picture_pack.OWN_ICONS, bytes(variants[0].ftx), art[1]))
        results.append(entry_of(variants, pools, {}))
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
