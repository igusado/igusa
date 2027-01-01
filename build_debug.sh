#!/bin/sh
set -e
cd "$(dirname "$0")"
CMAKE_EXE="${CMAKE_EXE:-cmake}"
if [ ! -f build/Debug/CMakeCache.txt ]; then
    set -- -S . -B build/Debug -DCMAKE_BUILD_TYPE=Debug
    if [ -n "$QT_DIR" ]; then
        set -- "$@" "-DCMAKE_PREFIX_PATH=$QT_DIR"
    fi
    "$CMAKE_EXE" "$@"
fi
"$CMAKE_EXE" --build build/Debug --config Debug
