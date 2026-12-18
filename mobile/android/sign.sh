#!/bin/bash
# Signs the app with the key in /out, creating a test key on first use.
# Android only updates an app when the new version is signed with the same key.
set -euo pipefail
tools="$ANDROID_SDK_ROOT/build-tools/36.0.0"
key=/out/test.keystore
if [ ! -f "$key" ]; then
    keytool -genkeypair -keystore "$key" -storepass connect-board-test -alias test \
        -keyalg EC -groupname secp256r1 -validity 10000 -dname "CN=Connect Board test"
fi
"$tools/zipalign" -f -P 16 4 /app/unsigned.apk /tmp/aligned.apk
"$tools/apksigner" sign --ks "$key" --ks-pass pass:connect-board-test --out /tmp/connect-board.apk /tmp/aligned.apk
"$tools/apksigner" verify /tmp/connect-board.apk
cp /tmp/connect-board.apk /out/connect-board.apk
