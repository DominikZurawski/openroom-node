# Etap 3 — kontrakt BLE i próby

ESP32-C6 będzie urządzeniem GAP peripheral i serwerem GATT. Android z nRF Connect będzie GAP central i klientem GATT. Wybór platformy to NimBLE w ESP-IDF v5.5.6, jedno połączenie i osobny wariant kompilacji. Kontrakt został zaakceptowany przez użytkownika. Etapy 1 i 2 zachowują dotychczasowe tryby pracy i otwarte próby sprzętowe.

## Advertising i UUID

Urządzenie nadaje connectable legacy advertising z flagami i UUID usługi. Pełna nazwa `OpenRoom Node` jest w scan response, żeby zmieścić się w limicie 31 bajtów na każdy z tych dwóch pakietów. Po rozłączeniu urządzenie wznawia advertising. Temperatura jest dostępna po połączeniu.

Własne UUID mają 128 bitów. W poniższym wzorcu `XX` zastąp wartościami z tabeli. UUID zapisujemy dla klienta w kanonicznej postaci, a do makra NimBLE przekazujemy bajty w kolejności wymaganej przez jego API.

```text
612b65XX-4e0a-43bb-923a-adc378e2c6c4
```

## Usługa i wartości

Wartości wielobajtowe są little-endian. Temperatura i progi to liczby ze znakiem w setnych częściach °C. Podziałka kodowania nie zmienia dokładności czujnika. Każda charakterystyka mieści się w domyślnym ATT MTU 23, które pozwala przesłać do 20 bajtów w typowym Write Request lub Notification.

| XX | Atrybut | Dostęp | Format |
| --- | --- | --- | --- |
| `00` | OpenRoom Node | Primary Service | Kontener charakterystyk. |
| `01` | Temperatura | Read, Notify | 3 B. Bajt 0: 0 brak ważnej próbki, 1 ważna próbka. Bajty 1–2: `int16` w setnych °C. Przy statusie 0 wartość pola wynosi 0 i nie jest pomiarem. |
| `02` | Stan | Read, Notify | 5 B. Tryb: 0 AUTO, 1 MANUAL. Flagi: bit 0 LED ON, bit 1 ważna próbka, reszta 0. Potem identyfikator żądania, rodzaj i wynik ostatniego rozpatrzonego zapisu BLE. Szczegóły niżej. |
| `03` | Progi | Read, Write Request | Read zwraca 4 B: dolny i górny próg jako dwa `int16`. Write przyjmuje 5 B: identyfikator żądania i te same dwa progi. Zakres −5500…12500, dolny < górny. Obowiązuje do restartu. |
| `04` | Komenda | Write Request | 2 B: identyfikator żądania i kod. `00` wróć do AUTO, `01` przejdź do MANUAL i ustaw OFF, `02` przejdź do MANUAL i ustaw ON przy ważnej próbce. |

Identyfikator żądania to dowolny bajt nadany przez klienta. Klient laboratoryjny wysyła kolejny zapis po odczytaniu wyniku poprzedniego. Rodzaj wyniku w stanie ma wartości 0 brak, 1 progi, 2 komenda. Wynik ma wartości 0 brak, 1 zastosowano, 2 odrzucono, bo nie ma ważnej próbki, 3 odrzucono inną regułą kontrolera. Wynik ostatniego zapisu należy do bieżącego połączenia. Po ponownym połączeniu odczyty nadal pokazują aktualny tryb i LED, ale pola wyniku są wyzerowane. Rozłączenie nie zmienia trybu kontrolera. Jeśli wynik nie nadejdzie w ciągu 5 s, odczytaj stan i progi przed ponowieniem. Przepełnienie może usunąć żądanie już przyjęte do kolejki.

Write Response potwierdza poprawność formatu i przyjęcie żądania do kolejki. Wynik wykonania pochodzi od właściciela stanu i jest widoczny w charakterystyce stanu. Callback NimBLE nie przełącza GPIO ani nie czeka na obsługę żądania. Odczyty używają spójnej migawki stanu publikowanej przez kontroler. Nie utrzymujemy blokady na czas operacji radiowej. Włączanie powiadomień odbywa się przez CCCD `0x2902` oddzielnie dla temperatury i stanu. Powiadomienie temperatury jest wysyłane po zmianie zakodowanej wartości lub ważności. Powiadomienie stanu jest wysyłane po zmianie trybu, flag lub wyniku zapisu. Po połączeniu klient może odczytać bieżącą wartość i sprawdzić stan CCCD. Dla zbondowanego telefonu sprawdzimy, czy stos przywraca subskrypcję.

