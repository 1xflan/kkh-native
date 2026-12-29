#!/usr/bin/env python3
"""Translate the library and build the static library host/ links with.

  build.py --apk build/game.kkh | --so libstardomkim.so [--out DIR] [--target win|mac-arm64|mac-x86_64|all] [-j 4] [--trace]
           [--cc "zig cc -target x86_64-windows-gnu" --ar "zig ar"]   another compiler than the target's usual one

Result: DIR/<target>/libkkhrecomp.a, header runtime/kkh_cpu.h. DIR defaults to ../build/recomp-out (generated C ~70 MB,
objects ~40 MB per target); delete DIR/gen and DIR/<target>/obj afterwards if space is short."""
import argparse, os, shlex, subprocess, sys, time, zipfile, hashlib
from concurrent.futures import ThreadPoolExecutor
HERE = os.path.dirname(os.path.abspath(__file__))
CFLAGS = ["-O2", "-std=gnu11", "-w", "-fwrapv", "-fno-strict-aliasing", "-ffp-contract=off", "-fno-math-errno", "-fno-trapping-math", "-fno-asynchronous-unwind-tables"]
TARGETS = {
    # -mno-ms-bitfields etc. are irrelevant here: generated code uses fixed-width types only (LLP64 safe)
    "win": (["x86_64-w64-mingw32-gcc", "-march=x86-64-v2", "-fno-ident"], ["x86_64-w64-mingw32-gcc-ar"]),
    "mac-arm64": (["clang", "-arch", "arm64", "-mmacosx-version-min=12.0"], ["ar"]),
    "mac-x86_64": (["clang", "-arch", "x86_64", "-march=x86-64-v2", "-mmacosx-version-min=12.0"], ["ar"]),
}
def main():
    p = argparse.ArgumentParser(); g = p.add_mutually_exclusive_group(required=True); g.add_argument("--apk"); g.add_argument("--so")
    p.add_argument("--out", default=os.path.join(HERE, "../build/recomp-out")); p.add_argument("--target", default="win"); p.add_argument("-j", type=int, default=4)
    p.add_argument("--trace", action="store_true"); p.add_argument("--dll", action="store_true", help="engine.dll instead of a library, for the ready-made Windows program"); p.add_argument("--zig", help="the zig program, as the compiler"); p.add_argument("--cc"); p.add_argument("--ar"); a = p.parse_args()
    out = os.path.abspath(a.out); gen = os.path.join(out, "gen"); os.makedirs(gen, exist_ok=True)
    data = open(a.so, "rb").read() if a.so else zipfile.ZipFile(a.apk).read("lib/arm64-v8a/libstardomkim.so")
    h = hashlib.sha256(data)
    for n in ("elf.py", "cfg.py", "a64.py", "recomp.py"): h.update(open(os.path.join(HERE, n), "rb").read())
    st = os.path.join(gen, "stamp")
    if not os.path.exists(st) or open(st).read() != h.hexdigest():
        so = os.path.join(gen, "lib.so"); open(so, "wb").write(data); t = time.time()
        sys.path.insert(0, HERE); sys.dont_write_bytecode = True
        subprocess.check_call([sys.executable, "-B", os.path.join(HERE, "recomp.py"), so, gen], stdout=subprocess.DEVNULL if a.zig else None); open(st, "w").write(h.hexdigest())
        print("  translated" if a.zig else f"translated in {time.time() - t:.0f}s", flush=True)
    rt = os.path.join(HERE, "runtime")
    src = [os.path.join(gen, n) for n in sorted(os.listdir(gen)) if n.endswith(".c")] + [os.path.join(rt, n) for n in sorted(os.listdir(rt)) if n.endswith(".c")]
    hdr = max(os.path.getmtime(os.path.join(rt, n)) for n in os.listdir(rt) if n.endswith(".h"))
    for t in (TARGETS if a.target == "all" else [a.target]):
        cc, ar = TARGETS[t]; link = shlex.split(a.cc) if a.cc else cc[:1]
        if a.zig: link = [a.zig, "cc", "-target", "x86_64-windows-gnu"]; cc = link + ["-mcpu=x86_64_v2", "-fno-sanitize=undefined", "-fno-ident"]; ar = [a.zig, "ar"]
        cc = shlex.split(a.cc) + cc[1:] if a.cc else cc; ar = shlex.split(a.ar) if a.ar else ar; od = os.path.join(out, t, "obj-dll" if a.dll else "obj"); os.makedirs(od, exist_ok=True); t0 = time.time()
        def comp(s):
            o = os.path.join(od, os.path.basename(s)[:-2] + ".o")
            if not os.path.exists(o) or os.path.getmtime(o) < max(os.path.getmtime(s), hdr):
                subprocess.check_call(cc + CFLAGS + (["-DKKH_TRACE"] if a.trace else []) + (["-DKKH_DLL"] if a.dll else []) + ["-I", gen, "-I", rt, "-c", s, "-o", o])
            return o
        with ThreadPoolExecutor(a.j) as ex:
            objs = []
            for o in ex.map(comp, src):
                objs.append(o); n = len(objs) * 10 // len(src)
                if a.zig and n > (len(objs) - 1) * 10 // len(src): print(f"  {n * 10}%", flush=True)      # the player's computer: show that it is getting on
        if a.dll:
            lib = os.path.join(out, t, "engine.dll"); subprocess.check_call(link + ["-shared", "-s", "-nostdlib", "-Wl,-e,DllMainCRTStartup", "-o", lib] + objs + ([] if a.zig else ["-lgcc"]))      # runtime/kkh_dll.c stands in for the C library
            if not a.zig: print(f"{t}: {lib} {os.path.getsize(lib) / 1e6:.1f} MB, compiled in {time.time() - t0:.0f}s")
            continue
        lib = os.path.join(out, t, "libkkhrecomp.a")
        if os.path.exists(lib): os.unlink(lib)
        subprocess.check_call(ar + ["rcs", lib] + objs)
        print(f"{t}: {lib} {os.path.getsize(lib) / 1e6:.1f} MB, compiled in {time.time() - t0:.0f}s")
main()
