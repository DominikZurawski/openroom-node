# Etap 0 — plan i ustalenia

Celem jest umiejętność odróżnienia modelu płytki od modelu układu, portu szeregowego od interfejsu debugowania oraz wymagań projektu od zmierzonych parametrów sprzętu. Zakres obejmuje identyfikację, dobór środowiska, reguły kontrolera i plan testów. Pierwszy firmware należy do etapu 1.

## Identyfikacja bez zmian konfiguracji

Zapisz oznaczenia z laminatu i osłony modułu ESP32-C6 oraz z laminatu i obudowy układu STM32. Oznaczenie debuggera na płytce STM32 jest oddzielne od oznaczenia mikrokontrolera docelowego.

| Środowisko | Polecenia | Interpretacja |
| --- | --- | --- |
| Laptop, Linux | `cat /etc/os-release`, `uname -m`, `lsusb`, `ls -l /dev/serial/by-id/` | Dystrybucja, architektura procesora, urządzenia USB i powiązania z portami. Brak katalogu lub wpisu oznacza brak takiego dowiązania w danej chwili. |
| Laptop, Windows PowerShell | `Get-CimInstance Win32_OperatingSystem \| Select-Object Caption, Version, OSArchitecture`, `Get-PnpDevice -PresentOnly -Class Ports \| Select-Object Status, FriendlyName` | Wersja i architektura systemu oraz obecne porty COM. Sam COM nie potwierdza JTAG. |
| Laptop, macOS | `sw_vers`, `uname -m`, `system_profiler SPUSBDataType`, `ls /dev/cu.*` | Wersja systemu, architektura, urządzenia USB i porty szeregowe. |
| Uruchomione Raspberry Pi | `tr -d '\000' < /proc/device-tree/model`, `uname -m`, `getconf LONG_BIT` | Model z drzewa urządzeń, architektura jądra i bitowość środowiska użytkownika. |

Porównaj listę USB przed podłączeniem i po podłączeniu samej płytki przewodem do transmisji danych. Jeśli są dwa złącza, sprawdź je pojedynczo zgodnie z oznaczeniami na płytce. Identyfikator USB może należeć do mostka UART lub debuggera. Źródłem identyfikacji płytki pozostają oznaczenia i schemat. Telefon potwierdzamy deklaracją dostępności i systemu.

