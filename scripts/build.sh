#!/usr/bin/env bash

# Build the native x86_64 JACK service on Arch/CachyOS.
# The resulting executable is a JACK client and can be launched while
# qjackctl is running to inspect its ports and connections.

set -euo pipefail

BUILD_TYPE="${1:-Release}"
BUILD_ROOT="${BUILD_ROOT:-build}"
BUILD_DIR="${BUILD_DIR:-${BUILD_ROOT}/x86_64}"

if [[ "$(uname -m)" != "x86_64" ]]; then
    echo "This script must be run on an x86_64 host (detected $(uname -m))." >&2
    exit 1
fi

for command in cmake ninja file; do
    if ! command -v "${command}" >/dev/null 2>&1; then
        echo "Required command not found: ${command}" >&2
        exit 1
    fi
done

echo "Configuring native x86_64 ${BUILD_TYPE} build in ${BUILD_DIR}"

cmake \
    -S . \
    -B "${BUILD_DIR}" \
    -G Ninja \
    -DCMAKE_BUILD_TYPE="${BUILD_TYPE}" \
    -DJUCE_ENABLE_MODULE_SOURCE_GROUPS=OFF

cmake --build "${BUILD_DIR}" --parallel "${JOBS:-$(nproc)}"

BIN_PATH="${BUILD_DIR}/bin/houston_tuner_service"
if [[ ! -x "${BIN_PATH}" ]]; then
    echo "Build completed but ${BIN_PATH} was not produced." >&2
    exit 1
fi

BIN_FILE_INFO="$(file "${BIN_PATH}")"
echo "${BIN_FILE_INFO}"
if [[ "${BIN_FILE_INFO}" != *"x86-64"* ]]; then
    echo "Architecture check failed: expected an x86-64 artifact." >&2
    exit 1
fi

ln -sfn x86_64 "${BUILD_ROOT}/current"
mkdir -p "${BUILD_ROOT}/bin"
ln -sfn "../x86_64/bin/houston_tuner_service" "${BUILD_ROOT}/bin/houston_tuner_service"

echo "Built: $(pwd)/${BIN_PATH}"
echo "Stable symlink: $(pwd)/${BUILD_ROOT}/bin/houston_tuner_service"
echo "Run it with qjackctl's JACK server active to inspect the houston_tuner client."