| ATT | Zastosowanie |
| --- | --- |
| `0x02` Read Not Permitted | Próba odczytu komendy. |
| `0x03` Write Not Permitted | Próba zapisu temperatury lub stanu. |
| `0x0D` Invalid Attribute Value Length | Niewłaściwa długość wartości zapisu. |
| `0x0F` Insufficient Encryption | Próba zapisu przed zaszyfrowaniem. Android może rozpocząć pairing i powtórzyć żądanie. |
| `0x80` | Błąd aplikacji. Nieznana komenda lub próg poza kontraktem. |
| `0x81` | Błąd aplikacji. Żądanie nie weszło do kolejki. Próby obciążeniowe obejmą również politykę przeciążenia kontrolera. |

Przykłady HEX do wklejenia w aplikacji:

- `01 C4 09` jako odczyt temperatury oznacza ważne 25,00°C. `00 00 00` oznacza brak pomiaru.
- `60 09 28 0A` jako odczyt progów oznacza 24,00 i 26,00°C. Zapis `31 60 09 28 0A` ustawia je z identyfikatorem `31`.
- `32 02` prosi o MANUAL ON. Przy ważnej próbce oczekiwany stan to `01 03 32 02 01`. Bez próbki kontroler zgłasza wynik 2, a wyjście pozostaje OFF.

## Bezpieczeństwo

Odczyty i subskrypcje telemetrii są otwarte. Zapis progów i komend wymaga szyfrowania. Propozycja dla płytki bez wyświetlacza to LE Secure Connections, Just Works i bonding z kluczami zapisanymi w NVS. Szyfrowanie chroni przed pasywnym podsłuchem ustanowionego połączenia. Just Works nie daje ochrony przed aktywnym MITM przy pierwszym parowaniu i nie potwierdza tożsamości użytkownika. Inny telefon w zasięgu może próbować sparować się i sterować LED, jeśli aplikacja dopuszcza nowe parowanie. Taki poziom dostępu proponuję dla prototypu laboratoryjnego. Usunięcie bondów i kasowanie NVS wymaga osobnej zgody.

## Etapy implementacji i próby w nRF Connect

Po każdej pozycji zatrzymujemy pracę do czasu Twojego wyniku z Androida. Nazwy przycisków zależą od wersji aplikacji. nRF Connect jest klientem Android do ręcznego sterowania i diagnostyki w tym etapie. Do sterowania wybierz Write Request w charakterystyce komendy, wpisz wartość HEX, a wynik sprawdź w charakterystyce stanu. Własna aplikacja mogłaby później zamienić te same operacje GATT na przyciski, ale nie jest częścią obecnego etapu.

