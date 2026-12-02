"""Przekazuje aktywny dataset z Pi do Home Assistant przez SSH i WebSocket."""

import argparse
import getpass
import json
import re
import subprocess
import sys

from websockets.exceptions import WebSocketException
from websockets.sync.client import connect


class ImportFailure(Exception):
    """Błąd z komunikatem bez danych uwierzytelniających."""


# Czyta odpowiedź CLI bez ujawniania kluczy w terminalu albo historii powłoki.
def read_dataset(pi_host):
    result = subprocess.run(
        [
            "ssh", "-o", "StrictHostKeyChecking=yes", "-o", "ConnectTimeout=5",
            "--", f"developer@{pi_host}", "sudo -n /usr/sbin/ot-ctl dataset active -x",
        ],
        capture_output=True, text=True, timeout=30, check=True,
    )
    lines = result.stdout.splitlines()
    if (len(lines) != 2 or lines[1] != "Done"
            or not re.fullmatch(r"(?:[0-9a-fA-F]{2})+", lines[0])):
        raise ImportFailure("Pi nie zwróciło poprawnego aktywnego datasetu.")
    return lines[0]


# Uwierzytelnia sesję administratora i importuje dataset do magazynu Thread HA.
def import_dataset(url, token, dataset):
    with connect(url, open_timeout=10, proxy=None) as conn:
        greeting = json.loads(conn.recv(timeout=10))
        if greeting.get("type") != "auth_required":
            raise ImportFailure("Brak powitania WebSocket Home Assistant.")
        conn.send(json.dumps({"type": "auth", "access_token": token}))
        if json.loads(conn.recv(timeout=10)).get("type") != "auth_ok":
            raise ImportFailure("Home Assistant odrzucił token.")
        conn.send(json.dumps({
            "id": 1,
            "type": "thread/add_dataset_tlv",
            "source": "OpenRoom OTBR",
            "tlv": dataset,
        }))
        result = json.loads(conn.recv(timeout=10))
        if result.get("id") != 1 or result.get("success") is not True:
            raise ImportFailure("Home Assistant odrzucił import datasetu.")


# Przyjmuje tylko adresy jako argumenty. Token pochodzi z ukrytego monitu.
def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("pi_host", help="Adres IPv4 lub nazwa Pi znana klientowi SSH")
    parser.add_argument("ha_websocket", help="Adres ws:// lub wss:// Home Assistant")
    args = parser.parse_args()
    try:
        dataset = read_dataset(args.pi_host)
        token = getpass.getpass("Token administratora Home Assistant: ")
        import_dataset(args.ha_websocket, token, dataset)
    except ImportFailure as exc:
        print(exc, file=sys.stderr)
        return 1
    except (OSError, ValueError, WebSocketException, subprocess.SubprocessError) as exc:
        print(f"Import przerwany ({type(exc).__name__}).", file=sys.stderr)
        return 1
    print("Home Assistant przyjął dataset. Sprawdź ekran Łączność → Thread.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
