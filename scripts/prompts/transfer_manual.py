#!/usr/bin/env python3
"""Builds the Xbox prompt patch for the manual pages of a translation from the icons the English pages already have.

    transfer_manual.py ENGLISH_DIR ENGLISH_PATCH TRANSLATED_DIR OUT.dcpx --work WORK_DIR

ENGLISH_DIR holds Manual/ManualNN.ftx of ROBO_US.CPK, TRANSLATED_DIR the translation's pages of the same names, and
ENGLISH_PATCH is the committed patch those English pages are for. The letters are taken from the patched English pages, so
no font is needed. The targets name no archive: the launcher finds the page by its CRC32 (launcher/mods/mod_prompts.h).
"""
import argparse
import struct
import sys
import zlib
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw
from scipy import ndimage

sys.path.insert(0, str(Path(__file__).resolve().parent))
import build_prompts
import draw_manual
import ftex
import make_dcpx


def read_patch(path):
    """{(archive, entry): (crc before, crc after, [(offset, 16 bytes)])}, names in lower case."""
    data = Path(path).read_bytes()
    assert data[:8] == make_dcpx.MAGIC, 'not a DCPX3 patch'
    count, pos, out = struct.unpack_from('<I', data, 8)[0], 12, {}
    for _ in range(count):
        names = []
        for _ in range(2):
            size = struct.unpack_from('<H', data, pos)[0]
            names.append(data[pos + 2:pos + 2 + size].decode().lower())
            pos += 2 + size
        _, before, after, runs = struct.unpack_from('<IIII', data, pos)
        pos += 16
        out[tuple(names)] = before, after, [(struct.unpack_from('<I', data, pos + i * 20)[0], data[pos + i * 20 + 4:pos + i * 20 + 20])
                                            for i in range(runs)]
        pos += runs * 20
    return out


def apply_runs(blob, runs):
    out = bytearray(blob)
    for offset, data in runs:
        out[offset:offset + 16] = data
    return bytes(out)


def page_of(blob):
    return np.array(ftex.decode(blob, ftex.textures(blob)[0]).convert('RGB'))


def icons(rgb, templates, aligned):
    gray = rgb.mean(-1)
    for kind, s, comp in draw_manual.candidates(rgb):
        name = draw_manual.classify(kind, gray[s[0], s[1]], templates, aligned)
        if name:
            yield kind, name, (s[1].start, s[0].start, s[1].stop, s[0].stop), comp


def letters(crop, base):
    """How much of the white letter covers each pixel of a crop painted in the flat colour `base`."""
    axis = 255.0 - np.asarray(base, np.float32)
    return np.clip(((crop.astype(np.float32) - base) @ axis) / (axis @ axis), 0, 1)


def donors(english, patch, templates):
    """{(kind, name): [(width, height, letter coverage)]} from the patched English pages."""
    found = {}
    for path in sorted(Path(english).glob('Manual*.ftx')):
        blob = path.read_bytes()
        entry = patch.get(('robo_us.cpk', f'manual/{path.name.lower()}'))
        if not entry:
            continue
        before, after, runs = entry
        assert zlib.crc32(blob) == before, f'{path.name} is not the page the patch is for'
        patched = apply_runs(blob, runs)
        assert zlib.crc32(patched) == after, path.name
        rgb, xbox = page_of(blob), page_of(patched)
        for kind, name, (x0, y0, x1, y1), comp in icons(rgb, templates, False):
            crop = xbox[y0:y1, x0:x1]
            if kind == 'circle':
                cover = letters(crop, np.array(draw_manual.XBOX[draw_manual.FACE[name]], np.float32))
                yy, xx = np.mgrid[0:y1 - y0, 0:x1 - x0]
                h, w = cover.shape
                cover[((yy - (h - 1) / 2) / (h * 0.42)) ** 2 + ((xx - (w - 1) / 2) / (w * 0.42)) ** 2 > 1] = 0
            else:
                inner = ndimage.binary_erosion(comp, iterations=2)
                black = np.median(crop[inner & (crop.mean(-1) < 60)], axis=0)
                cover = letters(crop, black.astype(np.float32)) * inner
            found.setdefault((kind, name), []).append((x1 - x0, y1 - y0, cover))
    return found


def fitted(options, w, h):
    """The donor closest in size, centred in w x h without scaling the letter."""
    dw, dh, cover = min(options, key=lambda d: abs(d[0] - w) + abs(d[1] - h))
    out = np.zeros((h, w), np.float32)
    x, y = (w - dw) // 2, (h - dh) // 2
    sx, sy, dx, dy = max(-x, 0), max(-y, 0), max(x, 0), max(y, 0)
    cw, ch = min(dw - sx, w - dx), min(dh - sy, h - dy)
    out[dy:dy + ch, dx:dx + cw] = cover[sy:sy + ch, sx:sx + cw]
    return out


def mix(region, colour, cover):
    region[:] = np.rint(region * (1 - cover[..., None]) + np.asarray(colour, np.float32) * cover[..., None]).astype(np.uint8)


def paint(rgb, templates, letters_of):
    done = []
    for kind, name, (x0, y0, x1, y1), comp in list(icons(rgb.copy(), templates, True)):
        w, h = x1 - x0, y1 - y0
        cover = fitted(letters_of[kind, name], w, h)
        if kind == 'circle':
            outer = (x0 - 2, y0 - 2, x1 + 2, y1 + 2)
            rgb[y0 - 2:y1 + 2, x0 - 2:x1 + 2] = draw_manual.background(rgb, outer)
            disc = Image.new('L', (w * 8, h * 8), 0)
            ImageDraw.Draw(disc).ellipse((0, 0, w * 8 - 1, h * 8 - 1), fill=255)
            mix(rgb[y0:y1, x0:x1], draw_manual.XBOX[draw_manual.FACE[name]], np.asarray(disc.resize((w, h), Image.LANCZOS), np.float32) / 255)
        else:
            region = rgb[y0:y1, x0:x1]
            black = np.median(region[comp & (region.mean(-1) < 60)], axis=0).astype(np.uint8)
            region[ndimage.binary_erosion(comp, iterations=2)] = black
        mix(rgb[y0:y1, x0:x1], (255, 255, 255), cover)
        done.append((kind, name))
    return done


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('english')
    ap.add_argument('english_patch')
    ap.add_argument('translated')
    ap.add_argument('out')
    ap.add_argument('--work', required=True)
    args = ap.parse_args()
    work = Path(args.work)
    work.mkdir(parents=True, exist_ok=True)
    templates = build_prompts.load_templates(Path(args.english), work)
    letters_of = donors(args.english, read_patch(args.english_patch), templates)
    targets, total = [], 0
    for path in sorted(Path(args.translated).glob('Manual*.ftx')):
        blob = path.read_bytes()
        rgb = page_of(blob)
        edited = rgb.copy()
        done = paint(edited, templates, letters_of)
        if not done:
            continue
        rgba = np.dstack([edited, np.full(edited.shape[:2], 255, np.uint8)])
        targets.append(('', f'Manual/{path.name}', blob,
                        build_prompts.patched_pack(blob, ftex.textures(blob)[0], rgba, (edited != rgb).any(-1))))
        total += len(done)
        print(f'{path.name}: {len(done)} icons')
    print(make_dcpx.write_patch(args.out, targets), 'bytes:', args.out, total, 'icons on', len(targets), 'pages')


if __name__ == '__main__':
    main()