1. **GAP i discovery.** Uruchom skanowanie, znajdź nazwę, sprawdź UUID w danych advertising, połącz się i odkryj usługę. Rozłącz i sprawdź, że urządzenie wróciło do skanowania.
2. **Read: temperatura.** Rozwiń usługę, wybierz Read dla `01` i odczytaj HEX. Porównaj wynik z UART. Sprawdź stan bez ważnej próbki. Próbę z odłączonym czujnikiem przygotuj przy wyłączonym zasilaniu.
3. **Read: stan.** Wybierz Read dla `02`. Odczytaj tryb i flagi oraz porównaj LED i ważność próbki z UART. Zmień tryb przyciskiem i odczytaj ponownie.
4. **Read: progi.** Odczytaj `03` i przelicz oba słowa. Spodziewane domyślne bajty to `60 09 28 0A`.
5. **Zabezpieczenie zapisu i Write Request: progi.** Przed bondingiem spróbuj zapisać prawidłową ramkę. Odnotuj błąd szyfrowania lub systemowy dialog. Sparuj, wybierz zapis z odpowiedzią i wyślij np. `31 FC 08 C4 09` dla 23,00 i 25,00°C. Odczytaj progi i wynik w stanie. Wyślij ramkę o złej długości, równe progi oraz progi poza zakresem. Poprzednia poprawna konfiguracja powinna pozostać aktywna.
6. **Write Request: komenda.** Wyślij `32 02`, odczytaj wynik, potem wyślij `33 01` i `34 00`. Sprawdź LED i tryb. Przetestuj opcode `FF`, złą długość oraz MANUAL ON bez ważnej próbki. Jeśli aplikacja ukrywa zapis atrybutu Read Only, odnotuj ograniczenie klienta i osobno sprawdź błąd ATT klientem umożliwiającym tę operację.
7. **Notify: temperatura.** Przed subskrypcją sprawdź brak zdarzeń w logu. Włącz Notify dla `01` i sprawdź zapis CCCD `01 00`. Ogrzej czujnik dłonią, obserwuj aktualizacje, wyłącz Notify i sprawdź ich ustanie.
8. **Notify: stan.** Włącz Notify dla `02`, wyślij komendę i porównaj wynik z odczytem. Rozłącz się, sprawdź wznowienie advertising, połącz ponownie i odczytaj stan. Zapisz, czy wróciła subskrypcja i czy zapis działa bez ponownego parowania. Powtórz po restarcie urządzenia, by sprawdzić trwałość bondingu. Sprawdź przy domyślnym MTU i po próbie negocjacji większego.

Akceptacja wymaga kompilacji wariantu BLE, sprawdzenia kolejnych funkcji telefonem i dowodów, że błędne żądania nie zmieniają stanu. Fizyczna weryfikacja DS18B20 i przycisku pozostaje zależnością końcowego testu integracyjnego. Planowane próby nie są wynikami.

[Bluetooth SIG — BLE Primer](https://www.bluetooth.com/bluetooth-le-primer/) · [ESP-IDF v5.5.6 — Bluetooth](https://docs.espressif.com/projects/esp-idf/en/v5.5.6/esp32c6/api-reference/bluetooth/index.html) · [ESP-IDF v5.5.6 — konfiguracja NimBLE](https://docs.espressif.com/projects/esp-idf/en/v5.5.6/esp32c6/api-reference/kconfig-reference.html#config-bt-nimble-security-enable) · [Nordic — nRF Connect for Mobile](https://www.nordicsemi.com/Products/Development-tools/nRF-Connect-for-mobile)

## Porcja 1 — advertising i discovery

Build dla ESP32-C6 na ESP-IDF v5.5.6 przeszedł z NimBLE i limitem jednego połączenia. Obraz ma 621 984 bajtów (`0x97DA0`). Usługa jest zarejestrowana jako primary service. W tej porcji służy do discovery. NVS jest inicjalizowane, a błąd inicjalizacji pozostaje widoczny w logu. Próba na telefonie jest otwarta i została odłożona na czas prób etapów 1 i 2. Obrazu discovery jeszcze nie wgrano.

Z aktywnym ESP-IDF uruchom w `firmware/esp-idf`:

```bash
idf.py -B build-ble -DIDF_TARGET=esp32c6 -DSDKCONFIG="$PWD/sdkconfig.ble.local" \
  '-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.ble' build
```

Artefakty z pierwszej kompilacji są też w `/tmp/openroom-stage3-discovery-build`. Po wgraniu przez UART sprawdź w nRF Connect:

1. W **Scan** odśwież wyniki. Rozwiń `OpenRoom Node` i sprawdź UUID `612b6500-4e0a-43bb-923a-adc378e2c6c4` w danych advertising.
2. Wybierz **Connect** i poczekaj na discovery. Na liście usług odszukaj ten sam UUID. Na tym obrazie własna usługa nie ma jeszcze charakterystyk.
3. Wybierz **Disconnect**, wróć do skanowania i potwierdź, że urządzenie ponownie się pojawia. Połącz ponownie. W UART oczekiwany jest ciąg `Advertising`, `Connected`, `Disconnected`, `Advertising`, `Connected`.

Do przeglądu porównaj deklarację usługi z ramką advertising. Obie używają tego samego UUID, ale telefon ogląda je na różnych etapach komunikacji.
