#!/usr/bin/env bash
set -e

if [[ $# != 2 || ( $1 != flash && $1 != monitor ) ]]; then
    printf 'Usage: %s {flash|monitor} PORT\n' "$0" >&2
    exit 2
fi

operation="$1"
port="$2"
repo_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
build_dir="$repo_dir/firmware/matter/build-c6-thread"
idf_python="${OPENROOM_IDF_PYTHON:-$HOME/.espressif/tools/python/v5.5.6/venv/bin/python}"

# Obie operacje używają tego samego portu i gotowych artefaktów z buildu Matter.
if [[ ! -c "$port" || ! -r "$port" || ! -w "$port" ]]; then
    printf 'Sprawdź port %s i uprawnienia bieżącej sesji do UART.\n' "$port" >&2
    exit 1
fi
if [[ ! -s "$build_dir/flash_args" || ! -s "$build_dir/openroom_matter.elf" ]]; then
    printf 'Brak artefaktów Matter w %s. Wykonaj OpenRoom Matter: Build.\n' "$build_dir" >&2
    exit 1
fi

cd -- "$build_dir"
if [[ $operation == flash ]]; then
    exec "$idf_python" -m esptool --chip esp32c6 --port "$port" -b 460800 write_flash @flash_args
fi
exec "$idf_python" -m esp_idf_monitor --target esp32c6 --port "$port" --baud 115200 openroom_matter.elf
