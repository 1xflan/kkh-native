#!/bin/bash
# build_func.sh <build.py out dir> <direct|mac-arm64|mac-x86_64|win> <output program>
set -e; cd "$(dirname "$0")"; F="-std=c++20 -O2 -w"
case $2 in
direct) clang++ $F -DDIRECT func_test.cpp direct_shim.cpp ../../host/src/backend_direct.cpp -o $3;;
mac-arm64) clang++ $F func_test.cpp $1/$2/libkkhrecomp.a -o $3;;
mac-x86_64) clang++ $F -arch x86_64 func_test.cpp $1/$2/libkkhrecomp.a -o $3;;
win) x86_64-w64-mingw32-g++ $F -D__USE_MINGW_ANSI_STDIO=1 -static func_test.cpp $1/$2/libkkhrecomp.a -Wl,--stack,16777216 -o $3;;
esac
