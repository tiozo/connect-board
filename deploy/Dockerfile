FROM debian:trixie-slim
RUN sed -i 's|http://deb.debian.org/debian|http://mirrors.aliyun.com/debian|g' /etc/apt/sources.list.d/debian.sources \
    && apt-get update && apt-get install -y --no-install-recommends ca-certificates g++ cmake ninja-build qt6-base-dev qt6-httpserver-dev libpq-dev libssl-dev \
    && rm -rf /var/lib/apt/lists/*
RUN apt-get update && apt-get install -y --no-install-recommends qt6-websockets-dev \
    && rm -rf /var/lib/apt/lists/*
RUN apt-get update && apt-get install -y --no-install-recommends postgresql-client openssl \
    && rm -rf /var/lib/apt/lists/*
WORKDIR /src
COPY CMakeLists.txt .
COPY server server
RUN cmake -S . -B /build -GNinja -DBUILD_MOBILE=OFF -DBUILD_SERVER=ON -DBUILD_TESTING=OFF \
    && cmake --build /build -j2
RUN useradd --system --uid 10001 --home-dir /var/lib/connect-board connectboard \
    && install -d -o connectboard -g connectboard -m 0750 /var/lib/connect-board/media \
    && install -m 0755 /build/server/connectboard-server /usr/local/bin/connectboard-server \
    && install -m 0755 /build/server/connectboard-cleanup /usr/local/bin/connectboard-cleanup \
    && install -m 0755 /build/server/connectboard-migrate /usr/local/bin/connectboard-migrate \
    && install -d -m 0755 /usr/local/share/connect-board \
    && install -m 0644 server/db/001_initial.sql /usr/local/share/connect-board/001_initial.sql
COPY deploy/scripts/backup.sh /usr/local/bin/connect-board-backup
COPY deploy/scripts/restore.sh /usr/local/bin/connect-board-restore
RUN chmod 0755 /usr/local/bin/connect-board-backup /usr/local/bin/connect-board-restore
ENV CB_MEDIA_ROOT=/var/lib/connect-board/media
VOLUME /var/lib/connect-board/media
USER 10001
EXPOSE 8080
CMD ["/usr/local/bin/connectboard-server"]
