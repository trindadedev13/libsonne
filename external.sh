# Build's sonne in external mode
# Automatically set's the preload
# and opens the app.

set -e

# you can change the values here
_NAME=proceduralmap
_PKG=dev.thiarley.proceduralmap
_LIB=libmain.so

./build.sh $_NAME true $_PKG $_LIB
./add_preload.sh $_NAME $_PKG

sudo /system/bin/am force-stop $_PKG
sudo monkey -p $_PKG -c android.intent.category.LAUNCHER 1