#!/bin/sh
# Called by vapk. Needs ANDROID_NDK_HOME.
set -e

cmake -S . -B .build/arm64-v8a \
    -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI=arm64-v8a \
    -DANDROID_PLATFORM=29 \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
cmake --build .build/arm64-v8a --parallel
