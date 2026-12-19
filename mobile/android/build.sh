#!/bin/bash
# Compiles the app into /app/unsigned.apk. Runs inside the toolchain image of the Dockerfile here.
# usage: build.sh <source folder> <yes for the app friends get, no for a test build>
set -euo pipefail
source="$1"
if [ "$2" != yes ]; then
    # A test build may use plain http. It is a separate app, so it never replaces the real one.
    sed -i -e 's/package="app.connectboard"/package="app.connectboard.dev"/' \
        -e 's/android:label="Connect Board"/android:label="Board test"/' \
        -e 's/usesCleartextTraffic="false"/usesCleartextTraffic="true"/' "$source/mobile/android/package/AndroidManifest.xml"
fi
options=()
if [ -n "${CB_VERSION_CODE:-}" ]; then
    options+=("-DCB_VERSION_CODE=$CB_VERSION_CODE")
fi
cmake -S "$source" -B /build -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE=/opt/qt/6.12.1/android_arm64_v8a/lib/cmake/Qt6/qt.toolchain.cmake \
    -DQT_HOST_PATH=/opt/qt/6.12.1/gcc_64 \
    -DCB_ANDROID_OPENSSL=/opt/openssl "${options[@]}"
cmake --build /build --target apk
mkdir -p /app
cp /build/mobile/android-build/build/outputs/apk/release/*-unsigned.apk /app/unsigned.apk
