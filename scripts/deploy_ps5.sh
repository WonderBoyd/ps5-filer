#!/usr/bin/env bash
set -euo pipefail

PS5_HOST="${PS5_HOST:-ps5}"
PS5_PORT="${PS5_PORT:-9021}"
ELF_PATH="${1:-build-ps5/ps5filer.elf}"

if [[ ! -f "${ELF_PATH}" ]]; then
    echo "Error: ELF not found at ${ELF_PATH}" >&2
    exit 1
fi

echo "Deploying ${ELF_PATH} to ${PS5_HOST}:${PS5_PORT}..."
if command -v socat >/dev/null 2>&1; then
    socat -t 100000000 - "TCP:${PS5_HOST}:${PS5_PORT}" < "${ELF_PATH}"
elif command -v nc >/dev/null 2>&1; then
    nc -q 0 "${PS5_HOST}" "${PS5_PORT}" < "${ELF_PATH}"
else
    echo "Error: install socat or netcat (nc) to deploy payloads." >&2
    exit 1
fi
echo "Done."
