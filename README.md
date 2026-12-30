# KKH Native

KKH Native is an independent project I started to make Kim Kardashian: Hollywood 13.6.1 playable offline on Mac and Windows without an emulator. It’s meant to sit alongside KKH Revival.

- Starts in seconds, runs in a window of any size or full screen, with mouse or keyboard
- Every shop pack is free, and everyone has the Gold VIP membership
- Stories and quests that waited for the shut-down servers work again
- No sale pages, and no Facebook or rating pop-ups
- Brings in your save from Android or iPhone

## Install and play on Windows

Use 64-bit Windows 10 version 1803 or later, or 64-bit Windows 11. Allow about 4 GB of free space and an internet connection for the first install.

### One-command installation

First install [Git for Windows](https://git-scm.com/download/win) and [Git LFS](https://git-lfs.com/) if you don't already have them. Then open **Command Prompt** (not PowerShell) and paste this entire line:

```bat
powershell -NoProfile -ExecutionPolicy Bypass -Command "$p=Join-Path $env:USERPROFILE 'kkh-native'; if (-not (Test-Path $p)) { git -c filter.lfs.process= -c filter.lfs.smudge= -c filter.lfs.required=false clone https://github.com/1xflan/kkh-native.git $p; if ($LASTEXITCODE) { exit $LASTEXITCODE } }; & (Join-Path $p 'install.ps1')"
```

It creates a checkout in `%USERPROFILE%\kkh-native`, downloads about 1 GB of game data, installs any required Python and Zig tools, and builds the engine. This takes a few minutes after the download, and the game opens automatically when installation finishes. If the game data download is interrupted after the checkout is created, run the same command again.

If you already cloned the project somewhere else, open its folder in Command Prompt and run:

```bat
powershell -NoProfile -ExecutionPolicy Bypass -File .\install.ps1
```

If the game data is already downloaded, you can also double-click `install.cmd` in File Explorer. Use `install.cmd --no-open` to install without launching the game.

To play again, open **KKH Native** from the desktop or Start menu, or run:

```bat
"%LOCALAPPDATA%\Programs\KKH Native\KKH Native.exe"
```

## Install and play on Mac

Use a Mac with an Apple chip and macOS 12 or newer. Install Git and Git LFS, then run these commands in Terminal:

```sh
git lfs install
git clone https://github.com/1xflan/kkh-native.git
cd kkh-native
git lfs pull --include=game/game.kkh
./install.sh
```

The installer puts **KKH Native** in Applications and opens it. Open **KKH Native** from Applications to play again.

Both installers use the bundled `game/game.kkh`. It includes the soundtrack, restored places, furniture, clothes and available art from 2021 and 2022. The 2021 and 2022 art was recovered by [KKH Revival](https://kkhrevival.github.io/revival/); see [Credits](#credits).

To update on either platform, close the game, run `git pull` in the checkout and run the installer again. Your progress stays.

## Bring your save

Your progress is one file, `default.sav`. Android and iPhone saves both work: nothing in the file is tied to a phone or an
account, and the game converts the iPhone layout itself.

1. Get the file from your phone (see below).
2. Put a copy in `saves/` and run the installer. If the game is already installed, you can instead press **H** in the game, choose
   **Import save**, and put the file in the folder that opens.
3. Start the game. It tells you whether the save is in.

It can be `default.sav` under any name, a folder or `.zip` with it inside, or an Android backup (`.ab`). If there are several saves,
the newest is used. Each one is checked first, so a damaged file never replaces your progress. What you had before goes to
`Backups`; to go back, import the `default.sav` from there.

Diamonds were kept on the server, not in the save, so they don't come along. They are free in the shop.

### From an iPhone or iPad

The game must still be on the device. It doesn't have to start.

- **Cable:** connect it to a Mac and open it in Finder (on Windows: iTunes or Apple Devices). Under **Files** (File Sharing), find the
  game and drag `default.sav` out.
- **If the game isn't listed there:** make a backup to the computer **without** encryption. In the backup's folder, search for the file
  `a02c008897d6df69c9626ef85421dbf4d7bc0baf`. That is `default.sav` under the name iPhone backups give it. Use it as it is.

### From Android

Android keeps the file private, so this depends on the phone:

- **Android 11 or older:** turn on USB debugging, connect the phone, and run the command below with Google's
  [platform tools](https://developer.android.com/tools/releases/platform-tools). On the phone, leave the password empty and confirm. Use
  `backup.ab` as it is.

  ```bash
  adb backup -f backup.ab -noapk com.glu.stardomkim
  ```
- **A rooted phone, or an emulator with root:** copy `/data/data/com.glu.stardomkim/files/default.sav`.
- **Android 12 or newer without root:** Android doesn't let anyone copy this file, and the backup above comes out without it.

## Controls

The mouse does everything a finger did. The whole game also works from the keyboard. Press **H**, or choose **Controls** in the game's
settings, to see all keys and change them.

| Keys | |
|---|---|
| Arrows, Enter, Esc | Move, select, go back |
| 1 to 9 | Pick an answer or a toolbar button |
| Q, E | Look left and right |
| Page Up, Page Down | Scroll |
| W, A, S, D | Move a free pointer |
| F | Full screen |

## Where things are

| | Mac | Windows |
|---|---|---|
| Progress | `~/Library/Application Support/KKHNative` | `%LOCALAPPDATA%\KKHNative` |

The current save is `files/default.sav` in there. Deleting the folder deletes your progress. Removing the app doesn't.
Git ignores saves, settings and local build outputs. The native game bundle uses Git LFS.

## Report a crash

Close the game if it’s still open, then follow the steps for your platform to reproduce the crash with detailed logging.

### Windows

1. Press **Win + R**, paste the following command, and press **Enter**.

   ```text
   "%LOCALAPPDATA%\Programs\KKH Native\KKH Native.exe" --verbose
   ```

2. When the game closes, press **Win + R** again and open `%LOCALAPPDATA%\KKHNative`. Look for `log.txt`.

### Mac

1. Open **Terminal** and run the following command.

   ```sh
   "/Applications/KKH Native.app/Contents/MacOS/KKH Native" --verbose
   ```

   If the installer put the app in your home Applications folder, start the path with `$HOME/Applications` inside the quotes.
2. When the game closes, open **Finder**, press **Command + Shift + G**, and go to `~/Library/Application Support/KKHNative`. Look for `log.txt`.

Send `log.txt` to `0xflan` on Discord with your OS version and what happened just before the game closed. If you already reopened the game once, look in `log-previous.txt` for the crash. If the log is empty or missing, mention whether you saw the game window before it closed. You can remove any personal information from the log before sending it.

## Known gaps

If you run into a bug, reach out to `0xflan` on Discord.

- Some clothing art and four pieces of spa furniture are still missing.
- The conversations that began about 300 stories only ever came from the server and are lost. Short calls written for this project start
  those stories instead.
- iPhone saves were tested with a save rewritten into the iPhone's layout, not yet with one from a real iPhone.
- Macs with an Intel chip aren't supported.
- Accented letters can't be typed.

## For developers

| Folder | |
|---|---|
| `host/` | The program: stands in for Android, shared by Mac and Windows |
| `recomp/` | Translates the game's ARM engine to C, for Windows |
| `tools/` | Builds the game data and holds every change made to the game (`patch_apk.py`) |
| `server/` | The small local server, built into the program |
| `prebuilt/` | The ready-made Mac program and Windows executable |

After changing `host/` or `server/`, run `./package_mac.sh prebuilt` and `./package_windows.sh` on a Mac (need Rust, and MinGW for Windows). `docs/architecture.md` explains how it fits together.

On Windows, after installation, run the native regression tests from the checkout with Python 3.11 or newer:

```bat
python tools/test_windows.py --repeats 8 --soak 300
```

The suite uses isolated saves and covers engine initialization, missing or corrupt game data and DLLs, different window sizes, and a five-minute scripted stress run. Reports and logs are saved under `build/windows-qa/`.

### Windows verification

The 30 December 2026 test run passed all 21 regression cases: nine invalid/missing-file cases, eight engine loads, three window sizes, and a five-minute stress run.

- The character naming dialog now accepts mouse and keyboard input without crashing or prematurely submitting the default name.
- An incorrect boutique tutorial question was repaired to match its existing answer choices. The packaged quest records and archive integrity were checked.
- Story play-testing reached Level 4, including the introductory photo shoot, Hollywood party, networking, rival encounter, manager meeting, five-star PopGlam headshots, and the Career Management quest. The next modeling assignment was unlocked, and a clean restart restored progress.

These are targeted Windows checks, not a play-through of every story or a new Mac test. Gameplay tests used isolated saves, with audio muted.

To check the boutique dialogue in the bundled package without changing it:

```bat
python tools/repair_boutique_package.py --check game/game.kkh
```

## Credits

- **[KKH Revival](https://kkhrevival.github.io/revival/)** recovered art that is missing from the Android versions of the game. 42,423 of those picture
  and scene files (about 235 MB, mostly clothes from 2021 and 2022) are in `game/game.kkh`. Thank you for the work that went into finding them.
- **[notaspider](https://archive.notaspider.dev/details/kim-kardashian-hollywood-offline)** (GooglyBlox Archive) made the iPhone build that supplied the recovered art.
- Our use of that build was limited to the recovered art. We developed the KKH Native desktop code separately.
- The other restored places, furniture and clothes come from the Android version 12.2.1 of the game. The soundtrack is the one in 13.6.1.
- Kim Kardashian: Hollywood and its art and music belong to their original owners.
