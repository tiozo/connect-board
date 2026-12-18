FROM debian:trixie-slim AS toolchain
RUN sed -i 's|http://deb.debian.org/debian|http://mirrors.aliyun.com/debian|g' /etc/apt/sources.list.d/debian.sources \
    && apt-get update && apt-get install -y --no-install-recommends ca-certificates \
    && sed -i 's|http://mirrors.aliyun.com/debian|https://mirrors.cloud.tencent.com/debian|g' /etc/apt/sources.list.d/debian.sources \
    && rm -rf /var/lib/apt/lists/* && apt-get update && apt-get install -y --no-install-recommends \
    g++ cmake ninja-build qt6-base-dev qt6-declarative-dev fonts-dejavu-core \
    qml6-module-qtquick qml6-module-qtquick-window qml6-module-qtqml-workerscript \
    qml6-module-qtquick-controls qml6-module-qtquick-templates \
    qml6-module-qtquick-dialogs qml6-module-qtquick-layouts qml6-module-qt-labs-folderlistmodel \
    && rm -rf /var/lib/apt/lists/*
# Its own step, so adding a package does not download Qt again.
RUN apt-get update && apt-get install -y --no-install-recommends libssl-dev && rm -rf /var/lib/apt/lists/*
WORKDIR /src
COPY CMakeLists.txt .
COPY mobile mobile

# The real app, shown through X11 by dev/run.sh.
FROM toolchain AS dev-app
ENV QT_QPA_PLATFORM=xcb QT_QUICK_BACKEND=software LANG=C.UTF-8
RUN cmake -S . -B /build -GNinja -DCB_DEFAULT_SERVER=http://server:8080 && cmake --build /build -j4
CMD ["/build/mobile/connectboard"]

FROM toolchain AS test
ENV QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software LANG=C.UTF-8
COPY tests/mobile/smoke.cpp tests/mobile/board_flow.cpp tests/mobile/fake_api_server.h tests/mobile/
COPY tests/demo/ui_capture.cpp tests/demo/ui_capture.cpp
COPY tests/e2e/two_accounts.cpp tests/e2e/two_accounts.cpp
RUN cmake -S . -B /build -GNinja -DBUILD_TESTING=ON && cmake --build /build -j4
CMD ["ctest", "--test-dir", "/build", "--output-on-failure", "--no-tests=error"]
