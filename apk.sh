# Build's the app
# Needs vapk, a JDK, d8, and ANDROID_NDK_HOME and ANDROID_HOME (or ANDROID_SDK)

set -e

git submodule update --init third_party/VulkUI

# where it was before; with another key Android would not update the app
if [ -f app/sonne.keystore ] && [ ! -f sonne.keystore ]; then
    mv app/sonne.keystore .
fi
if [ ! -f sonne.keystore ]; then
    keytool -genkeypair -keystore sonne.keystore -alias sonne \
        -storepass android -keypass android -dname CN=sonne -keyalg RSA -validity 9999
fi

vapk run .

echo ".build/signed.apk"
