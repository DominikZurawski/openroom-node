"""Sprawdza TLS, logowanie i uprawnienia publikacji w Mosquitto."""

import argparse
from getpass import getpass
from ipaddress import IPv4Address
import os
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory


def publish(host, ca, topic, options=None, payload="probe", retain=False):
    """Publikuje z potwierdzeniem QoS 1, aby zobaczyć wynik po stronie brokera."""
    command = [r"C:\Program Files\mosquitto\mosquitto_pub.exe"]
    if options is not None:
        command.extend(("-o", str(options)))
    command.extend(("-h", str(host), "-p", "8883", "--cafile", str(ca),
                    "-V", "mqttv5", "-q", "1", "-t", topic))
    command.extend(("-m", payload) if payload is not None else ("-n",))
    if retain:
        command.append("-r")
    return subprocess.run(command, capture_output=True, text=True, timeout=10)


def send_commands(host, ca, options):
    """Pokazuje wysyłane bajty komendy, bez logowania danych uwierzytelniających."""
    print("Wpisz komendę, 'retain KOMENDA', 'clear' lub 'exit'. Wynik obserwuj w --watch.")
    while True:
        try:
            line = input("MQTT> ")
        except (EOFError, KeyboardInterrupt):
            return 0
        if line == "exit":
            return 0
        clear = line == "clear"
        retain = clear or line.startswith("retain ")
        payload = None if clear else line.removeprefix("retain ")
        command_bytes = b"" if payload is None else payload.encode("utf-8")
        print(f"TX lab/openroom/cmd: {command_bytes!r} "
              f"({len(command_bytes)} B, retain={int(retain)})")
        result = publish(host, ca, "lab/openroom/cmd", options, payload, retain)
        if result.returncode == 0 and not result.stderr:
            print("Broker przyjął publikację.")
        else:
            print(f"Publikacja nieudana (kod {result.returncode}).")


def main():
    """Uruchamia próby, podsłuch tematów aplikacji lub nadajnik z hasłem z ukrytego monitu."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("host", type=IPv4Address)
    parser.add_argument("--root", type=Path, default=Path(os.environ["LOCALAPPDATA"]) / "OpenRoomNode")
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument("--status", action="store_true", help="Odczytuje status dostępności ESP32.")
    modes.add_argument("--watch", action="store_true", help="Pokazuje dostępność, komendy, stan i wyniki ESP32.")
    modes.add_argument("--send-commands", action="store_true", help="Publikuje komendy z terminala.")
    args = parser.parse_args()
    ca = args.root / "mqtt-tls-lan" / "ca.crt"
    wrong_ca = args.root / "mqtt-tls" / "ca.crt"
    if not ca.is_file() or (not (args.status or args.watch or args.send_commands) and not wrong_ca.is_file()):
        parser.error("Wymagane są certyfikaty CA z prób LAN i lokalnej.")

    password = getpass("Hasło MQTT dla lab-client: ")
    if not password or not password.isascii() or any(char.isspace() for char in password):
        parser.error("Użyj hasła laboratoryjnego z ASCII bez spacji.")

    with TemporaryDirectory(prefix="mqtt-client-") as temp:
        options = Path(temp) / "client.conf"
        options.write_text(f"-u lab-client\n-P {password}\n", encoding="ascii")
        if args.send_commands:
            return send_commands(args.host, ca, options)
        if args.status or args.watch:
            command = [r"C:\Program Files\mosquitto\mosquitto_sub.exe",
                       "-o", str(options), "-h", str(args.host), "-p", "8883",
                       "--cafile", str(ca), "-v"]
            if args.status:
                command += ["-t", "lab/openroom/status", "-C", "1", "-W", "10"]
            else:
                command += ["-t", "lab/openroom/status", "-t", "lab/openroom/cmd",
                            "-t", "lab/openroom/state", "-t", "lab/openroom/result"]
            return subprocess.run(command, check=False).returncode
        topic = "lab/openroom/test"
        accepted = publish(args.host, ca, topic, options)
        if accepted.returncode != 0 or accepted.stderr:
            print(f"Publikacja kontrolna nie przeszła (kod {accepted.returncode}). "
                  "Sprawdź port, hasło i log brokera. Pominięto próby odrzucenia.")
            return 1
        anonymous = publish(args.host, ca, topic)
        forbidden = publish(args.host, ca, "lab/other/test", options)
        wrong_trust = publish(args.host, wrong_ca, topic, options)

    cases = (
        ("Poprawna CA, konto i dozwolony temat", True),
        ("Brak konta", anonymous.returncode != 0),
        ("Publikacja poza dozwolonym tematem", "not authorized" in forbidden.stderr.lower()
         or forbidden.returncode == 135),
        ("Obca CA", wrong_trust.returncode != 0),
    )
    for label, passed in cases:
        print(f"{label}: {'OK' if passed else 'NIEPOWODZENIE'}")
    return 0 if all(passed for _, passed in cases) else 1


if __name__ == "__main__":
    raise SystemExit(main())