Jeśli ESP-IDF jest już dostępny w terminalu, `idf.py --version` pokazuje aktywną wersję. Jeśli esptool 5.x jest już dostępny, opcjonalny odczyt po zaakceptowaniu chwilowego restartu to `python -m esptool --port PORT --no-stub flash-id`, gdzie `PORT` zastępuje się wykrytym portem. Wynik podaje m.in. rozpoznany układ i wykryty rozmiar flash na podstawie identyfikatora JEDEC. Polecenie nie zapisuje flash, ale może przełączyć urządzenie do bootloadera i przerwać działanie aplikacji. Przy udostępnianiu wyników pomiń MAC oraz numery seryjne. [Polecenia esptool](https://docs.espressif.com/projects/esptool/en/latest/esp32c6/esptool/basic-commands.html)

## Wynik inwentaryzacji

- Zgłoszone oznaczenia wskazują na ESP32-C6-DevKitC-1 v1.2 z modułem ESP32-C6-WROOM-1. Oficjalny wariant N8 ma 8 MB flash. Odczyt urządzenia pozostaje do wykonania.
- Zgłoszono Raspberry Pi 3 Model B i dostępny telefon z Androidem i BLE. Dla STM32 zgłoszono Nucleo-LR76RG. Najbliższy udokumentowany model to NUCLEO-L476RG. Oznaczenie pozostaje do potwierdzenia.
- Polecenia w terminalu wykazały Ubuntu 26.04.1 LTS na x86_64. `lsusb` jest dostępne. `idf.py` nie znaleziono w PATH tej sesji, a katalogu `/dev/serial/by-id/` nie było. Te obserwacje nie rozstrzygają, czy SDK jest zainstalowane poza PATH ani czy płytka może zostać wykryta po podłączeniu.

## Wsparcie i wersje

- **ESP32-C6.** Oficjalne przewodniki DevKitC-1 i DevKitM-1 opisują osobny mostek USB–UART i natywne USB ESP32-C6 do Serial/JTAG. Dla zgodnego DevKitu pierwsza ścieżka debugowania to natywne USB, OpenOCD Espressif i GDB dla RISC-V. Enumeracja USB jest pierwszą obserwacją, a działanie debuggera potwierdzi dopiero test breakpointu w etapie 1. Dla innej płytki potrzebny jest jej schemat. [DevKitC-1](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32c6/esp32-c6-devkitc-1/user_guide.html) · [DevKitM-1](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32c6/esp32-c6-devkitm-1/user_guide.html) · [JTAG ESP-IDF 5.5.6, źródło dokumentacji](https://github.com/espressif/esp-idf/blob/v5.5.6/docs/en/api-guides/jtag-debugging/configure-builtin-jtag.rst)
- **Aplikacja bazowa.** Zatwierdzona wersja to ESP-IDF `v5.5.6` dla etapów 1–4. To wydane poprawkowe wydanie serii 5.5, z poprawkami dotyczącymi m.in. Wi-Fi i Bluetooth. Instrukcję dla Ubuntu podano poniżej. Polecenia przyszłego etapu 1 to `idf.py set-target esp32c6`, `idf.py build` i, po osobnej zgodzie na zapis, `idf.py -p PORT flash monitor`. [Wydanie v5.5.6](https://github.com/espressif/esp-idf/releases/tag/v5.5.6)
- **Thread.** Osobna aplikacja OpenThread. Scenariusz z OTBR wymaga hosta oraz zgodnego radia RCP, jeśli nie ma dostępnego zgodnego border routera. Zweryfikujemy firmware, transport Spinel i wersje OTBR/RCP jako zestaw. [ESP-IDF OpenThread](https://docs.espressif.com/projects/esp-idf/en/stable/esp32c6/api-guides/openthread.html)
- **Matter.** Osobno przypniemy ESP-Matter, wskazany przez niego ESP-IDF i rewizję connectedhomeip. Sprawdzone README ESP-Matter podaje obecnie ESP-IDF `v6.0.2` jako rekomendację. Na etapie 6 zweryfikujemy wybraną wersję, flash i partycje oraz konfigurację IPv6, border routera, Matter Server i telefonu do commissioning. [ESP-Matter](https://github.com/espressif/esp-matter#supported-esp-idf-and-connectedhomeip-versions) · [Home Assistant Matter](https://www.home-assistant.io/integrations/matter/)
- **Zigbee.** Sprawdzone README ESP Zigbee SDK rekomenduje ESP-IDF `v5.5.6` i wymienia DevKitM-1 w sprzęcie referencyjnym. Wersję komponentów przypniemy dla tej aplikacji. ZHA wymaga koordynatora z obsługiwanym firmware i protokołem hosta. [ESP Zigbee SDK](https://github.com/espressif/esp-zigbee-sdk#supported-esp-idf-versions) · [ZHA](https://www.home-assistant.io/integrations/zha/#known-working-zigbee-radio-modules)
- **Zephyr.** Oficjalna dokumentacja zawiera definicję `esp32c6_devkitc`. Dla faktycznej płytki sprawdzimy dostępny target, obsługę debuggera i BLE oraz przypniemy Zephyr, moduły zarządzane przez west i SDK. [Zephyr ESP32-C6-DevKitC](https://docs.zephyrproject.org/latest/boards/espressif/esp32c6_devkitc/doc/index.html)

### Czy STM32 zastąpi radio?

To zależy od dokładnego układu i dostępnego firmware. Sam mikrokontroler bez radia IEEE 802.15.4 nie zastąpi adaptera. Dla NUCLEO-WB55RG ST opisuje rozwiązanie Thread RCP przez UART/Spinel z Raspberry Pi 3B lub nowszym zgodnym hostem. Dla NUCLEO-WBA55CG ST opisuje RCP w konfiguracji ze STM32MP1, więc użycie go z danym Pi wymaga weryfikacji. W obu przypadkach trzeba sprawdzić kompatybilność wersji i fizyczny transport. Obsługa Thread RCP nie przesądza o możliwości pracy jako koordynator w ZHA lub Zigbee2MQTT. Jeśli zgłoszona płytka to NUCLEO-L476RG, STM32L476RG nie ma radia IEEE 802.15.4, więc sama płytka nie zastąpi RCP ani koordynatora. [ST NUCLEO-L476RG](https://www.st.com/en/evaluation-tools/nucleo-l476rg) · [Karta STM32L476RG](https://www.st.com/en/microcontrollers-microprocessors/stm32l476rg.html) [Instrukcja ST dla WB55 i Raspberry Pi](https://wiki.st.com/stm32mcu/wiki/Connectivity:STM32WB_OpenThread_Border_Router_Application) · [Płytki RCP w dokumentacji ST](https://wiki.st.com/stm32mcu/wiki/Connectivity:Introduction_to_Matter)

## Przygotowanie ESP-IDF na Ubuntu

W terminalu wykryto Git 2.53.0, Python 3.14.4 i CMake 4.2.3. W tej sesji brakuje Ninja i modułu esptool. Próba `lsusb` zwróciła błąd inicjalizacji libusb `-99`. Weryfikację wykrywania portów należy przeprowadzić w terminalu z dostępem do fizycznego USB. W osobnym odczycie z dostępem do USB `lsusb` zadziałało, ale na liście nie pojawił się DevKit ani mostek USB–UART i nadal brakowało `/dev/serial/by-id/`. Zgodność obecnego zestawu narzędzi z SDK pozostaje do sprawdzenia.

Po przygotowaniu zależności dla Ubuntu według przewodnika Espressif poniższe polecenia instalują wskazaną wersję poza katalogiem projektu. Są zapisane jako instrukcja i nie zostały wykonane.

```bash
git clone --branch v5.5.6 --recursive https://github.com/espressif/esp-idf.git esp-idf-v5.5.6
cd esp-idf-v5.5.6
./install.sh esp32c6
. ./export.sh
idf.py --version
```

Ostatnie polecenie powinno wskazać ESP-IDF v5.5.6. Jeżeli instalator odrzuci systemowy Python, dobierz interpreter zgodny z przypiętym SDK przed ponowną próbą. [Instrukcja wydania v5.5.6](https://github.com/espressif/esp-idf/releases/tag/v5.5.6)

## Architektura i macierz testów

Proponowany [układ monorepo](architecture/repository.md) daje każdej aplikacji własne SDK. Biblioteka C realizuje [reguły kontrolera](architecture/controller.md), a aplikacja dostarcza dane i obsługuje wyjście. [Przydział GPIO](../hardware/wiring.md#zatwierdzony-przydział-gpio) zawiera kandydatów GPIO z dokumentacji DevKitC-1 v1.2. Parametry zasilania wymagają identyfikacji modułów.

| Obszar | Przypadek | Oczekiwany wynik | Środowisko |
| --- | --- | --- | --- |
| Identyfikacja | Oznaczenia, schemat, enumeracja USB | Przypisane model, rewizja, flash i porty. Zapisane źródło każdej wartości. | Etap 0, sprzęt |
| Narzędzia | Czysta kompilacja i sesja GDB | Build dla esp32c6, breakpoint, krok i odczyt rejestrów. | Etap 1, laptop i płytka |
| AUTO | 23 → 26 → 25 → 24°C | OFF → ON → ON → OFF. | Etap 2, test C na laptopie |
| Ważność | Próbka ma 4999 ms, następnie 5000 ms lub zgłoszono błąd CRC | Pierwsza próbka jest ważna. Przeterminowanie lub błąd natychmiast wymusza OFF przy obsłudze zdarzenia. | Etap 2, test C na laptopie |
| MANUAL i priorytet | Lokalne ON, zdalne OFF, później awaria i kolejne ON | Kolejne poprawne polecenie ustawia OFF. ON podczas awarii zostaje odrzucone. Po odzyskaniu pomiaru pozostaje OFF. | Etap 2, test C na laptopie |
| Restart | Restart po ręcznym ON i pierwsza ważna próbka w paśmie | AUTO i OFF przed pomiarem oraz OFF w paśmie. | Etap 2, test C na laptopie i płytka |
| Konfiguracja | Dolny próg równy górnemu lub większy | Odrzucenie zmiany, poprzednia konfiguracja nadal obowiązuje. | Etap 2, test C na laptopie |
| Integracje | Rozłączenie BLE, awaria sieci, restart i ponowne dołączenie | Lokalny kontroler zachowuje reguły. Dla każdego protokołu sprawdzamy odzyskanie łączności i spójność raportowanego stanu. | Etapy 3–8, sprzęt |

Do wyniku testu zapisz datę, wariant płytki, wersje narzędzi, kroki, oczekiwany i rzeczywisty wynik, dowód oraz ograniczenia. Fakty z dokumentacji i założenia oznaczaj przy użyciu odpowiednich źródeł oraz wniosków. Macierz zawiera planowane przypadki.

## Kolejność i akceptacja

1. Zebrać pięć danych wejściowych i zweryfikować warianty płytki, laptopa oraz wyposażenie. Porównać obserwacje z dokumentacją.
2. Uzgodnić reguły kontrolera, tabelę GPIO i macierz. Zapisać ostateczną wersję SDK, instrukcję dla laptopa i decyzje techniczne.
3. Potwierdzić stan Git, uzupełnić dokumentację, sprawdzić checklistę na podstawie dowodów i zaproponować commit oraz tag. Zainicjalizowano lokalne repozytorium na gałęzi `main`. Zapisano [decyzje techniczne](architecture/decisions.md).

Kryterium etapu 0 to udokumentowane wyposażenie, zatwierdzony kontrakt kontrolera, odtwarzalna instrukcja przygotowania środowiska i zatwierdzony plan testów. Konkretne wyniki prób zostaną zapisane po ich wykonaniu.

## Ponowny odczyt USB

Po zgłoszonym podłączeniu DevKitu przez natywne USB lista `lsusb` nadal nie wykazała nowego urządzenia. Brakowało też portu `/dev/ttyACM*`, a esptool nie był dostępny w systemowym Pythonie. Następne porównanie to złącze USB–UART na tej samej płytce. Jeśli oba złącza dadzą ten sam wynik, sprawdzimy inny przewód z potwierdzoną transmisją danych i bezpośredni port laptopa. Odczyt flash pozostaje do wykonania.

Po zmianie przewodu na natywnym złączu USB odczyt `lsusb` wykazał `303a:1001` (Espressif USB JTAG/serial debug unit), a system utworzył `/dev/ttyACM0`. To potwierdza transmisję danych i enumerację interfejsu USB Serial/JTAG. Sesja OpenOCD/GDB należy do etapu 1. Pojemność flash i enumeracja mostka USB–UART nadal wymagają potwierdzenia.

Po przełożeniu tego samego przewodu do złącza UART wykryto mostek Silicon Labs CP210x (`10c4:ea60`) i port `/dev/ttyUSB0`. Oba złącza USB mają potwierdzoną enumerację. W tej sesji polecenie `esptool` i moduł Python `esptool` są niedostępne, więc nie wykonano odczytu JEDEC.

Za zgodą użytkownika zainstalowano esptool 5.7.0 w tymczasowym środowisku Pythona. Próba `flash-id` przez `/dev/ttyUSB0` zakończyła się błędem uprawnień `Errno 13` przy otwieraniu portu. Potrzebna jest sesja z dostępem do portu należącego do grupy `dialout`. Brak wyniku JEDEC.

Użytkownik wykonał odczyt `esptool 5.7.0 --port /dev/ttyUSB0 --no-stub flash-id` z dostępem do portu. Wynik potwierdził ESP32-C6 w obudowie QFN40, rewizję układu v0.2 oraz 8 MB flash (JEDEC: producent `C8`, urządzenie `4017`). Po odczycie esptool zgłosił restart przez RTS. Porty USB i UART zostały wykryte w osobnych próbach. Rewizję laminatu v1.2 ustalono z oznaczenia na płytce.

Użytkownik zaakceptował zamknięcie inwentaryzacji oraz przeniesienie fizycznego pomiaru 3V3 do etapu 1. W etapie 0 powiązano oznaczenia płytki z właściwą dokumentacją, odróżniono natywne USB Serial/JTAG od mostka UART i potwierdzono pojemność flash odczytem JEDEC.
