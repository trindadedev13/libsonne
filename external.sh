# Build's sonne in external mode
# Automatically set's the preload
# and opens the app.

set -e

# you can change the values here
_NAME=proceduralmap
_PKG=dev.thiarley.proceduralmap
_LIB=libmain.so
_ENABLE_SCAN=false
_ENABLE_HOOKS=true
_ENABLE_PATCHES=true

./build.sh $_NAME true $_PKG $_LIB \
    $_ENABLE_SCAN \
    $_ENABLE_HOOKS \
    $_ENABLE_PATCHES

./add_preload.sh $_NAME $_PKG

sudo /system/bin/am force-stop $_PKG
sudo monkey -p $_PKG -c android.intent.category.LAUNCHER 1