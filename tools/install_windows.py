"""Installs the game on Windows using the game data in game/game.kkh.

The program itself is ready-made (prebuilt/windows). The engine is translated from the bundled game data and compiled with Zig,
which is downloaded for that and removed afterwards."""
import hashlib, os, pathlib, shutil, subprocess, sys, time, zipfile
HERE = pathlib.Path(__file__).resolve().parent; ROOT = HERE.parent; BUILD = ROOT / "build"
NAME = "KKH Native"
ZIG = ("https://ziglang.org/download/0.17.1/zig-x86_64-windows-0.17.1.zip", 100343666, "b03f477a1943673e02aca0f570e8030dffd536ce1f45cbc4d3326ec31159562e")
LOCAL = pathlib.Path(os.environ.get("LOCALAPPDATA") or pathlib.Path.home() / "AppData/Local")
TO = pathlib.Path(os.environ.get("KKH_APPS") or LOCAL / "Programs") / NAME
SAVES = pathlib.Path(os.environ.get("KKH_SAVES") or LOCAL / "KKHNative")
LIB = "lib/arm64-v8a/libstardomkim.so"
GAME = ROOT / "game/game.kkh"

def stop(text): sys.exit("\n" + text)
def sha(path):
    with open(path, "rb") as f: return hashlib.file_digest(f, "sha256").hexdigest()

def fetch(url, size, want, to):
    if to.exists() and to.stat().st_size == size and sha(to) == want: return
    part = to.with_name(to.name + ".part"); print(f"Downloading {url} ({size >> 20} MB)", flush=True)
    if part.exists() and part.stat().st_size >= size: part.unlink()
    # Windows' own curl: it goes on where an interrupted download stopped, and doesn't need certificates that a new Windows hasn't fetched yet
    try: code = subprocess.run(["curl.exe", "-fL", "--retry", "5", "--connect-timeout", "30", "-C", "-", "-o", str(part), url]).returncode
    except OSError: stop("This needs Windows 10 (version 1803) or newer.")
    if code: stop("The download didn't finish. Check the internet connection and run this again; it goes on where it stopped.")
    if sha(part) != want: part.unlink(); stop("The downloaded file isn't the expected one, so it was deleted. Run this again.")
    os.replace(part, to)

def engine(package):
    dll, stamp = BUILD / "engine.dll", BUILD / "engine.dll.made-from"; h = hashlib.sha256(ZIG[2].encode())
    try:
        with zipfile.ZipFile(package) as z:
            z.getinfo("assets/data.blpk")
            z.getinfo("assets/data_load.blpk")
            so = z.read(LIB)
    except (FileNotFoundError, zipfile.BadZipFile, KeyError):
        stop("The bundled game data is missing or unreadable. Run git lfs pull --include=game/game.kkh and try again.")
    h.update(so)
    for p in sorted([*(ROOT / "recomp").glob("*.py"), *(ROOT / "recomp/runtime").iterdir()]): h.update(p.name.encode() + p.read_bytes().replace(b"\r\n", b"\n"))
    if dll.exists() and stamp.exists() and stamp.read_text() == h.hexdigest(): print("The engine is up to date."); return dll
    work, zig = BUILD / "engine", BUILD / "zig"; shutil.rmtree(work, True)
    exe = next(zig.glob("*/zig.exe"), None) if (zig / "ready").exists() else None
    if exe and not (exe.parent / "lib").is_dir(): exe = None                              # a leftover zig.exe without its libraries cannot compile
    need = 200 if exe else 750      # MB; the compiler takes 500 of them
    if shutil.disk_usage(BUILD).free < need << 20: stop(f"Not enough free disk space: building the engine needs about {need} MB.")
    work.mkdir(); (work / "lib.so").write_bytes(so)
    if not exe:
        fetch(*ZIG, BUILD / "zig.zip"); shutil.rmtree(zig, True); print("Unpacking the compiler"); zipfile.ZipFile(BUILD / "zig.zip").extractall(zig)
        exe = next(zig.glob("*/zig.exe")); (zig / "ready").touch(); (BUILD / "zig.zip").unlink()
    print("Building the engine for this computer. This takes a few minutes, and only the first time.", flush=True); t = time.time()
    env = dict(os.environ, ZIG_LOCAL_CACHE_DIR=str(work / "cache"), ZIG_GLOBAL_CACHE_DIR=str(work / "cache"))
    r = subprocess.run([sys.executable, str(ROOT / "recomp/build.py"), "--so", str(work / "lib.so"), "--out", str(work), "--dll", "--zig", str(exe), "-j", str(max(2, min(os.cpu_count() or 4, 16) - 1))], env=env)
    if r.returncode: stop("The engine could not be built. The messages above say why.")
    stamp.unlink(missing_ok=True); os.replace(work / "win/engine.dll", dll); stamp.write_text(h.hexdigest())
    shutil.rmtree(work, True); shutil.rmtree(zig, True); print(f"Done in {time.time() - t:.0f} s"); return dll

