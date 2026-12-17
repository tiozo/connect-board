FROM debian:trixie-slim
RUN sed -i 's|http://deb.debian.org/debian|http://mirrors.aliyun.com/debian|g' /etc/apt/sources.list.d/debian.sources \
    && apt-get update && apt-get install -y --no-install-recommends \
       ca-certificates g++ cmake ninja-build \
       qt6-base-dev qt6-httpserver-dev libpq-dev libssl-dev \
    && rm -rf /var/lib/apt/lists/*
RUN apt-get update && apt-get install -y --no-install-recommends qt6-websockets-dev \
    && rm -rf /var/lib/apt/lists/*
ENV QT_QPA_PLATFORM=offscreen
WORKDIR /src
COPY CMakeLists.txt .
COPY server server
COPY tests/integration/server tests/integration/server
RUN cmake -S . -B /build -GNinja -DBUILD_TESTING=ON -DBUILD_MOBILE=OFF -DBUILD_SERVER=ON \
    && cmake --build /build -j2
CMD ["ctest", "--test-dir", "/build", "--verbose", "--no-tests=error"]
