#!/bin/sh
set -e
cd "$(dirname "$0")"
CMAKE_EXE="${CMAKE_EXE:-cmake}"
if [ ! -f build/Release/CMakeCache.txt ]; then
    set -- -S . -B build/Release -DCMAKE_BUILD_TYPE=Release
    if [ -n "$QT_DIR" ]; then
        set -- "$@" "-DCMAKE_PREFIX_PATH=$QT_DIR"
    fi
    "$CMAKE_EXE" "$@"
fi
"$CMAKE_EXE" --build build/Release --config Release
