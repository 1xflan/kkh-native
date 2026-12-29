"""Add the art that 13.6.1 used to download, taken from the 12.2.1 APK's expansion data.

Only data files are read. Files 13.6.1 already has are kept, and scripts are never copied."""
import re, struct, zipfile

TABLE = 0x30  # pack layout: "BLFFBLPK" header, entry count at 0x2c, then (name hash, offset, size) entries

def entries(pack):
    if bytes(pack[:8]) != b"BLFFBLPK":
        raise SystemExit("not a game data pack")
    count, = struct.unpack_from("<I", pack, 0x2C)
    return list(struct.iter_unpack("<III", pack[TABLE:TABLE + 12 * count]))

def merge(base, extra=None, also_have=(), fixes={}, new={}):
    """Return base plus every non-script file of extra that neither base nor also_have contains.

    fixes maps a file's name hash to a function that returns its repaired contents.
    new maps name hashes to finished files that are only added where nothing has that name."""
    kept = entries(base)
    have = {h for h, _, _ in kept} | {h for pack in also_have for h, _, _ in entries(pack)}
    added = [(h, o, s) for h, o, s in (entries(extra) if extra else [])
             if h not in have and bytes(extra[o:o + 8]) not in (b"BLFFSTCB", b"BLFFSTCD")]
    missing = set(fixes) - {h for h, _, _ in kept}
    if missing:
        raise SystemExit("a file that needs repair is not in the pack")
    files = [(h, fixes.get(h, lambda d: d)(memoryview(base)[o:o + s])) for h, o, s in kept] + \
            [(h, memoryview(extra)[o:o + s]) for h, o, s in added]
    have |= {h for h, _, _ in added}
    files += [(h, data) for h, data in new.items() if h not in have]
    table, at = bytearray(), TABLE + 12 * len(files)
    for h, data in files:
        table += struct.pack("<III", h, at, len(data))
        at += -(-len(data) // 4) * 4
    if at >= 1 << 31:
        raise SystemExit("the merged pack is too large for the game")
    out = bytearray(base[:TABLE]) + table
    struct.pack_into("<I", out, 0x10, 4 + len(table) + sum(len(d) for _, d in files))
    struct.pack_into("<I", out, 0x2C, len(files))
    for _, data in files:
        out += data
        out += bytes(-len(data) % 4)
    return out, len(added)

def expansion(old_apk):
    """The expansion pack, which this APK carries as numbered pieces."""
    names = sorted(n for n in old_apk.namelist() if re.fullmatch(r"assets/obbfile\.png\.\d+", n))
    return b"".join(old_apk.read(n) for n in names)
