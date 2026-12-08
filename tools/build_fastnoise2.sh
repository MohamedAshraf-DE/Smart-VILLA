#!/bin/bash
# Rebuilds third_party/FastNoise2 (headers + static libs) from source, pinned to v1.1.1.
# FastNoise2 (MIT, Jordan Peck) is not in vcpkg; its CMake build fetches FastSIMD (MIT,
# same author) at a pinned commit. Run from Git Bash: tools/build_fastnoise2.sh [workdir]
# Only include/ is vendored: the C++ node API needs FastSIMD's headers, so the program uses
# the C API (FastNoise/FastNoise_C.h: fnNewFromMetadata, fnGenUniformGrid2D), which does not.
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
WORK=${1:-$ROOT/build/fastnoise2}
CMAKE="/c/Program Files/Microsoft Visual Studio/18/Community/Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe"
rm -rf "$WORK"; mkdir -p "$WORK"
git clone --depth 1 --branch v1.1.1 https://github.com/Auburn/FastNoise2.git "$WORK/src"
"$CMAKE" -S "$WORK/src" -B "$WORK/build" -G "Visual Studio 18 2026" -A x64 -DFASTNOISE2_TOOLS=OFF -DFASTNOISE2_TESTS=OFF \
    -DBUILD_SHARED_LIBS=OFF '-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded$<$<CONFIG:Debug>:Debug>DLL'
"$CMAKE" --build "$WORK/build" --config Release -j 8
"$CMAKE" --build "$WORK/build" --config Debug -j 8
D="$ROOT/third_party/FastNoise2"
mkdir -p "$D/lib/Release" "$D/lib/Debug"
rm -rf "$D/include"; cp -r "$WORK/src/include" "$D/"; cp "$WORK/src/LICENSE" "$D/LICENSE"
cp "$WORK/build/Release/lib/FastNoise.lib" "$D/lib/Release/"; cp "$WORK/build/Debug/lib/FastNoiseD.lib" "$D/lib/Debug/"
echo "FastNoise2 rebuilt into $D"