def place(src, to):
    """a new file beside the old one first, so that a failure leaves the old one working"""
    new = to.with_name("new-" + to.name)
    new.unlink(missing_ok=True)
    try:
        shutil.copyfile(src, new)
        os.replace(new, to)
    finally:
        new.unlink(missing_ok=True)

def shortcuts(exe):
    script = "$s = New-Object -ComObject WScript.Shell; foreach ($d in 'Desktop', 'Programs') { $l = $s.CreateShortcut((Join-Path ([Environment]::GetFolderPath($d)) ($env:KKH_NAME + '.lnk'))); $l.TargetPath = $env:KKH_EXE; $l.WorkingDirectory = Split-Path $env:KKH_EXE; $l.Save() }"
    try: ok = subprocess.run(["powershell", "-NoProfile", "-NonInteractive", "-Command", script], env=dict(os.environ, KKH_NAME=NAME, KKH_EXE=str(exe))).returncode == 0
    except OSError: ok = False
    if not ok: print("The shortcuts could not be made. Start the game from the folder below.")

def saves():
    """saves/ -> the folder the game looks in when it starts; once, or a later install would undo newer progress"""
    given = [p for p in (ROOT / "saves").iterdir() if p.name not in ("README.md", "done", "desktop.ini", "Thumbs.db")]
    if not given: return
    (SAVES / "Import").mkdir(parents=True, exist_ok=True); done = ROOT / "saves/done"; done.mkdir(exist_ok=True)
    for p in given:
        to = SAVES / "Import" / p.name; shutil.copytree(p, to, dirs_exist_ok=True) if p.is_dir() else shutil.copyfile(p, to)
        old = done / p.name; shutil.rmtree(old) if old.is_dir() else old.unlink(missing_ok=True); os.replace(p, old)
    print("Your save will be brought in when the game starts.")

def main():
    exe = TO / (NAME + ".exe"); ready = ROOT / "prebuilt/windows/kkh-native.exe"
    if not ready.exists(): stop(f"{ready} is missing. Get the project again.")
    if exe.exists():
        try: open(exe, "r+b").close()
        except OSError: stop("The game is running. Close it, then run this again.")
    BUILD.mkdir(exist_ok=True)
    dll = engine(GAME); TO.mkdir(parents=True, exist_ok=True)
    place(GAME, TO / "game.kkh"); place(dll, TO / "engine.dll"); place(ready, exe)
    saves()
    if not os.environ.get("KKH_NO_SHORTCUTS"): shortcuts(exe)
    print(f"\nInstalled: {exe}")
    if not os.environ.get("KKH_NO_OPEN"): os.startfile(exe)

if __name__ == "__main__":
    try: main()
    except KeyboardInterrupt: stop("Stopped.")
    except OSError as e: stop(f"Something went wrong: {e}")
