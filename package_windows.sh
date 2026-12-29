#!/bin/bash
# Run on a Mac after changing host/ or server/: compiles the ready-made Windows program in prebuilt/windows. Needs
#   rustup target add x86_64-pc-windows-gnu; brew install mingw-w64
set -euo pipefail
cd "$(dirname "$0")"
make -C host -j4 winhost
mkdir -p prebuilt/windows; rm -f prebuilt/windows/kkh-native.exe; cp host/build/win/kkh-host.exe prebuilt/windows/kkh-native.exe
ls -la prebuilt/windows
