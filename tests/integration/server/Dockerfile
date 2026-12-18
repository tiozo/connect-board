# These steps are the same in deploy/, tests/integration/server/ and tests/mobile/, so Docker
# downloads Qt once. Debian's own Qt lacks several security fixes: see README.md.
FROM debian:trixie-slim AS qt
COPY tools/aqt-requirements.txt /tmp/
RUN apt-get update && apt-get install -y --no-install-recommends ca-certificates python3-venv \
    && python3 -m venv /tmp/aqt && /tmp/aqt/bin/pip install -q --require-hashes -r /tmp/aqt-requirements.txt \
    && /tmp/aqt/bin/aqt install-qt linux desktop 6.12.1 linux_gcc_64 -m qthttpserver qtwebsockets -O /opt/qt \
    && rm -rf /var/lib/apt/lists/*

FROM debian:trixie-slim
RUN apt-get update && apt-get install -y --no-install-recommends \
       ca-certificates g++ cmake ninja-build libpq-dev libssl-dev libgl-dev libegl-dev \
       libglib2.0-0t64 libegl1 libgl1 libx11-6 libxkbcommon0 libfreetype6 libfontconfig1 libdbus-1-3 \
       libgssapi-krb5-2 libbrotli1 \
    && rm -rf /var/lib/apt/lists/*
COPY --from=qt /opt/qt /opt/qt
ENV CMAKE_PREFIX_PATH=/opt/qt/6.12.1/gcc_64
ENV QT_QPA_PLATFORM=offscreen
WORKDIR /src
COPY CMakeLists.txt .
COPY server server
COPY tests/integration/server tests/integration/server
RUN cmake -S . -B /build -GNinja -DBUILD_TESTING=ON -DBUILD_MOBILE=OFF -DBUILD_SERVER=ON \
    && cmake --build /build -j2
CMD ["ctest", "--test-dir", "/build", "--verbose", "--no-tests=error"]
