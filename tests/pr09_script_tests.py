"""scripts/pkg_extract.py and the length of an encrypted entry, with a stand-in for the cipher: no package, nothing installed.

Usage: python tests/pr09_script_tests.py <repository>
"""
import io
import os
import sys
import types

ENCRYPTED = 0x80000000


def flip(data):
    return bytes(byte ^ 0x5A for byte in data)


class StandInCipher:
    """Refuses a part of a block, as CBC without padding does."""

    def __init__(self, *_):
        pass

    def decryptor(self):
        return self

    def update(self, data):
        if len(data) % 16:
            raise ValueError("not whole blocks")
        return flip(data)

    def finalize(self):
        return b""


def load_script(root):
    names = "cryptography", "cryptography.hazmat", "cryptography.hazmat.primitives", "cryptography.hazmat.primitives.ciphers"
    for name in names:
        sys.modules[name] = types.ModuleType(name)
    ciphers = sys.modules[names[-1]]
    ciphers.Cipher = StandInCipher
    ciphers.algorithms = types.SimpleNamespace(AES=lambda key: key)
    ciphers.modes = types.SimpleNamespace(CBC=lambda iv: iv)
    sys.path.insert(0, os.path.join(root, "scripts"))
    import pkg_extract
    return pkg_extract


def extract(script, contents, encrypted=True, cut=0):
    front = b"\0" * 32
    padded = contents + b"\0" * (-len(contents) % 16)
    stored = flip(padded) if encrypted else contents
    package = script.Pkg.__new__(script.Pkg)
    package.f = io.BytesIO((front + stored)[:len(front) + len(stored) - cut])
    package.entry_ivkey = lambda entry: b"\0" * 32
    return package.decrypt_entry(dict(id=0x403, flags1=ENCRYPTED if encrypted else 0, offset=len(front), size=len(contents)))


def is_refused(script, contents, cut):
    try:
        extract(script, contents, cut=cut)
    except ValueError as error:
        return "0x403" in str(error)
    return False


def main():
    script = load_script(sys.argv[1])
    checks = []
    for size in (0, 1, 5, 15, 16, 17, 32, 160, 511, 512, 513, 532, 544):
        contents = bytes(i * 7 % 251 for i in range(size))
        for encrypted in (True, False):
            checks.append((f"{size} bytes, encrypted: {encrypted}", extract(script, contents, encrypted) == contents))
    for cut in (1, 12, 13, 544):
        checks.append((f"532 bytes without the last {cut} stored ones", is_refused(script, bytes(532), cut)))
    failed = [name for name, passed in checks if not passed]
    for name in failed:
        print("FAIL", name)
    print(f"pull request 9, script: {len(checks)} checks, {len(failed)} failed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
