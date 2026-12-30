"""Native Windows smoke/stress tests. Uses only local files and isolated saves.

Run after installing: python tools/test_windows.py --exe "path/to/KKH Native.exe"
Run without game data: python tools/test_windows.py --negative-only
Results, captured stderr, and game logs are kept in build/windows-qa/.
"""
import argparse
import ctypes
from ctypes import wintypes
import json
import os
from pathlib import Path
import random
import shutil
import struct
import subprocess
import time
import zipfile

ROOT = Path(__file__).resolve().parent.parent
LIB = "lib/arm64-v8a/libstardomkim.so"


def dismiss_error_dialogs(pid):
    """Dismiss only standard modal error dialogs belonging to our test process."""
    u = ctypes.windll.user32
    callback = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    u.GetWindowThreadProcessId.argtypes = (wintypes.HWND, ctypes.POINTER(wintypes.DWORD))
    u.GetClassNameW.argtypes = (wintypes.HWND, wintypes.LPWSTR, ctypes.c_int)
    u.PostMessageW.argtypes = (wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM)
    u.EnumWindows.argtypes = (callback, wintypes.LPARAM)
    dialogs = []

    @callback
    def visit(hwnd, _):
        owner = wintypes.DWORD()
        u.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
        if owner.value == pid:
            cls = ctypes.create_unicode_buffer(256)
            u.GetClassNameW(hwnd, cls, len(cls))
            if cls.value == "#32770":
                dialogs.append(hwnd)
                u.PostMessageW(hwnd, 0x0111, 1, 0)  # WM_COMMAND, IDOK
                u.PostMessageW(hwnd, 0x0010, 0, 0)  # WM_CLOSE (fallback)
        return True

    u.EnumWindows(visit, 0)
    return bool(dialogs)


def test(exe, package, work, name, extra, timeout, expected=0, save=None):
    case = work / name
    case.mkdir()
    save = save or case / "save"
    save.mkdir(parents=True, exist_ok=True)
    args = [str(exe), "--package", str(package), "--save", save.as_posix(), "--verbose", "--mute", *extra]
    started = time.monotonic()
    timed_out = False
    saw_dialog = False
    with (case / "stdout.txt").open("wb") as out, (case / "stderr.txt").open("wb") as err:
        with subprocess.Popen(args, cwd=exe.parent, stdout=out, stderr=err) as process:
            while process.poll() is None:
                saw_dialog = dismiss_error_dialogs(process.pid) or saw_dialog
                if time.monotonic() - started > timeout:
                    timed_out = True
                    process.kill()
                    break
                time.sleep(0.15)
            process.wait()
            code = process.returncode
    log = save / "log.txt"
    if log.exists():
        (case / "game-log.txt").write_bytes(log.read_bytes())
    output = (case / "stdout.txt").read_text(errors="replace") + "\n" + (case / "stderr.txt").read_text(errors="replace") + "\n" + (log.read_text(errors="replace") if log.exists() else "")
    crash = "crash: exception" in output or "stopped:" in output
    # A modal error is expected during negative tests, never during positive tests.
    completed = expected != 0 or ("JNI_OnLoad:" in output and ("--load-only" in extra or "closing" in output))
    ok = code == expected and not timed_out and not crash and completed and (expected != 0 or not saw_dialog)
    result = dict(name=name, ok=ok, exit=code, expected=expected, timeout=timed_out,
                  dialog=saw_dialog, crash=crash, seconds=round(time.monotonic() - started, 2))
    print(json.dumps(result), flush=True)
    return result


def negatives(exe, work):
    fixtures = work / "fixtures"
    fixtures.mkdir()
    files = {"missing": fixtures / "missing.kkh", "empty-file": fixtures / "empty-file.kkh",
             "invalid-zip": fixtures / "invalid.kkh", "empty-zip": fixtures / "empty.kkh",
             "missing-engine-entry": fixtures / "no-engine.kkh",
             "lfs-pointer": fixtures / "pointer.kkh", "bad-offset": fixtures / "offset.kkh"}
    files["empty-file"].touch()
    files["invalid-zip"].write_bytes(b"invalid archive")
    files["lfs-pointer"].write_text("version https://git-lfs.github.com/spec/v1\nsize 1000000\n")
    with zipfile.ZipFile(files["empty-zip"], "w"):
        pass
    with zipfile.ZipFile(files["missing-engine-entry"], "w") as z:
        z.writestr("placeholder.txt", "synthetic test fixture")
    # Deliberately invalid ZIP metadata, with no actual game content.
    with zipfile.ZipFile(files["bad-offset"], "w") as z:
        z.writestr(LIB, b"synthetic invalid data")
    payload = bytearray(files["bad-offset"].read_bytes())
    central = payload.index(b"PK\x01\x02")
    struct.pack_into("<I", payload, central + 42, 0xFFFF0000)
    files["bad-offset"].write_bytes(payload)
    return [test(exe, path, work, name, ["--load-only"], 8, expected=1) for name, path in files.items()]


