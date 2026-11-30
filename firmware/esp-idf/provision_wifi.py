"""Uruchamia klienta provisioningu z SDK i czytelnie raportuje błędy sesji."""

import argparse
import asyncio
from getpass import getpass
from ipaddress import IPv4Address
import os
from pathlib import Path
import ssl
import sys


class SessionError(Exception):
    """Oznacza odrzucenie żądania protokołu podczas ustanawiania sesji."""


async def send_mqtt_settings(transport, security, address, ca_path):
    """Przesyła parametry brokera małymi fragmentami w istniejącej sesji Security 2."""
    try:
        certificate = ssl.PEM_cert_to_DER_cert(ca_path.read_text(encoding="ascii"))
    except (OSError, ValueError):
        print("Nie można odczytać certyfikatu CA.", file=sys.stderr)
        return False
    if not 0 < len(certificate) <= 1600:
        print("Nieobsługiwany rozmiar certyfikatu CA.", file=sys.stderr)
        return False

    password = getpass("Hasło MQTT dla lab-client: ")
    if not 0 < len(password) < 64 or not password.isascii() or not password.isprintable():
        print("Hasło MQTT musi zawierać od 1 do 63 znaków drukowalnych ASCII.", file=sys.stderr)
        return False
    payload = (str(address).encode("ascii") + b"\0lab-client\0" +
               password.encode("ascii") + b"\0" + certificate)
    fragments = (b"\x01" + payload[offset:offset + 96] for offset in range(0, len(payload), 96))
    for packet in (b"\x00", *fragments, b"\x02"):
        request = security.encrypt_data(packet).decode("latin-1")
        response = await transport.send_data("custom-data", request)
        if response is None or security.decrypt_data(response.encode("latin-1")) != b"\x00":
            print("Płytka odrzuciła konfigurację MQTT.", file=sys.stderr)
            return False
    print("Płytka przyjęła format konfiguracji MQTT. TLS sprawdzi tożsamość brokera przy połączeniu.")
    return True


def main():
    """Przekazuje konfigurację klientowi ESP-IDF. Hasła pozostają w monitach SDK."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ssid", help="Nazwa Wi-Fi. Jej podanie pomija listę skanowania.")
    parser.add_argument("--mqtt-ip", type=IPv4Address, help="Adres IPv4 brokera MQTT.")
    parser.add_argument("--mqtt-ca", type=Path, help="Publiczny certyfikat CA brokera w PEM.")
    args = parser.parse_args()
    if bool(args.mqtt_ip) != bool(args.mqtt_ca):
        parser.error("Podaj razem --mqtt-ip i --mqtt-ca.")

    idf_path = os.environ.get("IDF_PATH")
    if not idf_path:
        parser.error("Uruchom skrypt w aktywnym terminalu ESP-IDF.")
    sys.path.insert(0, str(Path(idf_path) / "tools" / "esp_prov"))
    from bleak.exc import BleakError, BleakGATTProtocolError
    import esp_prov

    establish_session = esp_prov.establish_session

    async def check_session(transport, security):
        """Rozpoznaje błąd ATT w trakcie negocjacji i przekazuje go do obsługi CLI."""
        try:
            return await establish_session(transport, security)
        except BleakGATTProtocolError as error:
            if error.code == 4:
                raise SessionError from error
            raise

    esp_prov.establish_session = check_session
    sys.argv = [sys.argv[0], "--transport", "ble", "--service_name", "OpenRoom Setup",
                "--sec_ver", "2", "--sec2_username", "openroom"]
    if args.ssid:
        sys.argv.extend(("--ssid", args.ssid))
    if args.mqtt_ip:
        async def configure_mqtt(transport, security, _data):
            """Dodaje ustawienia MQTT przed standardową konfiguracją Wi-Fi z SDK."""
            return await send_mqtt_settings(transport, security, args.mqtt_ip, args.mqtt_ca)

        esp_prov.custom_data = configure_mqtt
        sys.argv.extend(("--custom_data", "mqtt"))

    try:
        asyncio.run(esp_prov.main())
    except SessionError:
        print("Sesja Security 2 odrzucona (ATT 0x04). Sprawdź hasło instalacyjne "
              "i uruchom klienta ponownie w otwartym oknie provisioningu.", file=sys.stderr)
        return 2
    except BleakError:
        print("Błąd komunikacji BLE. Sprawdź w UART, czy okno provisioningu nadal jest otwarte, "
              "i ponów połączenie.", file=sys.stderr)
        return 3
    except RuntimeError:
        print("Klient przerwał provisioning. Sprawdź etap wskazany w komunikatach powyżej "
              "oraz stan okna w UART.", file=sys.stderr)
        return 4
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
