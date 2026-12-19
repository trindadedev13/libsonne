set -e

_NAME=magicrampage
_PKG=com.asanteegames.magicrampage
_LIB=libmachine.so
_ENABLE_SCAN=false
_ENABLE_HOOKS=true
_ENABLE_PATCHES=true

./external.sh $_NAME $_PKG $_LIB $_ENABLE_SCAN $_ENABLE_HOOKS $_ENABLE_PATCHES