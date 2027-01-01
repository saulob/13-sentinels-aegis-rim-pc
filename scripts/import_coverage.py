"""Static import coverage of a game folder: which imports the runtime binds, without running anything.

An unbound import stops the game only when it is called, so this lists what can stop it, not what will. Bindings are read
from the sources: "NID#library" literals, the RuntimeExport name tables and the video core's LIB_FUNCTION registrations.
The eboot's imports of a bundled module bind to that module's exports.

Usage: python scripts/import_coverage.py <game dir> [--eboot-only] [--json FILE]
       python scripts/import_coverage.py --images <folder with <build>/boot.bin and image.json> [--json FILE]
"""
import argparse
import collections
import json
from pathlib import Path
import re
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import game_profiles  # noqa: E402
from ps4_module import read_module  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
LITERAL = re.compile(r'"([A-Za-z0-9+\-]{11})#(lib\w+)"')
TABLE = re.compile(r'\{\s*"([A-Za-z_]\w*)"\s*,\s*[A-Za-z_(&]')
GPU = re.compile(r'LIB_FUNCTION\(\s*"([A-Za-z0-9+\-]{11})"')
NAME = re.compile(r'\{"([^"#]+)#(\w+)","([^"]+)"\}')
RUNTIME_SOURCES = ('src/*.c', 'src/*.cpp', 'src/trophies/*.cpp')
GPU_SOURCES = ('gpu/shim/*.cpp', 'gpu/shim/**/*.cpp', 'gpu/shadps4/core/libraries/videodec/*.cpp', 'gpu/shadps4/core/libraries/gnmdriver/*.cpp',
               'gpu/shadps4/core/libraries/videoout/*.cpp', 'gpu/shadps4/core/libraries/kernel/*.cpp')


def runtime_bindings():
    literals, tables, gpu = set(), set(), set()
    for pattern in RUNTIME_SOURCES:
        for path in ROOT.glob(pattern):
            text = path.read_text(errors='replace')
            literals.update(LITERAL.findall(text))
            tables.update(TABLE.findall(text))
    for pattern in GPU_SOURCES:
        for path in ROOT.glob(pattern):
            gpu.update(GPU.findall(path.read_text(errors='replace')))
    names = {(n, lib): symbol for n, lib, symbol in NAME.findall((ROOT / 'src' / 'import_names.inc').read_text())}
    return literals, tables, gpu, names


def module_imports(path):
    module = read_module(path)
    imports = {(s['identity'][0], 'libkernel' if s['identity'][1][0] == 'libScePosix' else s['identity'][1][0])
               for s in module['symbols'] if s['identity'] and not s['section']}
    exports = {s['identity'][0] for s in module['symbols'] if s['identity'] and s['section']}
    return imports, exports


def boot_image_imports(boot):
    """(the eboot's imports, the bundled modules') of a prepared boot image, as (NID, library)."""
    if boot[:8] != b'TSRBOOT1':
        raise ValueError('not a boot image')
    header = struct.unpack_from('<12Q', boot, 8)
    image_bytes, segments, relocations, count, modules = header[0], header[2], header[3], header[4], header[11]
    at = 8 + 12 * 8
    eboot_end = min((struct.unpack_from('<Q', boot, at + i * 56)[0] for i in range(modules)), default=image_bytes)
    at += modules * 56
    at += 8 + struct.unpack_from('<Q', boot, at)[0] * 24 + segments * 24
    if at + count * 128 + relocations * 32 + image_bytes != len(boot):
        raise ValueError('a boot image of another size than it says')
    names = [tuple(boot[at + i * 128:at + (i + 1) * 128].split(b'\0', 1)[0].decode('ascii').split('#')) for i in range(count)]
    eboot, bundled = set(), set()
    for target, kind, value, _ in struct.iter_unpack('<4Q', boot[at + count * 128:at + count * 128 + relocations * 32]):
        if kind in (1, 2):
            (eboot if target < eboot_end else bundled).add(names[value])
    return eboot, bundled


def unbound(wanted, native, bindings):
    literals, tables, gpu, names = bindings
    return sorted((library, names.get((nid, library), nid)) for nid, library in wanted
                  if (nid, library) not in literals and nid not in gpu and names.get((nid, library)) not in tables and (nid, library) not in native)


