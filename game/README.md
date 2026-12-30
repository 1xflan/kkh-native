# Native game package

`game.kkh` is what the Mac and Windows installers use. It is stored in Git LFS. Install Git LFS, check out this repository, then run:

```bash
git lfs pull --include=game/game.kkh
```

Nothing else from the mobile game is required to install.

Developers can rebuild `game.kkh` from mobile archives using `tools/make_game.py`. See the [main README](../README.md) for clone, install and launch instructions.

To verify the boutique tutorial dialogue in an existing package:

```bash
python tools/repair_boutique_package.py --check game/game.kkh
```

The same tool can repair an older local package without the original mobile archives; it writes a new package and leaves the input unchanged:

```bash
python tools/repair_boutique_package.py game/game.kkh build/fixed.kkh
```
