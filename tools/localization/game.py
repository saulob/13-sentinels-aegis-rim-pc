"""The player's own copy of the game, read only: an extracted or installed game folder, with its updates' folders laid over it."""
import hashlib
import re
import struct
import sys
from pathlib import Path

import catalog
import fmsb

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / 'scripts'), str(ROOT / 'scripts' / 'prompts')]
from cpk import Cpk, UtfTable  # noqa: E402
from game_profiles import PROFILES  # noqa: E402

# Archive suffix of each text language, as kLanguages, kJapaneseLanguages and kAsianLanguages of launcher/game_profile.cpp.
LANGUAGES = {'english': 'US', 'french': 'FR', 'german': 'GE', 'italian': 'IT', 'spanish': 'SP', 'japanese': '',
             'tchinese': 'TW', 'schinese': 'CN'}
IDEOGRAPHIC = ('japanese', 'tchinese', 'schinese')
JAPANESE = re.compile('[\u3040-\u30ff\u4e00-\u9fff]')


class GameError(ValueError):
    pass


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def build_of(key):
    title, _, version = key.partition('-')
    build = PROFILES.get(title, {}).get('versions', {}).get(version)
    if not build:
        raise GameError('%s is not a supported build' % key)
    return build


def suffix(archive):
    """US of ROBO_PATCH_US.CPK, empty for an archive without a language."""
    stem = archive[:-4]
    return stem[-2:] if stem[-3:-2] == '_' else ''


def archives_of(key, language):
    """The archives a build reads in a language, in the order they are laid over each other; empty when it has none of it."""
    build = build_of(key)
    names = [build['regional_archive']] + [name for name in build['extra_files'] if name.endswith('.CPK')]
    if LANGUAGES.get(language) not in map(suffix, names):
        return []
    return [name for name in names if suffix(name) in (suffix(names[0]), LANGUAGES[language])]


class Archive(Cpk):
    """A CPK as the game shipped it: where the Xbox icons are installed, their undo record holds the original table."""

    def __init__(self, path):
        super().__init__(path)
        undo = Path(str(path) + '.undo')
        if undo.is_file():
            data = undo.read_bytes()
            if data[:8] != b'DCPUNDO1':
                raise GameError('%s is not an undo record this tool knows' % undo.name)
            table = UtfTable(data[28:28 + struct.unpack_from('<I', data, 24)[0]])
            self.entries = [dict(path=(row['DirName'] + '/' if row['DirName'] else '') + row['FileName'], size=row['FileSize'],
                                 extract_size=row['ExtractSize'], offset=self.toc_base + row['FileOffset']) for row in table.rows]
        self.by_path = {entry['path'].lower(): entry for entry in self.entries}


class Game:
    """One build's files in one text language: the last archive that holds an entry decides, as in the game."""

    def __init__(self, folders, key, language='english'):
        self.key, self.language, self.folders = key, language, [Path(folder) for folder in folders]
        wanted = archives_of(key, language)
        if not wanted:
            raise GameError('%s has no %s texts' % (key, language))
        self.archives = []
        for name in wanted:
            found = [folder / name for folder in self.folders if (folder / name).is_file()]
            if not found:
                raise GameError('%s is missing in %s' % (name, ', '.join(str(folder) for folder in self.folders)))
            self.archives.append(Archive(found[-1]))
        self._read = {}

    def paths(self, *suffixes):
        return sorted({path for archive in self.archives for path in archive.by_path if path.endswith(suffixes)})

    def read(self, path):
        if path not in self._read:
            holder = next((archive for archive in reversed(self.archives) if path in archive.by_path), None)
            if holder is None:
                raise GameError('%s has no %s' % (self.key, path))
            self._read[path] = holder.read(holder.by_path[path])
        return self._read[path]

    def text_tables(self):
        """({table: its records}, the tables no version translates)."""
        texts, left = {}, []
        for path in self.paths('.fms'):
            if not path.startswith('fms/'):
                continue  # script labels and stage data, without text
            records = fmsb.parse(self.read(path))
            held = [record for record in records if record]
            if self.language in IDEOGRAPHIC:
                unused = catalog.stem(path) not in catalog.KINDS
            else:
                unused = sum(bool(JAPANESE.search(record)) for record in held) * 2 > len(held)
            if unused:
                left.append(path)
            elif held:
                texts[path] = records
        return texts, left

    def boot_image(self, chosen=None):
        """The build's boot image: the one given, or the installed game's own."""
        roots = [folder.resolve().parent.parent for folder in self.folders] + [ROOT / 'build']
        candidates = [Path(chosen)] if chosen else [root / 'image' / self.key / 'boot.bin' for root in roots] + \
            [ROOT / 'cache' / 'test-images' / self.key / 'boot.bin']
        found = next((path for path in candidates if path.is_file()), None)
        if found is None:
            raise GameError('%s is not there' % chosen if chosen else 'no boot image of %s: name it with --image' % self.key)
        return found
