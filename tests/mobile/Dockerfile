# These steps are the same in deploy/, tests/integration/server/ and tests/mobile/, so Docker
# downloads Qt once. Debian's own Qt lacks several security fixes: see README.md.
FROM debian:trixie-slim AS qt
COPY tools/aqt-requirements.txt /tmp/
RUN apt-get update && apt-get install -y --no-install-recommends ca-certificates python3-venv \
    && python3 -m venv /tmp/aqt && /tmp/aqt/bin/pip install -q --require-hashes -r /tmp/aqt-requirements.txt \
    && /tmp/aqt/bin/aqt install-qt linux desktop 6.12.1 linux_gcc_64 -m qthttpserver qtwebsockets -O /opt/qt \
    && rm -rf /var/lib/apt/lists/*

FROM debian:trixie-slim AS toolchain
RUN apt-get update && apt-get install -y --no-install-recommends \
       ca-certificates g++ cmake ninja-build libpq-dev libssl-dev libgl-dev libegl-dev \
       libglib2.0-0t64 libegl1 libgl1 libx11-6 libxkbcommon0 libfreetype6 libfontconfig1 libdbus-1-3 \
       libgssapi-krb5-2 libbrotli1 \
    && rm -rf /var/lib/apt/lists/*
COPY --from=qt /opt/qt /opt/qt
ENV CMAKE_PREFIX_PATH=/opt/qt/6.12.1/gcc_64
# Fonts, and what dev/run.sh app needs to open a window.
RUN apt-get update && apt-get install -y --no-install-recommends fonts-dejavu-core \
       libxcb-cursor0 libxcb-icccm4 libxcb-image0 libxcb-keysyms1 libxcb-randr0 libxcb-render-util0 \
       libxcb-shape0 libxcb-sync1 libxcb-xfixes0 libxcb-xkb1 libxkbcommon-x11-0 \
    && rm -rf /var/lib/apt/lists/*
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
