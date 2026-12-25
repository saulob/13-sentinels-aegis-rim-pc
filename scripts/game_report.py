"""Read-only report on the executables of an extracted game folder (plaintext SELF check, SDK, modules, imports).

Usage: python scripts/game_report.py [--structure] <game dir>

--structure adds the lines the launcher logs for an executable it does not know, so a player's log can be compared with a
local copy without the player's file.
"""
import argparse
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import game_profiles  # noqa: E402
from ps4_module import CANONICAL_ALGORITHM, describe_self, procparam_sdk_version, read_module  # noqa: E402


def describe(path):
    module = read_module(path)
    imports = sum(1 for s in module['symbols'] if not s['section'] and s['identity'])
    exports = sum(1 for s in module['symbols'] if s['section'] and s['identity'])
    sdk = procparam_sdk_version(module)
    return module, imports, exports, sdk


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('game', type=Path)
    parser.add_argument('--structure', action='store_true', help='add the header fields and the SHA-256 of each segment')
    args = parser.parse_args()
    game = args.game
    profile = game_profiles.profile(game)
    status = 0
    names = ['eboot.bin'] + [f'sce_module/{m.name}' for m in sorted((game / 'sce_module').glob('*.prx'))]
    for name in names:
        path = game / name
        try:
            module, imports, exports, sdk = describe(path)
        except (OSError, ValueError, StopIteration, KeyError) as error:
            print(f'  {name}: not a readable plaintext SELF ({error})')
            status = 1
            continue
        extra = f', SDK {sdk:#x}, NEEDED {len(module["needed"])}' if sdk else ''
        print(f'  {name}: plaintext SELF, {path.stat().st_size:,} bytes, imports {imports}, exports {exports}, '
              f'relocations {len(module["relocs"])}{extra}')
        print(f'    sha256 {module["sha256"]}')
        print(f'    canonical identity ({CANONICAL_ALGORITHM}) {module["canonical_sha256"] or "none"}')
        for line in describe_self(path.read_bytes()) if args.structure else ():
            print(f'    {line}')
        if profile and name == profile['entry']:
            version = game_profiles.version_of(game)
            build = profile['versions'].get(version or '')
            matches = bool(build) and game_profiles.accepts_eboot(build, module['sha256'], module['canonical_sha256'])
            print(f'    profile: version {version or "unknown"}, entry hash '
                  f'{"matches" if matches else "DOES NOT match"} the profile')
            if not matches:
                status = 1
    if profile:
        missing = [m for m in profile['modules'] if not (game / 'sce_module' / m).is_file()]
        print(f'  profile modules: {", ".join(profile["modules"])}' + (f'  MISSING: {", ".join(missing)}' if missing else ''))
        status = status or int(bool(missing))
    return status


if __name__ == '__main__':
    sys.exit(main())
