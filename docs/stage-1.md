# Etap 1 — wyniki prób

## Laboratorium 1

- **Kompilacja.** Czysty build dla ESP32-C6 z ESP-IDF v5.5.6 zakończył się powodzeniem. Obraz aplikacji ma 166 320 bajtów. Powstały też ELF i mapa linkera.
- **Uruchomienie na sprzęcie.** Użytkownik przekazał log z ESP32-C6-DevKitC-1 v1.2 po wgraniu przez UART. Aplikacja zgłosiła wersję ESP-IDF v5.5.6, przyczynę resetu `power-on (1)` i powrót z `app_main()`.
- **Odczyt ROM.** Użytkownik przekazał `rst:0x1 (POWERON),boot:0xc (SPI_FAST_FLASH_BOOT)`, tryb DIO oraz adres wejścia `0x4086b91a`. Wpisy `load` i `entry` pokazują załadowanie sekcji i przekazanie sterowania do bootloadera drugiego stopnia.
- **Porównanie warstw.** Użytkownik potwierdził, że oba fragmenty pochodzą z tego samego uruchomienia. ROM i aplikacja zgłosiły reset typu power-on, a ROM wybrał start z SPI flash.

## Laboratorium 2

- **Kompilacja.** Czysty build dla ESP32-C6 z ESP-IDF v5.5.6 z modułem GPIO zakończył się powodzeniem. Obraz aplikacji ma 172 272 bajty (`0x2A0F0`).
- **Próba sprzętowa.** Do wykonania przez użytkownika są pomiar 3V3 względem GND, podłączenie LED i przycisku według dokumentacji sprzętu oraz porównanie logów `Raw input` i `Stable input` przy naciśnięciu i przytrzymaniu.

## Wspólny obraz

Build dla ESP32-C6 na przypiętym ESP-IDF v5.5.6 zakończył się powodzeniem. Obraz ma 242 720 bajtów (`0x3B420`). Artefakty tej próby znajdują się w `/tmp/openroom-stage1-build`. Sprawdzono symbole debuggera w ELF i deasemblację `debug_sum`. Kompilator rezerwuje 16 bajtów ramki, dodaje argumenty z `a0` i `a1`, zapisuje oraz odczytuje sumę, po czym odtwarza SP i wraca. To wynik statycznej analizy ELF. Próby na płytce są poniżej.

## Przegląd kodu

Odnośniki prowadzą do początku funkcji. Numery dotyczą wersji przygotowanej do prób.

| Laboratorium | Plik i linia | Sprawdź przy przeglądzie |
| --- | --- | --- |
| 1. Start | `firmware/esp-idf/main/main.c:12`, `main.c:52` | Mapowanie kodu resetu, uruchomienie zadania GPIO i kolejność próbkowania. |
| 2. GPIO | `firmware/esp-idf/main/gpio_lab.c:17`, `gpio_lab.c:34` | Podciąganie, 30 ms stabilizacji i jedno przełączenie na zaakceptowane naciśnięcie. Przycisk wciśnięty przy starcie nie przełącza LED. |
| 3. GDB | `firmware/esp-idf/main/debug_lab.c:8`, `debug_lab.c:14`, `debug_lab.c:19` | Argumenty funkcji, zapis sumy na stosie i jawnie włączany wyjątek. |
| 4. I²C | `firmware/esp-idf/main/lps25hb.c:24`, `lps25hb.c:47`, `lps25hb.c:52` | Adres 7-bitowy, powtórzony START, limit 50 ms, identyfikator 0xBD, BDU i składanie próbki. |
| 5. 1-Wire | `firmware/esp-idf/main/ds18b20.c:30`, `ds18b20.c:37`, `ds18b20.c:56`, `ds18b20.c:68`, `ds18b20.c:81`, `ds18b20.c:105` | RMT, ROM, obecność, oczekiwanie z oddaniem CPU, CRC i ponowne wykrywanie po błędzie. |
| 6. ADC | `firmware/esp-idf/main/light_adc.c:14`, `light_adc.c:41` | ADC1_CH2, tłumienie 12 dB, kalibracja, uśrednianie 16 próbek i logowanie rozrzutu. |

RMT realizuje czasy impulsów i odczyt bitów, a komponent 1-Wire obsługuje też iterację ROM i CRC8. Nasz kod wybiera rodzinę czujnika, wykonuje Match ROM i komendy funkcjonalne, ogranicza oczekiwanie na konwersję do 800 ms oraz sprawdza CRC scratchpada. Próbkowanie czujników odbywa się kolejno w zadaniu aplikacji. Zadanie przycisku działa oddzielnie, również w czasie konwersji DS18B20.

