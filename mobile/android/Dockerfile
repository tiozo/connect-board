# Builds the Android app. dev/run.sh apk uses it.
# Building this image accepts the Android SDK license: https://developer.android.com/studio/terms
FROM debian:trixie-slim AS base
RUN apt-get update && apt-get install -y --no-install-recommends ca-certificates \
       cmake curl ninja-build openjdk-21-jdk-headless python3-venv unzip \
       libglib2.0-0t64 libgl1 libegl1 libdbus-1-3 libfontconfig1 libxkbcommon0 \
    && rm -rf /var/lib/apt/lists/*

# The downloads below run side by side.
FROM base AS sdk
RUN curl -fsSLo /tmp/tools.zip https://dl.google.com/android/repository/commandlinetools-linux-11076708_latest.zip \
    && echo "2d2d50857e4eb553af5a6dc3ad507a17adf43d115264b1afc116f95c92e5e258  /tmp/tools.zip" | sha256sum -c \
    && mkdir -p /opt/android/cmdline-tools && unzip -q /tmp/tools.zip -d /opt/android/cmdline-tools \
    && mv /opt/android/cmdline-tools/cmdline-tools /opt/android/cmdline-tools/latest && rm /tmp/tools.zip
RUN yes | /opt/android/cmdline-tools/latest/bin/sdkmanager --sdk_root=/opt/android --licenses >/dev/null \
    && /opt/android/cmdline-tools/latest/bin/sdkmanager --sdk_root=/opt/android --install \
       "platform-tools" "platforms;android-36" "build-tools;36.0.0" >/dev/null

FROM base AS ndk
RUN curl -fsSLo /tmp/ndk.zip https://dl.google.com/android/repository/android-ndk-r30-linux.zip \
    && echo "5107f898313790e449e87eee2183d9a20602dee9  /tmp/ndk.zip" | sha1sum -c \
    && mkdir -p /opt/android/ndk && unzip -q /tmp/ndk.zip -d /opt/android/ndk \
    && mv /opt/android/ndk/android-ndk-r30 /opt/android/ndk/30.0.16248370 && rm /tmp/ndk.zip

# The version matches the desktop build.
FROM base AS aqt
COPY tools/aqt-requirements.txt /tmp/
RUN python3 -m venv /tmp/aqt && /tmp/aqt/bin/pip install -q --require-hashes -r /tmp/aqt-requirements.txt

FROM aqt AS qt-host
RUN /tmp/aqt/bin/aqt install-qt linux desktop 6.12.1 linux_gcc_64 -O /opt/qt

FROM aqt AS qt-android
RUN /tmp/aqt/bin/aqt install-qt all_os android 6.12.1 android_arm64_v8a -O /opt/qt

FROM base AS downloads
RUN curl -fsSLo /opt/gradle-9.5.1-bin.zip https://mirrors.cloud.tencent.com/gradle/gradle-9.5.1-bin.zip \
    && echo "bafc141b619ad6350fd975fc903156dd5c151998cc8b058e8c1044ab5f7b031f  /opt/gradle-9.5.1-bin.zip" | sha256sum -c

# Qt loads these two libraries by name, so they end in _3.so.
FROM ndk AS openssl
RUN apt-get update && apt-get install -y --no-install-recommends make patchelf perl && rm -rf /var/lib/apt/lists/*
RUN curl -fsSLo /tmp/openssl.tar.gz https://github.com/openssl/openssl/releases/download/openssl-3.5.10/openssl-3.5.10.tar.gz \
    && echo "809c73022dfbda5dc7c6c6908cb838d59cbbace61c02f4e6b5cbf0b3c456ca03  /tmp/openssl.tar.gz" | sha256sum -c \
    && mkdir /tmp/openssl && tar -xzf /tmp/openssl.tar.gz -C /tmp/openssl --strip-components=1
RUN cd /tmp/openssl && export ANDROID_NDK_ROOT=/opt/android/ndk/30.0.16248370 \
    && export PATH="$ANDROID_NDK_ROOT/toolchains/llvm/prebuilt/linux-x86_64/bin:$PATH" \
    && ./Configure android-arm64 -D__ANDROID_API__=28 -Wl,-z,max-page-size=16384 shared no-apps no-docs no-tests \
    && make -s -j6 build_libs && mkdir -p /opt/openssl/arm64-v8a \
    && for name in crypto ssl; do \
           llvm-strip --strip-unneeded -o /opt/openssl/arm64-v8a/lib${name}_3.so lib$name.so \
           && patchelf --page-size 16384 --set-soname lib${name}_3.so /opt/openssl/arm64-v8a/lib${name}_3.so || exit 1; \
       done \
    && patchelf --page-size 16384 --replace-needed libcrypto.so libcrypto_3.so /opt/openssl/arm64-v8a/libssl_3.so \
    && cp -r include /opt/openssl/ && llvm-readelf -d /opt/openssl/arm64-v8a/libssl_3.so | grep -E "SONAME|NEEDED"

FROM base AS toolchain
COPY --from=sdk /opt/android /opt/android
COPY --from=ndk /opt/android/ndk /opt/android/ndk
COPY --from=qt-host /opt/qt /opt/qt
COPY --from=qt-android /opt/qt /opt/qt
COPY --from=downloads /opt/gradle-9.5.1-bin.zip /opt/
COPY --from=openssl /opt/openssl /opt/openssl
ENV ANDROID_SDK_ROOT=/opt/android ANDROID_NDK_ROOT=/opt/android/ndk/30.0.16248370 LANG=C.UTF-8

# Gradle comes from the copy above instead of its slow download site.
RUN sed -i 's|^distributionUrl=.*|distributionUrl=file\\:///opt/gradle-9.5.1-bin.zip|' \
        /opt/qt/6.12.1/android_arm64_v8a/src/3rdparty/gradle/gradle/wrapper/gradle-wrapper.properties \
    # The app never shows SVG pictures and ships no debugger, so it leaves those plugins out.
    # Compressed libraries keep the download small.
    && sed -i 's|^\( *\)useLegacyPackaging.*|\1useLegacyPackaging = true\n\1excludes += ["**/*qmltooling*", "**/*qsvg*"]|' \
        /opt/qt/6.12.1/android_arm64_v8a/src/android/templates/build.gradle \
    && grep -q qmltooling /opt/qt/6.12.1/android_arm64_v8a/src/android/templates/build.gradle

FROM toolchain AS build
COPY CMakeLists.txt /src/
COPY mobile /src/mobile
RUN --mount=type=cache,target=/root/.gradle \
    cmake -S /src -B /build -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_TOOLCHAIN_FILE=/opt/qt/6.12.1/android_arm64_v8a/lib/cmake/Qt6/qt.toolchain.cmake \
        -DQT_HOST_PATH=/opt/qt/6.12.1/gcc_64 \
        -DCB_ANDROID_OPENSSL=/opt/openssl \
    && cmake --build /build --target apk \
    && mkdir /app \
    && cp /build/mobile/android-build/build/outputs/apk/release/*-unsigned.apk /app/unsigned.apk

FROM toolchain
COPY --from=build /app /app
COPY mobile/android/sign.sh /usr/local/bin/sign
CMD ["bash", "/usr/local/bin/sign"]
