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
       "platform-tools" "platforms;android-35" "build-tools;35.0.0" >/dev/null

FROM base AS ndk
RUN curl -fsSLo /tmp/ndk.zip https://dl.google.com/android/repository/android-ndk-r26b-linux.zip \
    && echo "fdf33d9f6c1b3f16e5459d53a82c7d2201edbcc4  /tmp/ndk.zip" | sha1sum -c \
    && mkdir -p /opt/android/ndk && unzip -q /tmp/ndk.zip -d /opt/android/ndk \
    && mv /opt/android/ndk/android-ndk-r26b /opt/android/ndk/26.1.10909125 && rm /tmp/ndk.zip

# The version matches the desktop build.
FROM base AS aqt
RUN python3 -m venv /tmp/aqt && /tmp/aqt/bin/pip install -q aqtinstall==3.3.0

FROM aqt AS qt-host
RUN /tmp/aqt/bin/aqt install-qt linux desktop 6.8.2 linux_gcc_64 -O /opt/qt

FROM aqt AS qt-android
RUN /tmp/aqt/bin/aqt install-qt all_os android 6.8.2 android_arm64_v8a -O /opt/qt

FROM base AS downloads
RUN curl -fsSLo /opt/gradle-8.10-bin.zip https://mirrors.cloud.tencent.com/gradle/gradle-8.10-bin.zip \
    && echo "5b9c5eb3f9fc2c94abaea57d90bd78747ca117ddbbf96c859d3741181a12bf2a  /opt/gradle-8.10-bin.zip" | sha256sum -c
# OpenSSL built for Android, as the Qt documentation recommends.
RUN curl -fsSLo /tmp/openssl.zip https://codeload.github.com/KDAB/android_openssl/zip/b71f1470962019bd89534a2919f5925f93bc5779 \
    && unzip -q /tmp/openssl.zip -d /tmp && mkdir -p /opt/openssl \
    && mv /tmp/android_openssl-*/ssl_3 /opt/openssl/ && rm -r /tmp/openssl.zip /tmp/android_openssl-*

FROM base AS toolchain
COPY --from=sdk /opt/android /opt/android
COPY --from=ndk /opt/android/ndk /opt/android/ndk
COPY --from=qt-host /opt/qt /opt/qt
COPY --from=qt-android /opt/qt /opt/qt
COPY --from=downloads /opt/gradle-8.10-bin.zip /opt/
COPY --from=downloads /opt/openssl /opt/openssl
ENV ANDROID_SDK_ROOT=/opt/android ANDROID_NDK_ROOT=/opt/android/ndk/26.1.10909125 LANG=C.UTF-8

# Gradle comes from the copy above instead of its slow download site.
RUN sed -i 's|^distributionUrl=.*|distributionUrl=file\\:///opt/gradle-8.10-bin.zip|' \
        /opt/qt/6.8.2/android_arm64_v8a/src/3rdparty/gradle/gradle/wrapper/gradle-wrapper.properties

FROM toolchain AS build
COPY CMakeLists.txt /src/
COPY mobile /src/mobile
RUN --mount=type=cache,target=/root/.gradle \
    cmake -S /src -B /build -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_TOOLCHAIN_FILE=/opt/qt/6.8.2/android_arm64_v8a/lib/cmake/Qt6/qt.toolchain.cmake \
        -DQT_HOST_PATH=/opt/qt/6.8.2/gcc_64 \
        -DCB_ANDROID_OPENSSL=/opt/openssl/ssl_3 \
    && cmake --build /build --target apk \
    && mkdir /app \
    && cp /build/mobile/android-build/build/outputs/apk/release/*-unsigned.apk /app/unsigned.apk

FROM toolchain
COPY --from=build /app /app
COPY mobile/android/sign.sh /usr/local/bin/sign
CMD ["bash", "/usr/local/bin/sign"]
