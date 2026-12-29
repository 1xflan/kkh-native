"""Repair the game's talks: restart the stories that depended on the server (quest_repair.py), and mend
Simon's second talk in "Career Management", which otherwise blocks the story for good.

The conversation exists in several versions, picked by saved values. For one of the game's tutorial
variants only a version that needs a paid VIP membership was ever shipped. This drops that condition."""
import hashlib, lzma, struct
import quest_repair

VIP = 0x1D0F9ABA
CHAT, CONDITIONS, STRINGS = 0xD523AC, 0x305AB0, 0x11FA540  # offsets in the unpacked file

def djb2(name):
    h = 5381
    for c in name:
        h = (h * 33 + c) & 0xFFFFFFFF
    return h

QUESTS = djb2(b"quests.blqt")  # its name in the pack

def filters(props, dictionary):
    return [{"id": lzma.FILTER_LZMA1, "dict_size": dictionary, "lc": props % 9, "lp": props // 9 % 5, "pb": props // 45}]

def fix(blob):
    """Take and return the packed quest file: a 0x2c byte header, size, LZMA settings, LZMA data."""
    blob = bytes(blob)
    size, props, dictionary = struct.unpack_from("<IBI", blob, 0x2C)
    if blob[:8] != b"BLFFBLQT" or not size >> 31:
        raise SystemExit("unexpected quest file")
    size &= 0x7FFFFFFF
    data = bytearray(lzma.LZMADecompressor(lzma.FORMAT_RAW, filters=filters(props, dictionary)).decompress(blob[0x35:], size))
    text, = struct.unpack_from("<I", data, CHAT)
    count, first = struct.unpack_from("<II", data, CHAT + 0x24)
    last = CONDITIONS + 12 * (first + count - 1)
    if not data.startswith(b"These look terrific", STRINGS + text) or count != 6 or \
            struct.unpack_from("<III", data, last) != (VIP, 1, 1):
        raise SystemExit("Simon's conversation is not where it was expected")
    struct.pack_into("<I", data, CHAT + 0x24, count - 1)
    data = quest_repair.Repair(bytes(data)).run().pack()
    packed = lzma.compress(bytes(data), lzma.FORMAT_RAW, filters=filters(props, dictionary))
    out = bytearray(blob[:0x35]) + packed
    # The header holds the unpacked data's size, djb2 hash and MD5.
    h = 5381
    for x in data:
        h = (h * 33 + x) & 0xFFFFFFFF
    struct.pack_into("<I", out, 0x0C, h)
    struct.pack_into("<I", out, 0x2C, len(data) | 0x80000000)
    struct.pack_into("<I", out, 0x10, len(out) - 0x2C)
    out[0x18:0x28] = hashlib.md5(data).digest()
    return bytes(out)
