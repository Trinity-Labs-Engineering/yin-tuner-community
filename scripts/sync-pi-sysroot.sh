#!/usr/bin/env bash

set -euo pipefail

PI_HOST="${1:-artemis@raspberrypi.local}"
SYSROOT="${PI_SYSROOT:-/opt/pi-sysroot}"
CONTROL_PATH="/tmp/yin-tuner-rsync-%r@%h:%p"
SSH_CMD=(
    ssh
    -o ControlMaster=auto
    -o ControlPersist=10m
    -o ControlPath="${CONTROL_PATH}"
)
RSYNC_RSH="${SSH_CMD[*]}"

echo "Syncing Raspberry Pi sysroot from ${PI_HOST} into ${SYSROOT}"

sudo mkdir -p "${SYSROOT}/etc"

trap 'ssh -O exit -o ControlPath="${CONTROL_PATH}" "${PI_HOST}" >/dev/null 2>&1 || true' EXIT

sudo rsync -e "${RSYNC_RSH}" -avz --rsync-path="sudo rsync" \
    "${PI_HOST}:/usr" "${SYSROOT}/"
sudo rsync -e "${RSYNC_RSH}" -avz --rsync-path="sudo rsync" \
    "${PI_HOST}:/lib" "${SYSROOT}/"
sudo rsync -e "${RSYNC_RSH}" -avz --rsync-path="sudo rsync" \
    "${PI_HOST}:/etc/ld.so.conf.d" "${SYSROOT}/etc/"

echo "Rewriting absolute symlinks inside ${SYSROOT}"
find "${SYSROOT}" -type l | while read -r link; do
    target="$(readlink "${link}")"
    if [[ "${target}" == /* ]]; then
        sudo ln -sfn "${SYSROOT}${target}" "${link}"
    fi
done

echo "Checking for JACK in the sysroot"
find "${SYSROOT}" -name 'libjack*'
