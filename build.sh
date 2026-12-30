#!/bin/bash
# Builds everything: build.sh [target ...]
cd "$(dirname "$0")" || exit 1
export PATH="$(echo "$PWD"/tools/llvm-mingw-*/llvm-mingw-*/bin):$(echo "$PWD"/tools/cmake-*/cmake-*/bin):$PATH"
[ build/Makefile -nt CMakeLists.txt ] || cmake -S . -B build -G "MinGW Makefiles" -DCMAKE_CXX_COMPILER=x86_64-w64-mingw32-clang++ -DCMAKE_BUILD_TYPE=Release || exit 1
T=(); for t in "$@"; do T+=(--target "$t"); done
cmake --build build -j 8 "${T[@]}"
