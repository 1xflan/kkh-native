#!/usr/bin/env python3
"""Builds the game's data file, game.kkh, from the player's own copies of the game.

Usage: make_game.py out.kkh [file or folder ...]

Looks through the given files and folders (else native/game and Downloads) for
  - the Android version 13.6.1 (needed)
  - the Android version 12.2.1 (optional: the places, furniture and clothes that 13.6.1 used to download)
  - the iPhone version 13.6.1 (optional: pictures of clothes from 2021 and 2022)
What a file is gets decided by what is in it, not by its name. Nothing is changed in the originals."""
import hashlib, os, pathlib, shutil, sys, time, zipfile
HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE)); sys.dont_write_bytecode = True
LIB = "lib/arm64-v8a/libstardomkim.so"
ENGINE = "efd9eb75beeeb78c029f7f6921d412f5e7d4fa9d3e9bf53e34a1c7b2536708ea"      # of 13.6.1: every change to the engine is made for exactly this one
ART = "9d75f7f21fd244241beae0285a7060c8b0f2c1f73462c5aad97f60f54d09c0bf"

def kind(path):
    """game, places, pictures, or why this one can't be used; None if it has nothing to do with the game"""
    try:
        with zipfile.ZipFile(path) as z:
            names = z.namelist()
            if any(n.endswith(".app/kkh_override.blpk") for n in names): return "pictures"
            if any(n.startswith("assets/obbfile.png.") for n in names): return "places"
            if LIB in names: return "game" if hashlib.sha256(z.read(LIB)).hexdigest() == ENGINE else "another version, or one that was changed"
            if any(n.endswith("/libstardomkim.so") for n in names): return "a version without the 64-bit engine"
    except (zipfile.BadZipFile, OSError, EOFError): return "damaged or incomplete" if "kardashian" in path.name.lower() or "kkh" in path.name.lower() else None

def search(places):
    found, odd = {}, []
    for p in places:
        for f in ([p] if p.is_file() else sorted(p.iterdir()) if p.is_dir() else []):
            if f.name == "art-2022.blpk": found.setdefault("art", f)
            if f.suffix.lower() not in (".apk", ".ipa", ".zip"): continue
            k = kind(f)
            if k in ("game", "places", "pictures"): found.setdefault(k, f)
            elif k: odd.append((f, k))
    return found, odd

def main(out, *given):
    out = pathlib.Path(out); places = [pathlib.Path(g).expanduser() for g in given] or [HERE.parent / "game", pathlib.Path.home() / "Downloads"]
    for p in places:
        if given and not p.exists(): sys.exit(f"There is no {p}")
    print("Looking for the game in", " and ".join(str(p) for p in places)); found, odd = search(places)
    for f, why in odd: print(f"  not used: {f.name} ({why})")
    if "game" not in found:
        sys.exit(f"\nThe Android version 13.6.1 of Kim Kardashian: Hollywood wasn't found.\nPut your copy of its APK file in {HERE.parent / 'game'} and run this again.")
    print("  game:    ", found["game"]); print("  places:  ", found.get("places", "not found, so some places, furniture and clothes will be missing"))
    if "places" in found: print("  pictures:", found.get("art", found.get("pictures", "not found, so some clothes of 2021 and 2022 stay hidden")))
    parts = [found["game"], *(found[k] for k in ("places", "art", "pictures") if k in found), *sorted(p for p in HERE.glob("*.py") if p.name != "install_windows.py")]
    want = hashlib.sha256("\n".join(f"{p.name} {p.stat().st_size} {hashlib.sha256(p.read_bytes()).hexdigest() if p.suffix == '.py' else p.stat().st_mtime_ns}" for p in parts).encode()).hexdigest()
    stamp = out.with_name(out.name + ".made-from")
    if out.exists() and stamp.exists() and stamp.read_text() == want: print("The game data is up to date."); return
    out.parent.mkdir(parents=True, exist_ok=True); need = sum(p.stat().st_size for p in parts) + (300 << 20)
    if shutil.disk_usage(out.parent).free < need: sys.exit(f"Not enough free disk space: this step needs about {need / 1e9:.1f} GB.")
    from extract_art import main as extract; from patch_apk import build
    t = time.time(); tmp = out.with_name("new-" + out.name); art = found.get("art"); own = None
    try:
        if "places" in found and "pictures" in found and not art: own = art = out.with_name("art-2022.blpk"); extract(found["pictures"], found["game"], found["places"], art)
        print("Building the game data. This takes about a minute."); build(found["game"], tmp, found.get("places"), art); os.replace(tmp, out); stamp.write_text(want)
    finally:
        for p in (tmp, own):
            if p and p.exists(): p.unlink()
    print(f"Done: {out.stat().st_size >> 20} MB in {time.time() - t:.0f} s")

if __name__ == "__main__":
    if len(sys.argv) < 2: sys.exit(__doc__)
    main(*sys.argv[1:])
