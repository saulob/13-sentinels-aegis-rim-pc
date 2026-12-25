"""The game's text tables (fms/*.fms): a 32-byte header, 8 zero bytes per record, the records as NUL-terminated UTF-8 and a
trailer. The same rules as launcher/mods/text_table.cpp."""
import struct

HEADER = 0x20
VERSION = 3
TRAILER = b'FEOC' + bytes(4) + b'\x10' + bytes(7)


class TableError(ValueError):
    pass


def parse(data):
    """The records of a table, as text."""
    if len(data) < HEADER or data[:4] != b'FMSB' or struct.unpack_from('<I', data, 8)[0] != HEADER or \
            struct.unpack_from('<I', data, 0x18)[0] != VERSION:
        raise TableError('not a text table')
    end = struct.unpack_from('<I', data, 4)[0] + HEADER
    count = struct.unpack_from('<I', data, 0x14)[0]
    at = HEADER + 8 * count
    if data[end:] != TRAILER or at > end:
        raise TableError('the text table is cut off or has bytes after its end')
    if any(data[HEADER:at]):
        raise TableError('the text table has fewer records than it says')
    records = []
    for index in range(count):
        stop = data.find(b'\0', at, end)
        if stop < 0:
            raise TableError('the text table has fewer records than it says')
        try:
            records.append(data[at:stop].decode('utf-8'))
        except UnicodeDecodeError as error:
            raise TableError('record %d is not UTF-8' % index) from error
        at = stop + 1
    if end - at >= 16 or any(data[at:end]):
        raise TableError('the text table has more records than it says')
    return records


def build(records):
    body = bytearray(8 * len(records))
    for record in records:
        encoded = record.encode('utf-8')
        if b'\0' in encoded:
            raise TableError('a record cannot hold a NUL character')
        body += encoded + b'\0'
    body += bytes(-len(body) % 16)
    head = bytearray(HEADER)
    struct.pack_into('<4sII', head, 0, b'FMSB', len(body), HEADER)
    struct.pack_into('<II', head, 0x14, len(records), VERSION)
    return bytes(head) + bytes(body) + TRAILER
