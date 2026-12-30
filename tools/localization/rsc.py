"""The game's compiled scripts (*.rsc) and the command names of DramaScript/ScriptFormat.rsf. Only read: a translation never
changes a script. docs/LOCALIZATION-FORMATS.md describes both."""
import struct
from collections import namedtuple

HEADER, FUNCTION, NAME = 16, 0xB4, 0x60
COMMAND_ENTRY, COMMAND_NAME = 72, 0x24
TEXT, WHOLE, NUMBER, REAL, FLAGS, BETWEEN = 1, 2, 3, 4, 6, 7  # argument kinds; BETWEEN has the least and the most of a chance wait
SIZES = {WHOLE: 4, NUMBER: 4, REAL: 4, FLAGS: 4, BETWEEN: 8}

Function = namedtuple('Function', 'name start')
Step = namedtuple('Step', 'function opcode line kinds arguments')


class ScriptError(ValueError):
    pass


def commands(data):
    """The name of each command by its number."""
    if len(data) < HEADER or HEADER + struct.unpack_from('<I', data)[0] * COMMAND_ENTRY > len(data):
        raise ScriptError('not a list of commands')
    return [data[at:at + COMMAND_NAME].split(b'\0')[0].decode('ascii', 'replace')
            for at in range(HEADER, HEADER + struct.unpack_from('<I', data)[0] * COMMAND_ENTRY, COMMAND_ENTRY)]


def functions(data):
    if len(data) < HEADER:
        raise ScriptError('not a script')
    count = struct.unpack_from('<I', data)[0]
    if HEADER + count * FUNCTION > len(data):
        raise ScriptError('the script is cut off')
    return [Function(data[at:at + NAME].split(b'\0')[0].decode('shift_jis', 'replace'), struct.unpack_from('<I', data, at + 0xA0)[0])
            for at in range(HEADER, HEADER + count * FUNCTION, FUNCTION)]


def _arguments(data, at, stop):
    kinds, values = [], []
    while at < stop:
        if at + 8 > stop:
            raise ScriptError('an argument is cut off at %#x' % at)
        kind = struct.unpack_from('<I', data, at)[0]
        at += 4
        kinds.append(kind)
        if kind == TEXT:
            end = data.find(b'\0', at, stop)
            if end < 0:
                raise ScriptError('a text without an end at %#x' % at)
            values.append(data[at:end].decode('shift_jis', 'replace'))
            at += (end - at + 4) // 4 * 4
        elif kind not in SIZES:
            raise ScriptError('an argument of the unknown kind %d at %#x' % (kind, at - 4))
        elif at + SIZES[kind] > stop:
            raise ScriptError('an argument is cut off at %#x' % at)
        else:
            held = struct.unpack_from('<2i' if kind == BETWEEN else '<f' if kind == REAL else '<i', data, at)
            values.append(held if kind == BETWEEN else held[0])
            at += SIZES[kind]
    if at != stop:
        raise ScriptError('arguments longer than their command at %#x' % at)
    return kinds, values


def steps(data):
    """Every command of a script, in its order."""
    held = sorted(functions(data), key=lambda function: function.start)
    if not held:
        return
    at, current = held[0].start, 0
    while at < len(data):
        while current + 1 < len(held) and held[current + 1].start <= at:
            current += 1
        if at + 16 > len(data):
            raise ScriptError('a command is cut off at %#x' % at)
        opcode, _, size, line = struct.unpack_from('<4I', data, at)
        if at + 16 + size > len(data):
            raise ScriptError('a command is cut off at %#x' % at)
        try:
            kinds, values = _arguments(data, at + 16, at + 16 + size)
        except ScriptError as error:
            raise ScriptError('command %d at %#x: %s' % (opcode, at, error)) from error
        yield Step(held[current].name, opcode, line, kinds, values)
        at += 16 + size
