set -e

_NAME=$1
_EXTERNAL=$2
_PKG=$3
_LIB=$4
_TOOLCHAIN=$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake
_BUILD=./.build

cmake -B $_BUILD -S . \
    -DCMAKE_TOOLCHAIN_FILE=$_TOOLCHAIN \
    -DANDROID_ABI=arm64-v8a \
    -DANDROID_PLATFORM=29 \
    -D_EXTERNAL=$_EXTERNAL \
    -D_TARGET_NAME=$_NAME \
    -D_PKG_NAME=$_PKG \
    -D_LIB_NAME=$_LIB

sudo cp $_BUILD/compile_commands.json .

cmake --build $_BUILD
