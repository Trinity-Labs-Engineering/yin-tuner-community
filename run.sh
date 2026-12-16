#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
BIN_PATH="${BIN_PATH:-${ROOT_DIR}/build/bin/houston_tuner_service}"
HOST="${HOST:-127.0.0.1}"
PORT="${PORT:-7714}"
SERVICE_LOG="${SERVICE_LOG:-${ROOT_DIR}/build/houston_tuner_service.log}"

for command in curl jq; do
    command -v "${command}" >/dev/null 2>&1 || { echo "Required command not found: ${command}" >&2; exit 1; }
done

if [[ ! -x "${BIN_PATH}" ]]; then
    echo "Tuner executable not found; building it first..."
    "${ROOT_DIR}/scripts/build.sh"
fi

service_pid=""
cleanup() {
    if [[ -n "${service_pid}" ]] && kill -0 "${service_pid}" 2>/dev/null; then
        kill "${service_pid}" 2>/dev/null || true
        wait "${service_pid}" 2>/dev/null || true
    fi
    printf '\033[?25h\n'
}
trap cleanup EXIT INT TERM

"${BIN_PATH}" --host "${HOST}" --port "${PORT}" "$@" >"${SERVICE_LOG}" 2>&1 &
service_pid=$!
state_url="http://${HOST}:${PORT}/state"

for _ in {1..50}; do
    curl --silent --fail --max-time 0.2 "${state_url}" >/dev/null 2>&1 && break
    kill -0 "${service_pid}" 2>/dev/null || { echo "Tuner failed to start. See ${SERVICE_LOG}." >&2; exit 1; }
    sleep 0.1
done
curl --silent --fail --max-time 0.5 "${state_url}" >/dev/null 2>&1 || {
    echo "Timed out waiting for the tuner API. See ${SERVICE_LOG}." >&2; exit 1;
}

printf '\033[?25l'
echo "Houston tuner running — connect audio to houston_tuner:signal_in in QjackCtl"
echo "Press Ctrl-C to stop."

while true; do
    response="$(curl --silent --fail --max-time 0.8 "${state_url}" 2>/dev/null || true)"
    if [[ -n "${response}" ]]; then
        line="$(jq -r '(.tuner // {}) | if .detected then "\(.note_name)  \(if .cents >= 0 then "+" else "" end)\(.cents | tostring) cents  |  \(.status)" else "--  |  \(.status // "Listening for a stable note")" end' <<<"${response}" 2>/dev/null || true)"
        [[ -n "${line}" ]] && printf '\r\033[2K%s' "${line}"
    fi
    sleep 0.1
done
