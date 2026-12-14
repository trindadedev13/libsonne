set -e

_NAME=$1
_PKG=$2

_LOGFILE=/data/local/tmp/$_NAME.log
sudo touch $_LOGFILE
sudo chmod 666 "$_LOGFILE"
sudo chcon u:object_r:apk_data_file:s0 $_LOGFILE

_LIB=/data/local/tmp/libsonne.so
sudo mv .build/libsonne.so "$_LIB"
sudo chmod 755 "$_LIB"
sudo chcon u:object_r:apk_data_file:s0 $_LIB
sudo setprop wrap.$_PKG "LD_PRELOAD=$_LIB"