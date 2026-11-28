# Etap 1 — wyniki prób

Zakres zatwierdzony do `v0.1` obejmuje uruchomienie firmware, debugowanie, GPIO, DS18B20 i LPS25HB. Próbę ADC odłożono do czasu odzyskania dostępu do fotorezystora. Połączenia opisuje [tabela prototypu](../hardware/wiring.md#zatwierdzony-przydział-gpio). Zdjęcie pominięto zgodnie z decyzją użytkownika.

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

**28.11.2026 — pamięć stosu i rejestr wyniku w `debug_sum`.** W debuggerze VS Code użytkownik odczytał `9` pod adresem `0x4081365c` poleceniem `x/1uw $sp+12` i potwierdził zgodność z lokalną zmienną `sum`. Położenie zmiennej odpowiada instrukcji `sw a0,12(sp)` z deasemblacji tego ELF-a. Po Step Out użytkownik potwierdził `9` w `a0` i powrót do `debug_lab_step`.

**28.11.2026 — granica aplikacji i SDK w Call Stack.** Użytkownik odnalazł pod `app_main` ramki `main_task` i `vPortTaskWrapper`. W zainstalowanym ESP-IDF v5.5.6 `app_startup.c` tworzy zadanie `main_task`, które wywołuje `app_main()`. Port RISC-V uruchamia funkcję tego zadania przez `vPortTaskWrapper` i `pxCode(pvParameters)`.

**28.11.2026 — sekwencja startowa i partycje.** Użytkownik odczytał `00010000` w kolumnie `Offset` partycji `factory` i porównał z `Loaded app from partition at offset 0x10000` w UART. To ten sam offset szesnastkowy, 65 536 bajtów od początku flash. Konfiguracja obrazu umieszcza tablicę partycji pod `0x8000`.

**28.11.2026 — próba timeoutu DS18B20 zaliczona.** Użytkownik potwierdził pojawienie się `ESP_ERR_TIMEOUT` w UART po ustawieniu `debug_force_timeout` w debuggerze VS Code i powrót odczytu temperatury po wyzerowaniu flagi. Limit 800 ms wynika z kodu. Czasu osiągnięcia limitu nie zmierzono w tej próbie.

**28.11.2026 — próba CRC DS18B20 zaliczona.** Pod Windows z ESP-IDF v5.5.6, po ustawieniu `debug_corrupt_scratchpad` w debuggerze VS Code, UART zgłosił `ESP_ERR_INVALID_CRC`. Po wyzerowaniu flagi firmware ponownie wykrył ROM `6402256c476c1528` i odczytał 23,19 °C po 672 ms.

**28.11.2026 — kontrolowany wyjątek z VS Code zaliczony.** Użytkownik ustawił `debug_trigger_exception` przez Debug Console podczas zatrzymania w `debug_lab_step` i wznowił wykonanie. W Call Stack potwierdził `debug_illegal_instruction` jako miejsce wyjątku i `debug_lab_step` jako funkcję wywołującą.

**28.11.2026 — kroki po kodzie C w debuggerze VS Code.** Użytkownik potwierdził zgodność argumentów i wyniku `debug_sum` z przewidywaniem podczas ćwiczenia z breakpointem, Step Into, Step Over i Step Out.

**28.11.2026 — podgląd odczytu I²C w debuggerze VS Code.** Użytkownik odczytał elementy tablicy `bytes` jako `66, 215, 64`. Dają one `0x40D742 / 4096 = 1037,45361328125 hPa`. Po zatrzymaniu na `ESP_LOGI` otworzył monitor UART bez resetu, wykonał krok w debuggerze i potwierdził pojawienie się logu pomiaru.

**28.11.2026 — odczyt LPS25HB przez I²C zaliczony.** Na ESP32-C6 z ESP-IDF v5.5.6 użytkownik odczytał w monitorze UART `WHO_AM_I=0xBD` i trzy pomiary 1037,44, 1037,44 oraz 1037,43 hPa. Pierwsze bajty `18 D7 40` dają `0x40D718 / 4096 = 1037,443359375 hPa`, zgodnie z logiem. Przy starcie sterownik I²C wypisał ostrzeżenie o podciąganiu, po którym nastąpiły poprawne odczyty.

**28.11.2026 — pierwsza próba DS18B20.** W logu UART zgłoszonym przez użytkownika wykrywanie czujnika zakończyło się `ESP_ERR_NOT_FOUND` w `ds18b20_read_celsius`. Brak potwierdzonego odczytu ROM i temperatury. Do sprawdzenia pozostają połączenia oraz napięcia VDD i DQ względem GND przy czujniku.

**28.11.2026 — poprawny odczyt DS18B20.** Użytkownik użył sondy przewodowej z rezystorem 4,7 kΩ. Po przeniesieniu żółtego przewodu na wspólny węzeł DQ i GPIO18 log UART pokazał `Temperature 23.19 C, ready after 665 ms`. Po ponownym uruchomieniu firmware wykrył ROM `6402256c476c1528` i dwukrotnie odczytał 23,25 °C. Gotowość konwersji wykryto po 670 ms i 665 ms. Odczyty przeszły sprawdzenie CRC w aplikacji. Pozostały próby braku sondy, powrotu pomiaru oraz wymuszonego błędu CRC i timeoutu.

**28.11.2026 — pomiar zasilania.** Użytkownik zmierzył multimetrem **3,297 V** między 3V3 a GND. ESP32-C6 był zasilany przez USB z komputera, bez podłączonych elementów. Wynik zgodny z nominalnym 3,3 V.

**28.11.2026 — próba GPIO zaliczona.** Użytkownik wgrał firmware etapu 1 na ESP32-C6 pod Windows. Potwierdził po jednej zmianie stanu LED przy krótkim naciśnięciu i przy naciśnięciu z przytrzymaniem około 2 s. Podczas przytrzymania i po puszczeniu LED zachowała stan. W logu UART krótkiej próby `Raw input: pressed` (669393 ms) poprzedziło `Stable input: pressed, LED: on` (669423 ms). Po puszczeniu `Raw input: released` (669583 ms) poprzedziło `Stable input: released, LED: on` (669613 ms). Oba odstępy wyniosły 30 ms.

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
5. 1-Wire. Zapisz ROM, temperaturę i czas wykrycia gotowości. Nie powtarzamy próby z odpięciem sondy po zaobserwowaniu `ESP_ERR_NOT_FOUND` przy błędnym połączeniu i poprawnych odczytów po jego naprawie. W GDB wymuś błąd CRC i timeout, a po wyzerowaniu flag potwierdź powrót pomiaru.
6. ADC. Próba odłożona do czasu odzyskania dostępu do fotorezystora. Zapisz napięcie i log dla jasnego oraz zasłoniętego fotorezystora. Porównaj `first`, `range`, `avg` i, o ile kalibracja jest dostępna, mV.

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
