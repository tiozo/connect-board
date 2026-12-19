# These steps are the same in deploy/, tests/integration/server/ and tests/mobile/, so Docker
# downloads Qt once. Debian's own Qt lacks several security fixes: see README.md.
FROM debian:trixie-slim AS qt
COPY tools/aqt-requirements.txt /tmp/
RUN apt-get update && apt-get install -y --no-install-recommends ca-certificates python3-venv \
    && python3 -m venv /tmp/aqt && /tmp/aqt/bin/pip install -q --require-hashes -r /tmp/aqt-requirements.txt \
    && /tmp/aqt/bin/aqt install-qt linux desktop 6.12.1 linux_gcc_64 -m qthttpserver qtwebsockets -O /opt/qt \
    && rm -rf /var/lib/apt/lists/*

# Only the parts of Qt that the server loads.
RUN cd /opt/qt/6.12.1/gcc_64 && mkdir -p /runtime/lib /runtime/plugins/imageformats \
    && cp -a lib/libicudata.so.* lib/libicui18n.so.* lib/libicuuc.so.* /runtime/lib/ \
    && for name in Core Gui Network HttpServer WebSockets Concurrent DBus; do cp -a lib/libQt6$name.so.6* /runtime/lib/; done \
    && cp plugins/imageformats/libqjpeg.so plugins/imageformats/libqgif.so /runtime/plugins/imageformats/

FROM debian:trixie-slim AS build
RUN apt-get update && apt-get install -y --no-install-recommends \
       ca-certificates g++ cmake ninja-build libpq-dev libssl-dev libgl-dev libegl-dev \
       libglib2.0-0t64 libegl1 libgl1 libx11-6 libxkbcommon0 libfreetype6 libfontconfig1 libdbus-1-3 \
       libgssapi-krb5-2 libbrotli1 \
    && rm -rf /var/lib/apt/lists/*
COPY --from=qt /opt/qt /opt/qt
ENV CMAKE_PREFIX_PATH=/opt/qt/6.12.1/gcc_64
WORKDIR /src
COPY CMakeLists.txt .
COPY server server
RUN cmake -S . -B /build -GNinja -DBUILD_MOBILE=OFF -DBUILD_SERVER=ON -DBUILD_TESTING=OFF -DCMAKE_BUILD_TYPE=Release \
    && cmake --build /build -j2

# The shipped image holds only the programs and the libraries they load.
FROM debian:trixie-slim
# The upgrade adds security fixes that are newer than the base image.
RUN apt-get update && apt-get upgrade -y && apt-get install -y --no-install-recommends \
       ca-certificates libpq5 libssl3t64 postgresql-client age \
       libglib2.0-0t64 libegl1 libgl1 libx11-6 libxkbcommon0 libfreetype6 libfontconfig1 libdbus-1-3 \
       libgssapi-krb5-2 libbrotli1 \
    && rm -rf /var/lib/apt/lists/*
COPY --from=qt /runtime /opt/qt/6.12.1/gcc_64
COPY --from=build /build/server/connectboard-server /build/server/connectboard-cleanup /build/server/connectboard-migrate /build/server/connectboard-invite /usr/local/bin/
RUN useradd --system --uid 10001 --home-dir /var/lib/connect-board connectboard \
    && install -d -o connectboard -g connectboard -m 0750 /var/lib/connect-board/media /var/lib/connect-board/backups
COPY server/db /usr/local/share/connect-board/db
COPY deploy/scripts/backup.sh /usr/local/bin/connect-board-backup
COPY deploy/scripts/restore.sh /usr/local/bin/connect-board-restore
COPY deploy/scripts/test-restore.sh /usr/local/bin/connect-board-test-restore
RUN chmod 0755 /usr/local/bin/connect-board-*
ENV LANG=C.UTF-8 \
    CB_MEDIA_ROOT=/var/lib/connect-board/media \
    CB_MIGRATIONS=/usr/local/share/connect-board/db \
    BACKUP_DIR=/var/lib/connect-board/backups
VOLUME /var/lib/connect-board/media
USER 10001
EXPOSE 8080
CMD ["/usr/local/bin/connectboard-server"]
