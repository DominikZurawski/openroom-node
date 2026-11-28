# Wyposażenie i połączenia

## Wyposażenie zgłoszone przez użytkownika

- Laptop i Raspberry Pi 3 Model B.
- ESP32-C6 z modułem ESP32-C6-WROOM-1. Oznaczenie ESP32-C6-DevKitC-1 V1.2 traktujemy jako oznaczenie tej płytki. Osobną płytkę STM32 zgłoszono jako Nucleo-LR76RG. Do sprawdzenia, czy etykieta brzmi NUCLEO-L476RG.
- Telefon z Androidem i BLE.
- DS18B20, LPS25HB, fotorezystory i podstawowe elementy do prototypowania na płytce stykowej.

Lista potwierdza zgłoszoną dostępność. Fizyczne oględziny i testy zestawu są odrębnymi zadaniami w [roadmapie](../ROADMAP.md).

## Dane do zweryfikowania

| Element | Dane do potwierdzenia |
| --- | --- |
| ESP32-C6 | Espressif podaje 8 MB dla oficjalnego DevKitC-1-N8 i dokumentuje natywne USB/JTAG oraz osobny mostek USB–UART. Natywne USB wykryto jako Espressif USB JTAG/serial debug unit (303a:1001), port `/dev/ttyACM0`. Drugie złącze USB-C wykryto jako Silicon Labs CP210x (10c4:ea60), port `/dev/ttyUSB0`. Odczyt esptool potwierdził 8 MB flash i rewizję układu v0.2. |
| DS18B20 i LPS25HB | W prototypie sprawdzono sondę przewodową DS18B20 oraz moduł Pololu 2867. Wyniki odczytów zapisano w [próbach etapu 1](../docs/stage-1.md#próby-na-płytce). |
| Fotorezystor i elementy pasywne | Dostępne elementy i ich parametry potrzebne do doboru dzielnika oraz sprawdzenia zakresu ADC. |
| Zestaw testowy | Przewody zasilania i danych, telefon z BLE oraz role Raspberry Pi 3 i STM32. Zgodność adapterów Thread i Zigbee wymaga osobnego potwierdzenia. |

Tabelę połączeń uzupełnimy po identyfikacji części i sprawdzeniu dokumentacji. Dla każdego połączenia zapiszemy oznaczenie elementu, sygnał, pin płytki, parametry zasilania i źródło. Wynik testu sprzętowego odnotujemy osobno.

## Zatwierdzony przydział GPIO

| Element | Sygnały | GPIO / zasilanie | Przed podłączeniem |
| --- | --- | --- | --- |
| LED | Wyjście cyfrowe, rezystor szeregowy, GND | GPIO10 (J1.10) | Potwierdzić polaryzację LED, dopuszczalny prąd i rezystor. |
| Przycisk | Wejście cyfrowe, wspólna masa | GPIO11 (J1.11) | Ustalić polaryzację i sposób podciągania. |
| DS18B20 | W sprawdzonej sondzie żółty DQ, czerwony VDD, czarny GND | DQ bezpośrednio do GPIO18 (J3.10), VDD do 3V3, GND do wspólnej masy | Rezystor 4,7 kΩ między wspólnym węzłem DQ/GPIO18 a 3V3. |
| LPS25HB | SDA, SCL, zasilanie, GND | SDA GPIO22 (J3.6), SCL GPIO23 (J3.5), VIN 3V3 | Dla Pololu 2867 adres domyślny to 0x5D (7 bitów). |
| Fotorezystor | Dzielnik napięcia, wejście ADC, GND | GPIO2 / ADC1_CH2 (J1.12) | Użyć dzielnika opisanego poniżej i sprawdzić rzeczywiste napięcie wejścia. |

Przy wyborze GPIO uwzględnimy schemat konkretnej rewizji, wyprowadzenia używane przez flash, USB/JTAG i piny startowe. Napięcia sprawdzimy przed podłączeniem. Ta tabela jest propozycją topologii.

Przydział GPIO oparto na tabeli złączy DevKitC-1 v1.2. Wspólną masę można wyprowadzić z J1.15 lub J3.1. Zasilanie 3V3 jest dostępne na J1.1. Parametry pozostałych elementów dobierzemy po ich identyfikacji. [Pinout i schematy Espressif](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32c6/esp32-c6-devkitc-1/user_guide.html#header-block)

### Podłączenie czujników

- **DS18B20 TO-92.** Patrząc na płaską stronę, z nóżkami skierowanymi w dół, kolejność od lewej to GND, DQ, VDD. Podłącz VDD do 3V3, a DQ do GPIO18 i przez 4,7 kΩ do 3V3. Dla gotowej sondy lub modułu należy kierować się opisem jej przewodów lub złącza. [Karta katalogowa DS18B20](https://www.analog.com/media/en/technical-documentation/data-sheets/DS18B20.pdf)
- **LPS25HB na Pololu 2867.** Podłącz VIN do 3V3, GND do wspólnej masy, SDA do GPIO22 i SCL do GPIO23. Pozostaw VDD, CS, SDO/SA0 i INT1 niepodłączone. Moduł domyślnie wybiera I²C i podciąga SDA oraz SCL do VIN, dlatego w tym połączeniu VIN ma wynosić 3,3 V. [Dokumentacja modułu Pololu](https://www.pololu.com/product/2867#using)

Pomiar napięcia między 3V3 a GND przeniesiono za zgodą użytkownika do etapu 1, przed podłączeniem elementów. Wartość 3,3 V jest wartością nominalną z dokumentacji.

### GPIO i wejście ADC

- LED podłącz anodą przez rezystor szeregowy 470 Ω do GPIO10, a katodą do GND. Przycisk połącz między GPIO11 i GND. Wewnętrzne podciąganie utrzymuje stan wysoki przy otwartym styku.
- Fotorezystor podłącz w górnym ramieniu dzielnika razem z szeregowym rezystorem 4,7 kΩ. Układ od zasilania ma kolejność `3V3 → 4,7 kΩ → fotorezystor → węzeł GPIO2 → 10 kΩ → GND`. Przy nominalnych wartościach i nawet bliskiej zeru rezystancji fotorezystora napięcie węzła wynosi najwyżej około 2,24 V. ESP32-C6 ADC przy tłumieniu 12 dB ma zakres pomiarowy do 2,5 V. Zmierz napięcie dzielnika względem GND przed połączeniem węzła z wejściem ADC. [Charakterystyka ESP32-C6](https://www.espressif.com/sites/default/files/documentation/esp32-c6_datasheet_en.pdf)
