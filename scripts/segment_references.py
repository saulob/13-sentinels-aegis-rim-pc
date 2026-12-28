"""Writes launcher/segment_references.inc: place, size and SHA-256 of each loaded segment of the supported builds' executables
and modules. The diagnosis of an unsupported build compares its segments with them. Only hashes are written, no contents.

Usage: python scripts/segment_references.py <game folder> [<game folder> ...]
Each folder holds eboot.bin and sce_module; a file that belongs to no supported build is refused.
"""
import argparse
import hashlib
from pathlib import Path

from ps4_module import NEVER_LOADED, canonical_sha256, parse_self, span

ROOT = Path(__file__).resolve().parent.parent
FILES = ('eboot.bin', 'sce_module/libc.prx', 'sce_module/libSceFios2.prx', 'sce_module/libSceNpToolkit2.prx')


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('folders', nargs='+', type=Path)
    parser.add_argument('--out', type=Path, default=ROOT / 'launcher' / 'segment_references.inc')
    args = parser.parse_args()
    known = (ROOT / 'launcher' / 'game_profile.cpp').read_text(encoding='utf-8')
    files = {}
    for folder in args.folders:
        for name in FILES:
            data = (folder / name).read_bytes()
            digests = (canonical_sha256(data), hashlib.sha256(data).hexdigest())
            identity = next((digest for digest in digests if f'"{digest}"' in known), None)
            if not identity:
                raise SystemExit(f'{folder / name} is no supported build\'s')
            elf, _, headers, _, _ = parse_self(data)
            files[identity] = [(p['type'], p['flags'], p['vaddr'], p['filesz'], p['memsz'],
                                hashlib.sha256(span(elf, p['offset'], p['filesz'])).hexdigest())
                               for p in headers if p['type'] not in NEVER_LOADED]
    lines = ['// Made by scripts/segment_references.py.']
    for identity, segments in sorted(files.items()):
        lines += [f'{{"{identity}", {kind:#x}, {flags:#x}, {address:#x}, {size:#x}, {memory:#x},\n "{digest}"}},'
                  for kind, flags, address, size, memory, digest in segments]
    args.out.write_text('\n'.join(lines) + '\n', encoding='utf-8', newline='\n')
    print(f'{args.out.name}: {len(files)} files, {sum(map(len, files.values()))} segments')


if __name__ == '__main__':
    main()
