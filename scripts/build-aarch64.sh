#!/usr/bin/env bash

set -euo pipefail

BUILD_TYPE="${1:-Release}"
SYSROOT="${PI_SYSROOT:-/opt/pi-sysroot}"
BUILD_DIR="${BUILD_DIR:-build/aarch64}"
TOOLCHAIN_FILE="${TOOLCHAIN_FILE:-cmake/aarch64-toolchain.cmake}"
JACK_LIB_DEFAULT="${SYSROOT}/usr/lib/aarch64-linux-gnu/libjack.so.0"

# CMake caches the absolute source and build paths.  If this checkout was
# moved, an old cache makes CMake fail before it gets a chance to reconfigure.
# Keep the old generated directory around as a recoverable backup, then let
# CMake create a fresh cache for the current checkout.
if [[ -f "${BUILD_DIR}/CMakeCache.txt" ]]; then
    SOURCE_DIR="$(pwd -P)"
    CACHED_SOURCE_DIR="$(sed -n 's|^CMAKE_HOME_DIRECTORY:INTERNAL=||p' "${BUILD_DIR}/CMakeCache.txt")"
    if [[ -n "${CACHED_SOURCE_DIR}" && "${CACHED_SOURCE_DIR}" != "${SOURCE_DIR}" ]]; then
        STALE_BUILD_DIR="${BUILD_DIR}.stale-$(date +%Y%m%d-%H%M%S)"
        while [[ -e "${STALE_BUILD_DIR}" ]]; do
            STALE_BUILD_DIR="${BUILD_DIR}.stale-$(date +%Y%m%d-%H%M%S)-${RANDOM}"
        done
        echo "Archiving stale CMake build directory: ${BUILD_DIR} -> ${STALE_BUILD_DIR}" >&2
        mv -- "${BUILD_DIR}" "${STALE_BUILD_DIR}"
    fi
fi

if [[ ! -d "${SYSROOT}" ]]; then
    echo "Sysroot not found at ${SYSROOT}." >&2
    echo "Run scripts/sync-pi-sysroot.sh first, or set PI_SYSROOT." >&2
    exit 1
fi

CONFIGURE_ARGS=(
    -S .
    -B "${BUILD_DIR}"
    -G Ninja
    -DCMAKE_TOOLCHAIN_FILE="${TOOLCHAIN_FILE}"
    -DCMAKE_BUILD_TYPE="${BUILD_TYPE}"
    -DPI_SYSROOT="${SYSROOT}"
    -DCMAKE_SYSROOT="${SYSROOT}"
    -DJUCE_ENABLE_MODULE_SOURCE_GROUPS=OFF
)

if [[ -e "${JACK_LIB_DEFAULT}" ]]; then
    CONFIGURE_ARGS+=("-DJACK_LIBRARY=${JACK_LIB_DEFAULT}")
fi

cmake "${CONFIGURE_ARGS[@]}"
cmake --build "${BUILD_DIR}" --parallel "${JOBS:-8}"

file "${BUILD_DIR}/bin/houston_tuner_service"
