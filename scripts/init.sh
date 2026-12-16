#!/usr/bin/env bash

# Set up the Python environment used by tone.py.

set -euo pipefail

ROOT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
VENV_DIR="${VENV_DIR:-${ROOT_DIR}/.venv}"

command -v python3 >/dev/null 2>&1 || {
    echo "python3 is required." >&2
    exit 1
}

if [[ ! -x "${VENV_DIR}/bin/python" ]]; then
    echo "Creating virtual environment in ${VENV_DIR}"
    python3 -m venv "${VENV_DIR}"
fi

PYTHON="${VENV_DIR}/bin/python"
echo "Installing tone.py dependencies"
"${PYTHON}" -m pip install --upgrade pip
"${PYTHON}" -m pip install numpy JACK-Client

if ! "${PYTHON}" -c 'import tkinter' >/dev/null 2>&1; then
    echo "Warning: tkinter is unavailable. Install it with: sudo pacman -S tk" >&2
fi

"${PYTHON}" -c 'import jack, numpy, tkinter; print("Python tone environment is ready.")' \
    || {
        echo "The Python environment was created, but tkinter is still unavailable." >&2
        echo "Install it with: sudo pacman -S tk" >&2
        exit 1
    }

echo "Run the tone generator with: ${VENV_DIR}/bin/python ${ROOT_DIR}/tone.py"
