# Architektura repozytorium

Każda aplikacja firmware ma własny punkt wejścia, konfigurację płytki, zależności i instrukcję budowania. Aplikacje mogą przypinać różne wersje SDK i narzędzi. Wersje dobieramy dla konkretnej aplikacji na podstawie oficjalnej dokumentacji i zapisujemy wraz z poleceniami kompilacji. Poniższe ścieżki opisują układ docelowy. Katalog powstaje, gdy pojawia się pierwszy potrzebny w nim plik.

| Ścieżka | Odpowiedzialność |
| --- | --- |
| `firmware/esp-idf/` | Aplikacja bazowa, sterowniki ESP-IDF, zadania FreeRTOS, BLE oraz Wi-Fi/MQTT. |
| `firmware/thread/` | Samodzielna aplikacja OpenThread do testów dołączania do sieci, IPv6 i diagnostyki. |
| `firmware/matter/` | Aplikacja Matter over Thread z modelem urządzenia i integracją z Home Assistant. |
| `firmware/zigbee/` | Aplikacja Zigbee z modelem urządzenia, raportowaniem i integracją z Home Assistant. |
| `firmware/zephyr/` | Port kontrolera i BLE na Zephyra z konfiguracją płytki i sterownikami platformy. |
| `shared/controller/` | Biblioteka C z regułami sterowania i testami hostowymi. Jej zakres opisuje [specyfikacja kontrolera](controller.md). |
| `labs/` | Ćwiczenia i izolowane eksperymenty edukacyjne. |
| `tools/` | Skrypty do budowania, testowania i diagnostyki na hoście. |
| `infra/` | Odtwarzalna konfiguracja usług laboratoryjnych, np. brokera MQTT, OTBR i integracji Home Assistant. |
| `hardware/` | Inwentaryzacja, zweryfikowane połączenia, zdjęcia i dokumentacja prototypu stykowego. |
| `docs/` | Architektura, specyfikacje, decyzje techniczne i wyniki testów. |
| `.github/workflows/` | Konfiguracja CI budująca aplikacje i uruchamiająca testy w odpowiednich środowiskach. |

## Dozwolone zależności

- Aplikacja firmware może zależeć od własnego SDK, własnych sterowników i `shared/controller`. Integracje protokołów tłumaczą pomiary i komendy na dane kontrolera, a jego wyniki na operacje platformy.
- `shared/controller` korzysta ze standardowego C. Kompilacja i testy hostowe działają bez SDK urządzenia, RTOS, sprzętu i stosów protokołów. Aplikacje budują się niezależnie od siebie.
- Ćwiczenia mogą korzystać z własnego SDK lub biblioteki kontrolera. Kod aplikacji nie zależy od ćwiczeń.
- Skrypty i CI mogą wywoływać kompilacje aplikacji i testy kontrolera. Konfiguracje usług laboratoryjnych współpracują z aplikacjami przez protokoły sieciowe. Żaden z tych katalogów nie stanowi biblioteki linkowanej do firmware.
- Dokumentacja może odsyłać do dowolnej części repozytorium. Status etapów i checklistę prowadzi [ROADMAP.md](../../ROADMAP.md).

Wspólny kod wydzielamy po ustaleniu konkretnej potrzeby. Pierwsza biblioteka wspólna obejmie wyłącznie reguły kontrolera.
