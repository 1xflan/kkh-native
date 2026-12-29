# How it fits together

The game's engine is one Android library, `lib/arm64-v8a/libstardomkim.so`. `host/` gives it what Android would: a loader, bionic's libc, JNI and
the Java classes it calls, OpenGL ES, sound, input and files. Its calls to the game's servers go to `server/`, which is linked into the program.

- `host/src/` is the same for Mac and Windows. `host/platform/` has what differs: window, sound output, mp3 decoding and folders.
- On a Mac with an Apple chip the library's code runs as it is (`backend_direct.cpp`). For Windows, `recomp/` translates it to C ahead of time
  (`backend_recomp.cpp`, [recomp.md](recomp.md)). Both sit behind `recomp/runtime/kkh_cpu.h`.
- Guest memory is host memory. Imports resolve by name to host functions of type `void f(Cpu *)`, which read and write the guest's registers.

The installers use `game/game.kkh`, which is stored in Git LFS. It holds the game data and the ARM engine. The Mac installer copies it into the app bundle. The Windows installer installs the package alongside the executable and compiles `engine.dll` from the bundled engine.

The source-processing tools used to prepare native game data are in `tools/`.

| Tool | |
|---|---|
| `patch_apk.py` | Changes to the engine, and runs the tools below |
| `merge_content.py` | Places, furniture and clothes from 12.2.1 |
| `extract_art.py` | Pictures from the iPhone version |
| `quest_repair.py`, `seasons.py` | Stories that waited for the server, and ended events |
| `fix_content.py`, `fix_quests.py` | Shops, clothes, doors and other data |
| `gift_art.py` | Drawings that replace pictures only the server had |
