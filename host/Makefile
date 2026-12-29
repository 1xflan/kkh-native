# make            the Mac program build/mac/kkh-native (Apple Silicon)
# make check-win  compile the shared code for Windows x64 (objects only)
SHARED := $(filter-out src/backend_direct.cpp,$(wildcard src/*.cpp))
FLAGS := -std=c++20 -O2 -g -Wall -Wno-misleading-indentation -Wno-unused-function -Isrc -Iplatform -Wno-invalid-offsetof
M := build/mac
W := build/win
MACOBJ := $(patsubst src/%.cpp,$(M)/%.o,$(SHARED) src/backend_direct.cpp) $(M)/platform_mac.o
WINOBJ := $(patsubst src/%.cpp,$(W)/%.o,$(SHARED))
RSMAC := build/rs/aarch64-apple-darwin/release/libkkh_rs.a
# the programs are passed on: no folder names of the computer they were built on
REMAP := --remap-path-prefix=$(HOME)=~ --remap-path-prefix=$(abspath ..)=.
all: $(M)/kkh-native
$(M)/kkh-native: $(MACOBJ) $(RSMAC)
	clang++ -arch arm64 -mmacosx-version-min=12.0 -o $@ $^ -framework Cocoa -framework OpenGL -framework AudioToolbox
$(M)/%.o: src/%.cpp $(wildcard src/*.h platform/*.h)
	@mkdir -p $(M)
	clang++ -arch arm64 -mmacosx-version-min=12.0 $(FLAGS) -fno-strict-aliasing -c $< -o $@
$(M)/platform_mac.o: platform/mac/platform_mac.mm platform/platform.h
	@mkdir -p $(M)
	clang++ -arch arm64 -mmacosx-version-min=12.0 -fobjc-arc $(FLAGS) -c $< -o $@
$(RSMAC): rs/src/lib.rs rs/build.rs $(wildcard ../server/src/*.rs)
	cd rs && RUSTFLAGS="$(REMAP)" MACOSX_DEPLOYMENT_TARGET=12.0 CARGO_TARGET_DIR=../build/rs cargo build --release -j4 --target aarch64-apple-darwin
check-win: $(WINOBJ)
# make win RECOMP=dir  the Windows program build/win/kkh-native.exe; dir holds win/libkkhrecomp.a from ../recomp/build.py
RSWIN := build/rs/x86_64-pc-windows-gnu/release/libkkh_rs.a
WINLIBS := -lopengl32 -lgdi32 -lwinmm -lole32 -lshell32 -lshlwapi -luuid -lmfuuid -lws2_32 -luserenv -lntdll -lbcrypt -ladvapi32
win: $(W)/kkh-native.exe
$(W)/kkh-native.exe: $(WINOBJ) $(W)/platform_windows.o $(W)/kkh.res.o $(RSWIN) $(RECOMP)/win/libkkhrecomp.a
	x86_64-w64-mingw32-g++ -static -mwindows -Wl,--stack,16777216 -o $@ $^ $(WINLIBS)
	x86_64-w64-mingw32-strip $@
# make winhost  the ready-made build/win/kkh-host.exe, without the engine: it loads engine.dll from its own folder
winhost: $(W)/kkh-host.exe
$(W)/kkh-host.exe: $(WINOBJ) $(W)/platform_windows.o $(W)/engine_dll.o $(W)/kkh.res.o $(RSWIN)
	x86_64-w64-mingw32-g++ -static -mwindows -Wl,--stack,16777216 -o $@ $^ $(WINLIBS)
	x86_64-w64-mingw32-strip $@
$(W)/engine_dll.o: platform/windows/engine_dll.cpp ../recomp/runtime/kkh_cpu.h
	@mkdir -p $(W)
	x86_64-w64-mingw32-g++ $(FLAGS) -Wno-cast-function-type -D_WIN32_WINNT=0x0A00 -c $< -o $@
$(W)/platform_windows.o: platform/windows/platform_windows.cpp platform/platform.h
	@mkdir -p $(W)
	x86_64-w64-mingw32-g++ $(FLAGS) -Wno-cast-function-type -D__USE_MINGW_ANSI_STDIO=1 -D_WIN32_WINNT=0x0A00 -c $< -o $@
$(W)/kkh.res.o: ../icon/kkh.rc ../icon/kkh.ico ../icon/kkh.manifest
	x86_64-w64-mingw32-windres -I ../icon $< $@
$(RSWIN): rs/src/lib.rs rs/build.rs $(wildcard ../server/src/*.rs)
	cd rs && RUSTFLAGS="$(REMAP)" CARGO_TARGET_X86_64_PC_WINDOWS_GNU_LINKER=x86_64-w64-mingw32-gcc CARGO_TARGET_DIR=../build/rs cargo build --release -j4 --target x86_64-pc-windows-gnu
$(W)/%.o: src/%.cpp $(wildcard src/*.h platform/*.h)
	@mkdir -p $(W)
	x86_64-w64-mingw32-g++ $(FLAGS) -DKKH_RECOMP -D__USE_MINGW_ANSI_STDIO=1 -D_WIN32_WINNT=0x0A00 -fno-strict-aliasing -c $< -o $@
.PHONY: all check-win win winhost
