# Removes the preload

set -e

_PKG=$1
_LIB=/data/local/tmp/libsonne.so
sudo setprop wrap.$_PKG ""