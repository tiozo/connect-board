#!/bin/bash
# Signs the app with a key in /out. Android only updates an app when the new version is signed with
# the same key, so losing the release key means friends must reinstall and lose their accounts.
set -euo pipefail
kind="${1:-test}"
tools="$ANDROID_SDK_ROOT/build-tools/36.0.0"
key="/out/$kind.keystore"
password="/out/$kind.password"
app=/out/connect-board.apk
if [ "$kind" = test ]; then
    app=/out/connect-board-test.apk
    if [ ! -f "$key" ]; then
        echo connect-board-test > "$password"
        keytool -genkeypair -keystore "$key" -storepass:file "$password" -alias test \
            -keyalg EC -groupname secp256r1 -validity 10000 -dname "CN=Connect Board test"
    fi
elif [ ! -f "$key" ] || [ ! -f "$password" ]; then
    echo "dev/.android/$kind.keystore or $kind.password is missing. Restore both from your copy." >&2
    exit 1
fi
"$tools/zipalign" -f -P 16 4 /app/unsigned.apk /tmp/aligned.apk
"$tools/apksigner" sign --ks "$key" --ks-pass "file:$password" --out /tmp/signed.apk /tmp/aligned.apk
"$tools/apksigner" verify /tmp/signed.apk
cp /tmp/signed.apk "$app"
