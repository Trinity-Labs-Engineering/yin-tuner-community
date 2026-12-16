#!/usr/bin/env bash
# build.sh — configure and build the Houston tuner service

set -euo pipefail

BUILD_TYPE="${1:-Release}"
HOST_ARCH="$(uname -m)"
BUILD_ROOT="${BUILD_ROOT:-build}"
BUILD_DIR="${BUILD_ROOT}/${HOST_ARCH}"

case "${HOST_ARCH}" in
  aarch64|arm64)
    ARCH_LABEL="aarch64"
    ;;
  x86_64|amd64)
    ARCH_LABEL="x86-64"
    ;;
  *)
    ARCH_LABEL="${HOST_ARCH}"
    ;;
esac

echo "Configuring native ${HOST_ARCH} build in ${BUILD_DIR}"

cmake -S . -B "${BUILD_DIR}" -G Ninja -DCMAKE_BUILD_TYPE="${BUILD_TYPE}"
cmake --build "${BUILD_DIR}"

BIN_PATH="${BUILD_DIR}/bin/houston_tuner_service"

if [[ ! -x "${BIN_PATH}" ]]; then
  echo "Build completed but ${BIN_PATH} was not produced." >&2
  exit 1
fi

BIN_FILE_INFO="$(file "${BIN_PATH}")"
echo "${BIN_FILE_INFO}"

if [[ "${BIN_FILE_INFO}" != *"${ARCH_LABEL}"* ]]; then
  echo "Architecture check failed: expected ${ARCH_LABEL} artifact for host ${HOST_ARCH}." >&2
  exit 1
fi

ln -sfn "${HOST_ARCH}" "${BUILD_ROOT}/current"
mkdir -p "${BUILD_ROOT}/bin"
ln -sfn "../${HOST_ARCH}/bin/houston_tuner_service" "${BUILD_ROOT}/bin/houston_tuner_service"

echo "Built: $(pwd)/${BIN_PATH}"
echo "Stable symlink: $(pwd)/${BUILD_ROOT}/bin/houston_tuner_service"
