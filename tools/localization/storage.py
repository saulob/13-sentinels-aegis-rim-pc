"""What the tools may put on the disk: small files in their own folders, each announced with its size before it is opened.
The game's archives and packages are only read in place, so a whole one is refused under any name."""
import os
import stat
import sys
from collections import Counter
from pathlib import Path

MOST_FILE, MOST_RUN = 64 << 20, 300 << 20
ARCHIVES = (b'CPK ', b'\x7fCNT')
PART = '.windows.part' if os.name == 'nt' else '.linux.part'
_FLAGS = os.O_WRONLY | os.O_RDWR | os.O_CREAT | os.O_TRUNC | os.O_APPEND
_MOVES = {'os.link': 1, 'os.symlink': 1, 'os.truncate': 0, 'shutil.copyfile': 1, 'shutil.copytree': 1, 'shutil.move': 1}
_LINKS = (0xA0000003, 0xA000000C)  # a junction and a symbolic link of Windows
sync = os.fsync
counts = Counter()  # bytes read from the game and what was used again
_active, _watching = None, False


class StorageError(ValueError):
    pass


def _absolute(path):
    return Path(os.path.abspath(os.fspath(path)))


def is_link(path):
    try:
        held = os.lstat(str(path))
    except OSError:
        return False
    return stat.S_ISLNK(held.st_mode) or getattr(held, 'st_reparse_tag', 0) in _LINKS


class Guard:
    def __init__(self, roots, most_file=MOST_FILE, most_run=MOST_RUN):
        self.roots, self.most_file, self.most_run = [_absolute(root) for root in roots], most_file, most_run
        self.written = self.files = self.largest = self.refused = 0
        self.announced = set()

    def refuse(self, why, path, size, stage):
        self.refused += 1
        raise StorageError('storage: %s: file %s, %s bytes, stage %s, component localization tools' % (why, Path(str(path)).name, size, stage))

    def allow(self, path, size, stage, start=b''):
        """Nothing of the file exists yet when this refuses it."""
        path = _absolute(path)
        root = next((root for root in self.roots if root in path.parents), None)
        if root is None:
            self.refuse('outside of the work folders', path, size, stage)
        inside = path.relative_to(root).parts
        if inside[0] == 'games':
            self.refuse('the cache keeps no copies of games', path, size, stage)
        if size > self.most_file:
            self.refuse('larger than the %d bytes a file may have' % self.most_file, path, size, stage)
        if size > self.most_run - self.written:
            self.refuse('more than the %d bytes a run may write' % self.most_run, path, size, stage)
        if bytes(start[:4]) in ARCHIVES:
            self.refuse('a whole archive of the game', path, size, stage)
        for count in range(1, len(inside) + 1):
            if is_link(root.joinpath(*inside[:count])):
                self.refuse('a link leads out of the work folder', path, size, stage)
        if path.is_file() and os.stat(str(path)).st_nlink > 1:
            self.refuse('another name shares its contents', path, size, stage)

    def wrote(self, size):
        self.written, self.files, self.largest = self.written + size, self.files + 1, max(self.largest, size)


def _watch(event, args):
    """Refuses what write() did not announce, whoever opens it."""
    if _active is None:
        return
    if event == 'open':
        path, mode, flags = args
        if not (isinstance(mode, str) and set(mode) & set('wax+') or isinstance(flags, int) and flags & _FLAGS) or isinstance(path, int):
            return
        path = os.fsdecode(path)
        if path != os.devnull and '__pycache__' not in path and _absolute(path) not in _active.announced:
            _active.refuse('a file nobody announced', path, 'unknown', 'opening it to write')
    elif event in _MOVES:
        _active.refuse('%s is not used here' % event, args[_MOVES[event]], 'unknown', event)


def start(roots, most_file=MOST_FILE, most_run=MOST_RUN):
    """Guards this process until stop(); a worker of a pool calls it for itself."""
    global _active, _watching
    if not _watching:
        sys.addaudithook(lambda event, args: _watch(event, args))  # by name: a test's defect has to be what runs
        _watching = True
    counts.clear()
    _active = Guard(roots, most_file, most_run)
    return _active


def stop():
    global _active
    _active = None


def guarded():
    """The arguments for start() in a worker."""
    return (_active.roots, _active.most_file, _active.most_run) if _active else None


def start_worker(arguments):
    if arguments:
        start(*arguments)


def took(told):
    """What a worker counted and wrote, added to this process."""
    read, written, files, largest = told
    counts.update(read)
    if _active:
        _active.written, _active.files, _active.largest = _active.written + written, _active.files + files, max(_active.largest, largest)
        if _active.written > _active.most_run:
            _active.refuse('more than the %d bytes a run may write' % _active.most_run, 'of the workers', _active.written, 'reading the versions')


def tell():
    """For took(): everything since the last call."""
    told = dict(counts), _active.written if _active else 0, _active.files if _active else 0, _active.largest if _active else 0
    counts.clear()
    if _active:
        _active.written = _active.files = _active.largest = 0
    return told


def write(path, data, durable=False, stage='a report', shared=False):
    """The whole file or, when this is cut short, the one that was there. A durable one is on the drive when this returns.
    False when the other platform's half reads the old one of a `shared` file, which keeps this one from its place."""
    path = Path(path)
    guard = _active or Guard([path.parent])
    guard.allow(path, len(data), stage, data)
    path.parent.mkdir(parents=True, exist_ok=True)
    part = path.with_name(path.name + PART)
    guard.allow(part, len(data), stage)
    if os.path.lexists(str(part)):
        os.unlink(str(part))
    guard.announced.add(_absolute(part))
    try:
        with open(str(part), 'xb') as file:
            file.write(data)
            if durable:
                file.flush()
                sync(file.fileno())
        os.replace(str(part), str(path))
    except BaseException as error:
        try:
            os.unlink(str(part))
        except OSError:
            pass
        if shared and isinstance(error, PermissionError) and path.is_file():
            return False
        raise
    finally:
        guard.announced.discard(_absolute(part))
    guard.wrote(len(data))
    return True


def forget(path, starts):
    """Deletes a file an older version of these tools left; one that is a link, shared or something else stays."""
    path = Path(path)
    try:
        if is_link(path) or not path.is_file() or os.stat(str(path)).st_nlink > 1:
            return False
        with open(str(path), 'rb') as file:
            if file.read(len(starts)) != starts:
                return False
        os.unlink(str(path))
        return True
    except OSError:
        return False
