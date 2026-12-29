"""Take the pictures that only the iOS version still has out of its data pack, as one small pack of our own.

Usage: extract_art.py game.ipa 13.6.1.apk 12.2.1.apk out.blpk

It holds pictures (BLSP) and scenes (BL2D) that neither 13.6.1 nor the 12.2.1 expansion contains, mostly clothes of 2021
and 2022. No program, script or quest file is read from it. merge_content.py then adds them to the game."""
import pathlib, struct, sys, zipfile
sys.path.insert(0, str(pathlib.Path(__file__).parent))
import gift_art
from merge_content import TABLE, entries, expansion

def smaller_window(data):
    """A third of these files ask for 128 MB of memory to unpack a small picture. Ask for what the picture needs."""
    size, = struct.unpack_from("<I", data, 0x2C)
    if not size & 0x80000000: return data
    need = 1 << 17
    while need < size & 0x7FFFFFFF: need <<= 1
    if struct.unpack_from("<I", data, 0x31)[0] <= need: return data
    data = bytearray(data); struct.pack_into("<I", data, 0x31, need)
    return bytes(data)

def main(ipa, apk, old, out):
    z = zipfile.ZipFile(ipa); pack = z.read(next(n for n in z.namelist() if n.endswith(".app/kkh_override.blpk")))
    game = zipfile.ZipFile(apk); have = set()
    for name in ("assets/data.blpk", "assets/data_load.blpk"): have |= {h for h, _, _ in entries(game.read(name))}
    have |= {h for h, _, _ in entries(expansion(zipfile.ZipFile(old)))} | set(gift_art.files())
    files = [(h, smaller_window(pack[o:o + s])) for h, o, s in entries(pack) if h not in have and pack[o:o + 8] in (b"BLFFBLSP", b"BLFFBL2D")]
    at = TABLE + 12 * len(files); table = bytearray()
    for h, data in files:
        table += struct.pack("<III", h, at, len(data)); at += -(-len(data) // 4) * 4
    head = bytearray(pack[:TABLE]); struct.pack_into("<I", head, 0x10, 4 + len(table) + sum(len(d) for _, d in files))
    struct.pack_into("<I", head, 0x2C, len(files))
    with open(out, "wb") as f:
        f.write(head); f.write(table)
        for _, data in files: f.write(data); f.write(bytes(-len(data) % 4))
    print(len(files), "pictures", at >> 20, "MB")

if __name__ == "__main__":
    main(*sys.argv[1:])
