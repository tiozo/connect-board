FROM debian:trixie-slim
RUN sed -i 's|http://deb.debian.org/debian|http://mirrors.aliyun.com/debian|g' /etc/apt/sources.list.d/debian.sources \
    && apt-get update && apt-get install -y --no-install-recommends ca-certificates \
    && sed -i 's|http://mirrors.aliyun.com/debian|https://mirrors.cloud.tencent.com/debian|g' /etc/apt/sources.list.d/debian.sources \
    && rm -rf /var/lib/apt/lists/* && apt-get update && apt-get install -y --no-install-recommends \
    g++ cmake ninja-build qt6-base-dev qt6-declarative-dev fonts-dejavu-core \
    qml6-module-qtquick qml6-module-qtquick-window qml6-module-qtqml-workerscript \
    qml6-module-qtquick-controls qml6-module-qtquick-templates \
    && rm -rf /var/lib/apt/lists/*
ENV QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software
WORKDIR /src
COPY CMakeLists.txt .
COPY mobile mobile
COPY tests/mobile/smoke.cpp tests/mobile/smoke.cpp
COPY tests/mobile/board_flow.cpp tests/mobile/board_flow.cpp
COPY tests/demo/ui_capture.cpp tests/demo/ui_capture.cpp
RUN cmake -S . -B /build -GNinja -DBUILD_TESTING=ON && cmake --build /build -j2
CMD ["ctest", "--test-dir", "/build", "--output-on-failure", "--no-tests=error"]
