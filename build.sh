set -e

_NAME=$1
_EXTERNAL=$2
_PKG=$3
_LIB=$4
_ENABLE_SCAN=$5
_ENABLE_HOOKS=$6
_ENABLE_PATCHES=$7
_TOOLCHAIN=$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake
_BUILD=./.build
# library of the overlay: vulkui or imgui
_UI=${SONNE_UI:-vulkui}

if [ "$_UI" = vulkui ]; then
    git submodule update --init third_party/VulkUI
fi

cmake -B $_BUILD -S . \
    -DCMAKE_TOOLCHAIN_FILE=$_TOOLCHAIN \
    -DANDROID_ABI=arm64-v8a \
    -DANDROID_PLATFORM=29 \
    -DSONNE_UI=$_UI \
    -D_EXTERNAL=$_EXTERNAL \
    -D_TARGET_NAME=$_NAME \
    -D_PKG_NAME=$_PKG \
    -D_LIB_NAME=$_LIB \
    -D_ENABLE_SCAN=$_ENABLE_SCAN \
    -D_ENABLE_HOOKS=$_ENABLE_HOOKS \
    -D_ENABLE_PATCHES=$_ENABLE_PATCHES \

sudo cp $_BUILD/compile_commands.json .

cmake --build $_BUILD
