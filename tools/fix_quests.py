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

def fix_boutique_dialogue(quests):
    """Use the matching existing question in the affected tutorial variant.

    The answer records and their effects match the adjacent variants, but the
    displayed question mentions a different pair of dresses. Only the chat's
    string reference changes; choices, conditions and saved record IDs stay put.
    """
    chats, options = quests.t[quest_repair.CHAT], quests.t[quest_repair.OPT]
    a, b = chats[19235], chats[19234]
    def choices(c):
        return [quests.s(options[i][0]) for i in range(c[3], c[3] + c[2])]
    if choices(a) != ["White.", "Animal print."] or choices(a) != choices(b):
        raise ValueError("unexpected boutique choices")
    acts = quests.t[quest_repair.OPT_ACT]
    for i in range(a[2]):
        x, y = options[a[3] + i], options[b[3] + i]
        if acts[x[6]:x[6] + x[5]] != acts[y[6]:y[6] + y[5]]:
            raise ValueError("unexpected boutique choice effects")
    if a[0] == b[0]:
        return 0
    if "black dress" not in quests.s(a[0]) or "gold dress" not in quests.s(a[0]) or "animal print dress" not in quests.s(b[0]):
        raise ValueError("unexpected boutique question")
    a[0] = b[0]
    return 1

def unpack_quest(blob):
    size, props, dictionary = struct.unpack_from("<IBI", blob, 0x2C)
    if blob[:8] != b"BLFFBLQT" or not size >> 31:
        raise SystemExit("unexpected quest file")
    size &= 0x7FFFFFFF
    data = bytearray(lzma.LZMADecompressor(lzma.FORMAT_RAW, filters=filters(props, dictionary)).decompress(blob[0x35:], size))
    return data, props, dictionary

def repack_quest(blob, data, props, dictionary):
    packed = lzma.compress(bytes(data), lzma.FORMAT_RAW, filters=filters(props, dictionary))
    out = bytearray(blob[:0x35]) + packed
    struct.pack_into("<I", out, 0x0C, djb2(data))
    struct.pack_into("<I", out, 0x2C, len(data) | 0x80000000)
    struct.pack_into("<I", out, 0x10, len(out) - 0x2C)
    out[0x18:0x28] = hashlib.md5(data).digest()
    return bytes(out)

def repair_boutique_blob(blob):
    """Repair an already-built package without repeating the other quest changes."""
    data, props, dictionary = unpack_quest(blob)
    quests = quest_repair.Quests(data)
    if not fix_boutique_dialogue(quests):
        return blob
    return repack_quest(blob, quests.pack(), props, dictionary)

def fix(blob):
    """Take and return the packed quest file: a 0x2c byte header, size, LZMA settings, LZMA data."""
    blob = bytes(blob)
    data, props, dictionary = unpack_quest(blob)
    text, = struct.unpack_from("<I", data, CHAT)
    count, first = struct.unpack_from("<II", data, CHAT + 0x24)
    last = CONDITIONS + 12 * (first + count - 1)
    if not data.startswith(b"These look terrific", STRINGS + text) or count != 6 or \
            struct.unpack_from("<III", data, last) != (VIP, 1, 1):
        raise SystemExit("Simon's conversation is not where it was expected")
    struct.pack_into("<I", data, CHAT + 0x24, count - 1)
    quests = quest_repair.Repair(bytes(data)).run()
    fix_boutique_dialogue(quests)
    return repack_quest(blob, quests.pack(), props, dictionary)