## Próby na płytce

1. Zmierz 3V3 względem GND. Przy wyłączonym zasilaniu zmontuj układ według [połączeń](../hardware/wiring.md). Zmierz również napięcie węzła dzielnika przed jego połączeniem z GPIO2. Sprawdź polaryzację LED, kolejność pinów DS18B20 i wspólną masę.
2. Wgraj wspólny obraz przez UART. W aktywnym środowisku ESP-IDF v5.5.6 uruchom z katalogu aplikacji `idf.py -p /dev/ttyUSB0 flash monitor`. Użyj bieżącej nazwy portu. Jeżeli obecne konto nie ma dostępu do UART, można użyć lokalnego `sudo` z samym esptool w katalogu gotowego buildu:

   ```bash
   cd /tmp/openroom-stage1-build
   sudo /tmp/openroom-idf-python/bin/python -m esptool \
     --chip esp32c6 --port /dev/ttyUSB0 --baud 460800 write_flash @flash_args
   sudo /tmp/openroom-idf-python/bin/python -m serial.tools.miniterm \
     --dtr 0 --rts 0 /dev/ttyUSB0 115200
   ```

3. GPIO. Naciśnij i przytrzymaj przycisk. Zapisz logi `Raw input` i `Stable input` oraz liczbę rzeczywistych zmian LED. Powtórz krótkim naciśnięciem.
4. I²C. Oczekiwane ID to 0xBD. Porównaj ciśnienie z wynikiem obliczenia na podstawie trzech bajtów. Próbę braku odpowiedzi wykonaj z odłączonym modułem, przepinając go przy wyłączonym zasilaniu.
5. 1-Wire. Zapisz ROM, temperaturę i zmierzony przez aplikację czas do wykrycia gotowości. Porównaj z próbą bez czujnika i po jego ponownym podłączeniu. CRC i timeout można wymusić procedurą GDB poniżej.
6. ADC. Zapisz napięcie i log dla jasnego oraz zasłoniętego fotorezystora. Porównaj `first`, `range`, `avg` i, o ile kalibracja jest dostępna, mV. Zrób zdjęcie zmontowanego prototypu.

Każdy test zapisz z warunkami próby, oczekiwaniem, obserwacją i statusem. Próby sprzętowe z tego wspólnego obrazu pozostają do wykonania.

### Sesja GDB na natywnym USB

Po wgraniu zachowaj dokładnie ten sam ELF. Podłącz złącze **USB** DevKitu do JTAG. Jeśli chcesz jednocześnie oglądać log konsoli UART, użyj również połączenia z mostkiem UART na drugim złączu. W terminalu z aktywnym ESP-IDF uruchom `openocd -f board/esp32c6-builtin.cfg`. W drugim uruchom `riscv32-esp-elf-gdb /tmp/openroom-stage1-build/openroom_node.elf`.

```gdb
target extended-remote :3333
monitor reset halt
break *debug_sum
continue
info registers pc ra sp a0 a1
x/8wx $sp
disassemble /s debug_sum
stepi
bt
finish
info registers a0
```

Odczytaj argumenty na wejściu, prześledź zmianę SP w prologu i porównaj wynik z sumą. Role rejestrów wynikają z ABI RISC-V, adresy i instrukcje zależą od ELF, a tworzenie stosu zadania i log paniki należą do ESP-IDF/FreeRTOS.

Do próby wyjątku zatrzymaj program na `debug_sum`, usuń breakpoint, ustaw `set variable debug_trigger_exception = 1` i wykonaj `continue`. Oczekiwana jest nielegalna instrukcja. Jeśli GDB zatrzyma wykonanie, użyj `x/i $pc`, `info registers` i `bt`. ESP-IDF może zatrzymać obsługę paniki pod debuggerem. Zachowaj log UART, a po próbie wyjdź z GDB lub uruchom płytkę ponownie.

Do próby DS18B20 zatrzymaj się w `debug_sum` ze sprawnym czujnikiem. Ustaw `set variable debug_corrupt_scratchpad = 1`, wyłącz breakpoint i wznów wykonanie. Oczekiwany jest `ESP_ERR_INVALID_CRC`. Zatrzymaj program ponownie, wyzeruj flagę i ustaw `set variable debug_force_timeout = 1`. Po wznowieniu oczekiwany jest `ESP_ERR_TIMEOUT`. Wyzeruj obie flagi i sprawdź powrót pomiarów. Reset także je zeruje.
