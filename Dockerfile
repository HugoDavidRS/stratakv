# syntax=docker/dockerfile:1

FROM ubuntu:25.10 AS build
RUN apt-get update \
 && apt-get install -y --no-install-recommends g++ cmake ninja-build \
 && rm -rf /var/lib/apt/lists/*
WORKDIR /src
COPY . .
RUN cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DSTRATAKV_BUILD_TESTS=OFF \
 && cmake --build build \
 && cmake --install build --prefix /opt/stratakv --strip

FROM ubuntu:25.10
RUN useradd --system --uid 10001 --home-dir /data stratakv \
 && mkdir -p /data && chown stratakv /data
COPY --from=build /opt/stratakv/bin/ /usr/local/bin/
USER stratakv
VOLUME ["/data"]
EXPOSE 6380
ENTRYPOINT ["stratakv-server", "--dir", "/data", "--host", "0.0.0.0"]
