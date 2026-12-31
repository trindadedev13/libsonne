# Build's the apk: the scanner as an app, that attaches to a running process
# Needs vapk, a JDK, d8, and ANDROID_NDK_HOME and ANDROID_HOME (or ANDROID_SDK)

set -e

git submodule update --init third_party/VulkUI

cd app
if [ ! -f sonne.keystore ]; then
    keytool -genkeypair -keystore sonne.keystore -alias sonne \
        -storepass android -keypass android -dname CN=sonne -keyalg RSA -validity 9999
fi

vapk run .

echo "app/.build/signed.apk"