def check_images(folder, output):
    """Every supported build's real boot image: what its eboot imports must be bound. Returns the exit code."""
    bindings, failed, checks, report = runtime_bindings(), 0, 0, {}
    for title, profile in game_profiles.PROFILES.items():
        for version, build in profile['versions'].items():
            key = f'{title}-{version}'
            image = folder / key
            if not (image / 'boot.bin').is_file() or not (image / 'image.json').is_file():
                print(f'skipped: no real boot image of {key}')
                continue
            checks += 3
            try:
                told = json.loads((image / 'image.json').read_text(encoding='utf-8'))
                eboot, bundled = boot_image_imports((image / 'boot.bin').read_bytes())
            except (ValueError, struct.error, IndexError, UnicodeDecodeError) as error:
                print(f'FAIL {key}: {error}')
                failed += 1
                continue
            native = {tuple(name.split('#')) for name in told['import_list']} - {tuple(name.split('#')) for name in told['unresolved_imports']}
            missing, later = unbound(eboot, native, bindings), unbound(bundled - eboot, native, bindings)
            wrong = [] if game_profiles.accepts_eboot(build, told['eboot_sha256'], told.get('eboot_canonical_sha256')) else ['its executable is not that of this version']
            if len(eboot) < 300 or len(eboot | bundled) != told['imports']:
                wrong.append(f'{len(eboot)} imports of the eboot, {len(eboot | bundled)} of {told["imports"]} in all')
            wrong += [f'{library} {name} has no binding' for library, name in missing]
            report[key] = {'eboot': len(eboot), 'all': told['imports'], 'unbound': [' '.join(item) for item in missing], 'bundled_only_unbound': [' '.join(item) for item in later]}
            if wrong:
                failed += 1
                print(f'FAIL {key}: ' + '; '.join(wrong[:20]))
                continue
            libraries = collections.Counter(library for library, _ in later)
            print(f'note: {key}: the eboot\'s {len(eboot)} imports are bound; of the bundled modules alone {len(later)} are not ({", ".join(f"{n} {library}" for library, n in libraries.most_common())})')
            print(f'coverage: Functions the game imports | {key}')
    # A binding taken away must be missed in every version.
    if report:
        literals, tables, gpu, names = bindings
        checks += 1
        eboot, _ = boot_image_imports((folder / next(iter(report)) / 'boot.bin').read_bytes())
        if len(unbound(eboot, set(), (set(), set(), set(), names))) != len(eboot):
            failed += 1
            print('FAIL counterproof: imports without any binding pass')
    if output:
        output.write_text(json.dumps(report, indent=2) + '\n')
    print(f'imports: {checks} checks, {failed} failed')
    return 1 if failed else 0


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('game', type=Path, nargs='?')
    parser.add_argument('--images', type=Path, metavar='FOLDER', help='the real boot images of the supported builds, each in a folder of its name')
    parser.add_argument('--eboot-only', action='store_true', help='leave out what only the bundled modules import')
    parser.add_argument('--json', type=Path)
    args = parser.parse_args()
    if bool(args.game) == bool(args.images):
        parser.error('a game folder or --images')
    if args.images:
        return check_images(args.images, args.json)
    profile = game_profiles.profile(args.game)
    if not profile:
        sys.exit(f'{args.game}: not a supported game folder')

    eboot, _ = module_imports(args.game / profile['entry'])
    wanted, exported = set(eboot), set()
    for name in profile['modules']:
        imports, exports = module_imports(args.game / 'sce_module' / name)
        exported |= exports
        if not args.eboot_only:
            wanted |= imports

    literals, tables, gpu, names = runtime_bindings()
    bound, native, missing = 0, 0, collections.defaultdict(list)
    for nid, library in sorted(wanted):
        symbol = names.get((nid, library))
        if (nid, library) in literals or nid in gpu or symbol in tables:
            bound += 1
        elif nid in exported:
            native += 1
        else:
            missing[library].append(symbol or nid)
    total_missing = sum(map(len, missing.values()))
    print(f'{args.game}: {len(wanted)} imports: {bound} runtime, {native} bundled modules, {total_missing} unbound')
    for library, symbols in sorted(missing.items(), key=lambda item: (-len(item[1]), item[0])):
        print(f'  {library}: {len(symbols)}')
        for symbol in sorted(symbols):
            print(f'    {symbol}')
    if args.json:
        args.json.write_text(json.dumps({'total': len(wanted), 'runtime': bound, 'bundled': native,
                                         'unbound': {k: sorted(v) for k, v in missing.items()}}, indent=2) + '\n')
    return 0


if __name__ == '__main__':
    sys.exit(main())
