#!/usr/bin/env bash
set -euo pipefail

# Instaluje definicję na zamontowanej, skonfigurowanej karcie Zigbee.
# Ustawienia i baza sparowanych urządzeń pozostają na tej samej partycji.
if [[ $# != 1 ]]; then
    printf 'Użycie: bash %s PUNKT_MONTOWANIA_ROOT\n' "$0" >&2
    exit 2
fi
root="$(realpath -e -- "$1")"
if [[ "$root" == / ]] || ! mountpoint -q -- "$root" ||
   ! sudo test -f "$root/etc/zigbee-router-image" ||
   ! sudo test -f "$root/etc/systemd/system/zigbee2mqtt.service"; then
    printf 'Wskaż zamontowaną partycję root skonfigurowanej karty Zigbee.\n' >&2
    exit 1
fi

tools_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
uid_z2m="$(sudo awk -F: '$1=="zigbee2mqtt" {print $3}' "$root/etc/passwd")"
gid="$(sudo awk -F: '$1=="zigbee2mqtt" {print $3}' "$root/etc/group")"
[[ "$uid_z2m" =~ ^[0-9]+$ && "$gid" =~ ^[0-9]+$ ]]
dir="$root/var/lib/zigbee2mqtt/external_converters"
# Loader Zigbee2MQTT usuwa i odtwarza link node_modules w katalogu konwerterów.
sudo install -d -o "$uid_z2m" -g "$gid" -m 0750 "$dir"
sudo install -o root -g "$gid" -m 0640 "$tools_dir/openroom-zb.mjs" "$dir/openroom-zb.mjs"
dropin="$root/etc/systemd/system/zigbee2mqtt.service.d"
sudo install -d -o root -g root -m 0755 "$dropin"
sudo install -o root -g root -m 0644 "$tools_dir/20-openroom-converter.conf" \
    "$dropin/20-openroom-converter.conf"
sync
printf 'Zapisano konwerter OpenRoom-ZB.\n'
