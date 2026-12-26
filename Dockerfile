# syntax=docker/dockerfile:1

# --- Dependencies: only rebuilt when vcpkg.json changes -----------------------
FROM debian:trixie-slim AS dependencies

RUN apt-get update \
    && apt-get install -y --no-install-recommends \
        build-essential ca-certificates cmake curl git ninja-build pkg-config python3 tar unzip zip \
    && rm -rf /var/lib/apt/lists/*

ENV VCPKG_ROOT=/opt/vcpkg VCPKG_DISABLE_METRICS=1
WORKDIR /src
COPY vcpkg.json ./

# Checks vcpkg out at the baseline of the manifest, so both always match.
RUN baseline="$(sed -n 's/.*"builtin-baseline": *"\([0-9a-f]*\)".*/\1/p' vcpkg.json)" \
    && git init -q "$VCPKG_ROOT" \
    && git -C "$VCPKG_ROOT" fetch -q --depth 1 https://github.com/microsoft/vcpkg.git "$baseline" \
    && git -C "$VCPKG_ROOT" checkout -q FETCH_HEAD \
    && "$VCPKG_ROOT/bootstrap-vcpkg.sh"

RUN "$VCPKG_ROOT/vcpkg" install --x-feature=tests --x-install-root=/opt/vcpkg_installed \
        --clean-buildtrees-after-build --clean-packages-after-build

# --- Build --------------------------------------------------------------------
FROM dependencies AS build

COPY . .
RUN cmake -S . -B /build -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_TOOLCHAIN_FILE="$VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" \
        -DVCPKG_INSTALLED_DIR=/opt/vcpkg_installed \
    && cmake --build /build

# --- Tests: docker build --target test . --------------------------------------
FROM build AS test

RUN ctest --test-dir /build --output-on-failure

# --- Runtime ------------------------------------------------------------------
FROM debian:trixie-slim AS runtime

# curl is for the health check; tzdata makes the TZ variable work.
RUN apt-get update \
    && apt-get install -y --no-install-recommends curl tzdata \
    && rm -rf /var/lib/apt/lists/* \
    && useradd --system --uid 10001 --no-create-home crowapi \
    && install -d -o crowapi -g crowapi /data

COPY --from=build /build/CrowApi/CrowApi /usr/local/bin/CrowApi

ENV CROWAPI_PORT=8080 \
    CROWAPI_BIND=0.0.0.0 \
    CROWAPI_SWAGGER_PORT=8081 \
    CROWAPI_SWAGGER_HOST=0.0.0.0 \
    CROWAPI_OPEN_BROWSER=false \
    CROWAPI_DB_PATH=/data/crowapi.db

USER crowapi
VOLUME /data
EXPOSE 8080 8081

HEALTHCHECK --interval=30s --timeout=3s --start-period=5s \
    CMD curl -fsS "http://127.0.0.1:${CROWAPI_PORT}/health" || exit 1

ENTRYPOINT ["CrowApi"]
