#!/usr/bin/env bash
set -e

project_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../../firmware/matter" && pwd)"
matter_sdk="${ESP_MATTER_PATH:-$HOME/esp-sdks/esp-matter-v1.6}"
matter_revision=71d5d9b787f71e9c3795bcadd19dd0a506b51b2c
activation="${OPENROOM_IDF_ACTIVATE:-$HOME/.espressif/tools/activate_idf_v5.5.6.sh}"

if [[ "$(git -C "$matter_sdk" rev-parse HEAD)" != "$matter_revision" ]]; then
    printf 'ESP-Matter at %s must be at revision %s.\n' "$matter_sdk" "$matter_revision" >&2
    exit 1
fi

source "$activation"
export ESP_MATTER_PATH="$(cd -- "$matter_sdk" && pwd)"
source "$ESP_MATTER_PATH/export.sh"
cd -- "$project_dir"
exec python "$IDF_PATH/tools/idf.py" -B build-c6-thread -D IDF_TARGET=esp32c6 build
