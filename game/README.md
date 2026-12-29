# Native game package

`game.kkh` is what the Mac and Windows installers use. It is stored in Git LFS. Install Git LFS, check out this repository, then run:

```bash
git lfs pull --include=game/game.kkh
```

Nothing else from the mobile game is required to install.

Developers can rebuild `game.kkh` from mobile archives using `tools/make_game.py`. See the [main README](../README.md) for clone, install and launch instructions.