def engine_negatives(exe, package, work):
    """A missing or damaged Windows engine should show an error without crashing."""
    folder = work / "engine-fixtures"
    folder.mkdir()
    host = folder / exe.name
    shutil.copyfile(exe, host)
    results = [test(host, package, work, "missing-dll", ["--load-only"], 15, expected=1)]
    (folder / "engine.dll").write_bytes(b"synthetic invalid DLL")
    results.append(test(host, package, work, "invalid-dll", ["--load-only"], 15, expected=1))
    return results


def positives(exe, package, work, repeats, soak):
    results = []
    for i in range(repeats):
        results.append(test(exe, package, work, f"load-{i + 1}", ["--load-only"], 120))
        if not results[-1]["ok"]:
            return results
    shared = work / "persistent-save"
    for size in ("800x600", "1280x720", "1600x900"):
        results.append(test(exe, package, work, f"launch-{size}", ["--seconds", "25", "--size", size], 150, save=shared))
        if not results[-1]["ok"]:
            return results
    script = work / "stress.txt"
    rng = random.Random(2026)
    lines = []
    for second in range(10, soak - 2, 2):
        if second % 10 == 0:
            lines.append(f"{second} key f")
        elif second % 6 == 0:
            lines.append(f"{second} key {rng.choice(['left', 'right', 'up', 'down', 'enter', 'esc', 'h'])}")
        else:
            lines.append(f"{second} click {rng.uniform(.05, .95):.3f} {rng.uniform(.05, .95):.3f}")
    script.write_text("\n".join(lines) + "\n", encoding="ascii")
    results.append(test(exe, package, work, "stress", ["--script", str(script), "--seconds", str(soak)], soak + 120, save=shared))
    return results


def main():
    p = argparse.ArgumentParser(description=__doc__)
    installed = Path(os.environ.get("LOCALAPPDATA", "")) / "Programs/KKH Native/KKH Native.exe"
    p.add_argument("--exe", type=Path, default=installed if installed.exists() else ROOT / "prebuilt/windows/kkh-native.exe")
    p.add_argument("--package", type=Path)
    p.add_argument("--negative-only", action="store_true")
    p.add_argument("--repeats", type=int, default=5)
    p.add_argument("--soak", type=int, default=300)
    args = p.parse_args()
    if os.name != "nt":
        p.error("requires native Windows")
    if args.repeats < 1 or args.soak < 15:
        p.error("repeats must be positive and soak at least 15 seconds")
    exe = args.exe.resolve()
    if not exe.is_file():
        p.error(f"executable not found: {exe}")
    package = (args.package or exe.parent / "game.kkh").resolve()
    if not package.exists() and args.package is None:
        package = ROOT / "game/game.kkh"
    work = ROOT / "build/windows-qa" / f"{time.strftime('%Y%m%d-%H%M%S')}-{os.getpid()}"
    work.mkdir(parents=True)
    results = negatives(exe, work)
    blocked = None
    if not args.negative_only:
        if not zipfile.is_zipfile(package):
            blocked = f"Missing or incomplete package: {package}"
        elif not (exe.parent / "engine.dll").is_file():
            blocked = "engine.dll is missing next to the executable; install first"
        else:
            results.extend(engine_negatives(exe, package, work))
            results.extend(positives(exe, package, work, args.repeats, args.soak))
    summary = dict(results=results, blocked=blocked, negative_only=args.negative_only)
    (work / "summary.json").write_text(json.dumps(summary, indent=2))
    if blocked:
        print("BLOCKED: " + blocked)
    print(f"Results: {work}")
    return 1 if blocked or not all(r["ok"] for r in results) else 0


if __name__ == "__main__":
    raise SystemExit(main())
