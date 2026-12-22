# Building

The result is one 32-bit DLL named `C4Widescreen.asi`. The game is 32-bit, so a 64-bit build won't load.

Releases are built with MinGW-w64 (GCC, C++17), which has the Direct3D 8 headers. Current Windows SDKs don't, so
Visual Studio also needs the headers of an old DirectX SDK (untested).

## One command

    i686-w64-mingw32-g++ -O2 -s -std=c++17 -shared -static -o C4Widescreen.asi src/main.cpp -lgdi32 -lole32 -luuid

- Debian / Ubuntu / WSL: `sudo apt install g++-mingw-w64-i686` first.
- Windows: use the MINGW32 shell of [MSYS2](https://www.msys2.org) or another i686 MinGW-w64, where the compiler
  may be called just `g++`.

## CMake

    cmake -B build -DCMAKE_TOOLCHAIN_FILE=cmake/mingw32.cmake -DCMAKE_BUILD_TYPE=Release
    cmake --build build

## Files

- `src/main.cpp` - the mod
- `src/art.h` - HUD and map pictures drawn in code
- `src/models.h` - the Model Viewer's list
- `src/bink.h` - film decoder, derived from FFmpeg

Then copy `C4Widescreen.asi` next to `c4.exe`, with `C4Widescreen.ini` and `art`. What happened is in
`C4Widescreen.log`.
