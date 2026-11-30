"""Create a private NVS image for ESP-IDF Security 2 without logging credentials."""

import csv
from getpass import getpass
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

"""Co zrobi skrypt? Generuje losowy salt, a z niego i hasła wyliczył verifier SRP.
Zapisuje te dwie wartości w obrazie partycji prov-keys.local.bin.
Płytka użyje ich później, żeby sprawdzić kryptograficzny dowód znajomości hasła.
Jawne hasło zostaje u Ciebie. Obraz partycji traktuj jako prywatny plik.
"""


def main():
    """Request the installation password and use the active SDK to encode its verifier."""
    idf_path = Path(os.environ["IDF_PATH"])
    esp_prov = idf_path / "tools" / "esp_prov"
    sys.path[:0] = [str(esp_prov), str(esp_prov / "security")]
    from srp6a import generate_salt_and_verifier

    output = Path(__file__).resolve().with_name("prov-keys.local.bin")
    if output.exists():
        raise SystemExit("Identity image already exists. Keep it for this device.")

    password = getpass("Installation password for user openroom (at least 20 characters): ")
    if len(password) < 20 or not password.isascii() or not password.isprintable():
        raise SystemExit("Use at least 20 printable ASCII characters.")
    if password != getpass("Repeat the installation password: "):
        raise SystemExit("Passwords differ.")

    salt, verifier = generate_salt_and_verifier("openroom", password, 16)
    if len(salt) != 16 or len(verifier) != 384:
        raise SystemExit("Unexpected SRP material length. Run the command again.")

    generator = idf_path / "components" / "nvs_flash" / "nvs_partition_generator" / "nvs_partition_gen.py"
    with TemporaryDirectory() as temporary:
        source = Path(temporary) / "identity.csv"
        with source.open("w", encoding="utf-8", newline="") as stream:
            writer = csv.writer(stream)
            writer.writerow(("key", "type", "encoding", "value"))
            writer.writerow(("install", "namespace", "", ""))
            writer.writerow(("salt", "data", "hex2bin", salt.hex()))
            writer.writerow(("verifier", "data", "hex2bin", verifier.hex()))
        subprocess.run([sys.executable, str(generator), "generate", str(source),
                        str(output), "0x3000"], check=True)


if __name__ == "__main__":
    main()
