#!/usr/bin/env python3
"""Apply the boutique dialogue repair to an existing local game.kkh.

Usage: python tools/repair_boutique_package.py game/game.kkh build/fixed.kkh
Check: python tools/repair_boutique_package.py --check game/game.kkh

The source is never modified. Only the affected quest record is changed.
"""
import argparse
import pathlib
import shutil
import struct
import zipfile

from fix_quests import QUESTS, repair_boutique_blob, unpack_quest, fix_boutique_dialogue
from quest_repair import Quests


def copy_exact(src, dst, size):
    while size:
        chunk = src.read(min(size, 8 << 20))
        if not chunk:
            raise ValueError("truncated data pack")
        dst.write(chunk)
        size -= len(chunk)


def read_pack_table(src):
    header = bytearray(src.read(0x30))
    if header[:8] != b"BLFFBLPK":
        raise ValueError("unexpected data pack")
    count, = struct.unpack_from("<I", header, 0x2C)
    table = list(struct.iter_unpack("<III", src.read(12 * count)))
    matches = [(o, n) for key, o, n in table if key == QUESTS]
    if len(matches) != 1:
        raise ValueError("expected exactly one quest file")
    at, size = matches[0]
    end = at + ((size + 3) & ~3)
    if at < 0x30 + 12 * count or any(at < o < end for _, o, _ in table):
        raise ValueError("overlapping data pack entries")
    src.seek(at)
    old = src.read(size)
    if len(old) != size:
        raise ValueError("truncated quest file")
    return header, table, at, end, old


def repair_pack(src, dst):
    header, table, at, end, old = read_pack_table(src)
    size = len(old)
    new = repair_boutique_blob(old)
    delta = ((len(new) + 3) & ~3) - ((size + 3) & ~3)
    length, = struct.unpack_from("<I", header, 0x10)
    struct.pack_into("<I", header, 0x10, length + len(new) - size)
    dst.write(header)
    for key, o, n in table:
        dst.write(struct.pack("<III", key, o + (delta if o >= end else 0),
                              len(new) if key == QUESTS else n))
    start = 0x30 + len(table) * 12
    src.seek(start)
    copy_exact(src, dst, at - start)
    dst.write(new)
    dst.write(bytes(-len(new) % 4))
    src.seek(end)
    shutil.copyfileobj(src, dst, 8 << 20)
    print("Boutique question repaired." if old != new else "Boutique question already correct.")


def check_package(source):
    with zipfile.ZipFile(source) as zi, zi.open("assets/data.blpk") as src:
        _, _, _, _, blob = read_pack_table(src)
        quests = Quests(unpack_quest(blob)[0])
        if fix_boutique_dialogue(quests):
            raise SystemExit("The boutique question still needs repair.")
    print("Boutique dialogue check passed.")


def repair_package(source, target):
    with zipfile.ZipFile(source) as zi, zipfile.ZipFile(target, "x") as zo:
        if "assets/data.blpk" not in zi.namelist():
            raise ValueError("game package has no data pack")
        for info in zi.infolist():
            out = zipfile.ZipInfo(info.filename, info.date_time)
            out.compress_type, out.external_attr = info.compress_type, info.external_attr
            # Preserve the native package's 16-byte data alignment.
            pad = -(zo.fp.tell() + 30 + len(out.filename.encode())) % 16
            if pad:
                pad += 16 if pad < 4 else 0
                out.extra = struct.pack("<HH", 0xD935, pad - 4) + bytes(pad - 4)
            with zi.open(info) as src, zo.open(out, "w") as dst:
                if info.filename == "assets/data.blpk":
                    repair_pack(src, dst)
                else:
                    shutil.copyfileobj(src, dst, 8 << 20)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="verify an existing package without modifying it")
    parser.add_argument("source", type=pathlib.Path)
    parser.add_argument("target", type=pathlib.Path, nargs="?")
    args = parser.parse_args()
    if args.check:
        if args.target:
            parser.error("--check does not take an output file")
        check_package(args.source)
    else:
        if not args.target:
            parser.error("an output file is required")
        repair_package(args.source, args.target)
