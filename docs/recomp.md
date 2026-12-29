# recomp: the ARM64 library as C

`recomp/build.py` translates `libstardomkim.so` to C and compiles it to `<out>/<target>/libkkhrecomp.a`, which `host/` links with
(`make -C host win RECOMP=<out>`). The program refuses any library other than the one it was built from (sha256 in `table.c`).

    python3 recomp/build.py --apk build/game.kkh --out DIR --target win -j4
    ... --cc "clang --target=x86_64-w64-windows-gnu -isystem <mingw include>" --ar x86_64-w64-mingw32-ar     # another compiler

## Cost
17,322 functions, 1.69 million instructions, none unknown. C: 70 MB in 197 files. Translation 11-15 s, about 0.9 GB of memory (the peak
of a clang build). Compiling at -j4 on an M5: MinGW GCC 80 s, clang 31 s. Library 26-27 MB, finished program 25 MB.
Plain clang with MinGW headers builds everything and the game runs with it.

## The ready-made program
`make -C host winhost` builds the program without the engine (`prebuilt/windows`). It loads `engine.dll` from its own folder, through
`host/platform/windows/engine_dll.cpp`. `tools/install_windows.py` makes that DLL on the player's computer with `build.py --dll --zig`.
The DLL links without a C library: `runtime/kkh_dll.c` has the dozen functions it needs, and the program hands it the clock. With the usual
runtime zig first compiled some 900 MinGW files, over ten minutes in Wine; now the link takes two seconds. If the engine comes to need another
C function, add it there.

## Patched-in code
Code compiled by the NDK keeps x19-x29 and v8-v15 over a call, and the translator relies on that. Our patches need not: the list helper
at 0x50ac60 returns its result in x19. `oddities()` in `recomp.py` finds such functions (inside another function's unwind range, or
changing kept registers without unwind data) and callers then reload everything. Before this, the game crashed at the first quest reward.
A new patch needs no change here as long as its data stays within KKH_IMAGE_SIZE (.bss end + 4 KB, rounded up to 64 KB).

## Threads
Barriers, atomics, thread-locals and exit with live threads hold up in `tests/litmus.cpp` and `tests/func_test.cpp`.
The engine's libjson is not thread-safe (a memory pool without a lock); the original ARM code fails the same way. The test takes a lock.

## Uninitialised memory
The engine never sets the first texture layer's sampler place (array allocated in `L_BlResourceMgr_LoadMaterial`). macOS gives zeroed
memory, so it is harmless there; `guest_malloc` in `host/src/libc.cpp` does the same on Windows.

## Tested
In Wine on a Mac, not on a real Windows PC: the installer, importing a save, the tutorial, calls, wardrobe, shop lists, travel, stories, inbox and
the Controls screen. A frame takes 5-7 ms of CPU in most scenes, up to 10; the Mac build needs 4.
