set -e

# you can change the values here
_IN=./.dump/libmain.so
_OUT=./.merged/libmain.so
_NAME=proceduralmap
_PKG=dev.thiarley.proceduralmap
_LIB=libmain.so
_ENABLE_SCAN=false
_ENABLE_HOOKS=true
_ENABLE_PATCHES=true

./rm_preload.sh $_NAME $_PKG
./build.sh $_NAME false $_PKG $_LIB \
     $_ENABLE_SCAN \
     $_ENABLE_HOOKS \
     $_ENABLE_PATCHES

_BUILD=./.build/MergeLibs
_TOOLCHAIN=$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake

cmake -B $_BUILD -S MergeLibs \
    -DCMAKE_TOOLCHAIN_FILE=$_TOOLCHAIN \
    -DANDROID_ABI=arm64-v8a \
    -DANDROID_PLATFORM=29

cp $_BUILD/compile_commands.json MergeLibs/
cmake --build $_BUILD

_TOMERGE=./.build/libsonne.so
$_BUILD/merge-libs $_IN $_TOMERGE -o $_OUT
sudo chmod 755 $_OUT

nm -D $_OUT > $_OUT.dump

# TODO: move into app private folder
# and open app
