"""Tworzy certyfikaty i konfigurację Mosquitto do lokalnej próby TLS."""

import argparse
from ipaddress import IPv4Address
import os
from pathlib import Path
import subprocess


def prepare_certificates(openssl, output, identity, san):
    """Zapisuje klucze i certyfikaty w nowym prywatnym katalogu użytkownika."""
    subprocess.run(
        [openssl, "req", "-x509", "-newkey", "rsa:2048", "-noenc", "-days", "30",
         "-subj", "/CN=OpenRoom MQTT Lab CA", "-keyout", "ca.key", "-out", "ca.crt"],
        cwd=output, check=True,
    )
    subprocess.run(
        [openssl, "req", "-new", "-newkey", "rsa:2048", "-noenc", "-subj",
         f"/CN={identity}", "-keyout", "broker.key", "-out", "broker.csr"],
        cwd=output, check=True,
    )
    (output / "broker.ext").write_text(
        f"subjectAltName={san}\nextendedKeyUsage=serverAuth\n"
        "basicConstraints=critical,CA:FALSE\n",
        encoding="ascii",
    )
    subprocess.run(
        [openssl, "x509", "-req", "-in", "broker.csr", "-CA", "ca.crt",
         "-CAkey", "ca.key", "-CAcreateserial", "-days", "14",
         "-extfile", "broker.ext", "-out", "broker.crt"],
        cwd=output, check=True,
    )


def main():
    """Przygotowuje tryb lokalny lub uwierzytelniany broker na jednym adresie IPv4."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--openssl", default=r"C:\Program Files\Git\usr\bin\openssl.exe")
    parser.add_argument("--output", type=Path)
    parser.add_argument("--lan-ip", type=IPv4Address, help="Adres IPv4 laptopa w sieci ESP32.")
    args = parser.parse_args()
    directory = "mqtt-tls-lan" if args.lan_ip else "mqtt-tls"
    output = (args.output or Path(os.environ["LOCALAPPDATA"]) / "OpenRoomNode" / directory).resolve()
    if not Path(args.openssl).is_file():
        parser.error("Opcja --openssl musi wskazywać plik openssl.exe.")
    if output.exists():
        parser.error("Katalog docelowy już istnieje. Użyj istniejących plików lub wybierz inny katalog.")
    if args.lan_ip and (args.lan_ip.is_unspecified or args.lan_ip.is_multicast):
        parser.error("Podaj konkretny adres IPv4 interfejsu laptopa.")
    output.mkdir(parents=True)
    identity = str(args.lan_ip) if args.lan_ip else "localhost"
    san = f"IP:{identity}" if args.lan_ip else "DNS:localhost"
    prepare_certificates(str(Path(args.openssl).resolve()), output, identity, san)
    if args.lan_ip:
        (output / "acl").write_text("user lab-client\ntopic readwrite lab/openroom/#\n", encoding="ascii")
        access = (
            f"listener 8883 {identity}\nlistener_allow_anonymous false\n"
            "global_plugin C:/Program Files/mosquitto/mosquitto_password_file.dll\n"
            "plugin_opt_password_file passwords\n"
            "global_plugin C:/Program Files/mosquitto/mosquitto_acl_file.dll\n"
            "plugin_opt_acl_file acl\n"
        )
    else:
        access = "listener 18885 127.0.0.1\nallow_anonymous true\n"
    (output / "mosquitto.conf").write_text(
        access + "certfile broker.crt\nkeyfile broker.key\npersistence false\n",
        encoding="ascii",
    )
    print(f"Pliki TLS: {output}")


if __name__ == "__main__":
    main()
