# Etap 2 — plan i wyniki

Celem jest przewidywalne sterowanie lokalne, wyraźna własność stanu i pomiary zachowania na jednordzeniowym FreeRTOS ESP32-C6. Bazą pozostaje ESP-IDF v5.5.6. Tryb startowy wybierany przy kompilacji pozwoli wrócić do niezależnych ćwiczeń etapu 1, także do jego sterowania LED. Próby sprzętowe etapu 2 nadal wymagają podłączonego i zweryfikowanego prototypu. Pomiarów z etapu 1 i 2 będziemy używać zgodnie z konfiguracją obrazu, z której pochodzą.

## Model wykonania

| Zadanie | Priorytet początkowy | Własność i uzasadnienie |
| --- | --- | --- |
| Kontroler | 6 | Jedyny właściciel trybu, ważności pomiaru i GPIO LED. Przetwarza zdarzenia i ustawia wyjście. Najwyższy priorytet aplikacyjny skraca drogę od zdarzenia do reakcji. |
| Przycisk | 5 | Domyślnie okresowy polling z filtrem drgań. Osobne zadanie utrzymuje regularny odczyt niezależnie od czasu konwersji DS18B20. Propozycja UI to krótkie naciśnięcie przełączające stan w MANUAL i długie przywracające AUTO. Stan do przełączenia wyznacza kontroler. |
| Pomiar | 4 | Właściciel 1-Wire. Próbuje rozpocząć pomiar co 2 s względem harmonogramu. Konwersja oddaje CPU między odczytami. LPS25HB i ADC pozostają diagnostyką i nie wpływają na wyjście. |

Priorytety są punktami startowymi do pomiaru. Produkcyjna ścieżka nie potrzebuje mutexu aplikacyjnego. Każdy zasób ma właściciela, a producenci przekazują kopie danych. Osobny task od logowania byłby uzasadniony dopiero, gdy pomiary wykażą, że raportowanie zakłóca reakcję. W pierwszej wersji agregujemy metryki i ograniczamy częstość logów.

Jedna ograniczona kolejka FIFO przenosi znaczniki czasu, próbki, błędy i komendy od wielu producentów. Zachowuje kolejność przyjęcia. Kontroler uwzględnia wiek próbki przy odbiorze oraz czeka do kolejnego zdarzenia lub terminu wygaśnięcia. Po wygaśnięciu, jawnej awarii lub przepełnieniu stan bezpieczny to OFF. Przepełnienie sygnalizujemy niezależnie od kolejki przez bit powiadomienia i budzimy kontroler również po skutecznym wstawieniu zdarzenia. Powiadomienie ma znaczenie sygnału do pracy, a kolejka przenosi dane. Po przepełnieniu odrzucamy wpisy z dotychczasowego okresu przeciążenia i ponownie dopuszczamy ON dopiero po świeżym poprawnym pomiarze. Wymuszone OFF anuluje ręczne ON. Granicę odrzucania zdarzeń i wyścig z producentami sprawdzimy osobno. Każde odrzucenie liczymy. Ścieżka decyzji korzysta z czasu monotonicznego, a zgłoszenie z ISR należy do oddzielnego eksperymentu.

### Przepływ zdarzeń

```mermaid
flowchart LR
    S["Pomiar, priorytet 4"] -->|próbka lub błąd| Q["FIFO, 8 wpisów"]
    B["Przycisk, priorytet 5"] -->|komenda| Q
    Q --> C["Kontroler, priorytet 6"]
    S -. sygnał pracy lub przepełnienia .-> C
    B -. sygnał pracy lub przepełnienia .-> C
    C --> L["GPIO LED"]
```

AUTO i MANUAL to tryby sterowania. Ważność próbki jest oddzielnym stanem w obu trybach. Restart ustawia AUTO, nieważną próbkę i OFF. Awaria lub wygaśnięcie unieważniają próbkę i wymuszają OFF. Kolejny poprawny pomiar przywraca ważność. W AUTO obowiązują progi, a w MANUAL po awarii pozostaje OFF do nowej komendy.

## Implementacja i kryteria akceptacji

1. Czysta biblioteka C w `shared/controller` z czasem podawanym z zewnątrz, jednym stanem i jawnym wynikiem akceptacji komendy. Testy hostowe obejmą granice 24/26°C, histerezę w obu kierunkach, 4999/5000 ms, błędne i spóźnione pomiary, priorytet bezpieczeństwa nad komendą, powrót AUTO/MANUAL, nieważną konfigurację i restart. Proponowany zakres progów to zakres pracy DS18B20 od −55°C do +125°C, z dolnym progiem ściśle poniżej górnego.
2. Integracja ESP-IDF. Build obu konfiguracji, a na płytce potwierdzenie tej samej logiki przy realnym pomiarze i zaniku czujnika. LED ma być OFF przy uruchomieniu i po utracie ważności. Wyniki z testów hostowych zapiszemy niezależnie od prób sprzętowych.
3. Izolowane eksperymenty wybierane przy uruchamianiu obrazu laboratoryjnego. Zapiszemy oczekiwania, wynik, konfigurację i ograniczenia. Kod ćwiczeń powstanie bez zależności od niego w kontrolerze.
4. Instrumentacja i testy. Zapiszemy okres i opóźnienie pod obciążeniem, minima stosu i heap, zachowanie przepełnienia i watchdog. Potwierdzimy wyniki na sprzęcie przed zamknięciem etapu. Dopuszczalne opóźnienia i marginesy ocenimy na podstawie scenariusza i pomiarów.

## Eksperymenty

| Eksperyment | Mechanizm i obserwacja |
| --- | --- |
| ISR → task | GPIO ISR przekazuje krótkie zdarzenie wywołaniem `FromISR`. Zadanie wykonuje debounce. Sprawdź skutek żądania przełączenia zadania, zmierz czas od ISR i porównaj z pollingiem. |
| Task notifications | Jeden producent budzi jedno zadanie. Porównaj liczenie i scalanie sygnałów, żadnego payloadu nie przenosimy tą drogą w kontrolerze. |
| Inwersja priorytetów | Trzy zadania i krótka, ograniczona sekcja krytyczna. Porównaj semafor binarny i mutex z dziedziczeniem priorytetu. Mutex ma tu sens ze względu na wspólny zasób i jawnego właściciela. |
| Przepełnienie | Wywołaj kontrolowaną serię zdarzeń. Sprawdź licznik odrzuceń, OFF, odrzucenie zaległych zdarzeń i odzyskanie po świeżej próbce. |
| Watchdog | Zasubskrybuj dedykowane zadanie w TWDT i w ograniczonej próbie pomiń jego potwierdzenie pracy, nadal pozwalając na działanie innych zadań. Obserwuj raport lub restart zależnie od konfiguracji. Wyraźnie odróżnij TWDT od IWDT. Wykonaj próbę bez aktywnego debuggera. |

## Arkusz pomiarowy

Zapisz wersję obrazu, taktowanie/tick, poziom logowania, scenariusz, czas trwania i liczbę próbek. Odczyt opóźnienia wewnętrznego odróżnij od pomiaru elektrycznego na pinach.

| Metryka | Jednostka | Bez obciążenia | Pod obciążeniem | Warunki / dowód |
| --- | --- | --- | --- | --- |
| Odstęp start–start pomiaru, min / mediana / max | ms | | | |
| Od próbki lub komendy do zapisu GPIO, p50 / p95 / max | µs | | | |
| Od terminu wygaśnięcia próbki do OFF, max | µs | | | |
| Długość kolejki maks. / zdarzenia odrzucone | wpisy | | | |
| Najmniejszy wolny stos każdego zadania | B | | | |
| Wolna pamięć i minimum wolnego heap | B | | | |
| Oczekiwanie zadania wysokiego priorytetu przy semaforze / mutexie | µs | | | |
| Od opuszczenia potwierdzenia do alarmu TWDT | ms | | | |

Czas mierzymy przez `esp_timer_get_time()`, stos przez `uxTaskGetStackHighWaterMark()` w bajtach dla ESP-IDF na ESP32-C6, heap przez funkcje `heap_caps_*` z odnotowaną maską pamięci. Przez cały pomiar utrzymujemy opisany poziom logowania, ponieważ UART może wpływać na wynik.

[FreeRTOS na ESP32-C6](https://docs.espressif.com/projects/esp-idf/en/v5.5.6/esp32c6/api-reference/system/freertos.html) · [ESP Timer](https://docs.espressif.com/projects/esp-idf/en/v5.5.6/esp32c6/api-reference/system/esp_timer.html) · [Pamięć](https://docs.espressif.com/projects/esp-idf/en/v5.5.6/esp32c6/api-reference/system/mem_alloc.html) · [Watchdog](https://docs.espressif.com/projects/esp-idf/en/v5.5.6/esp32c6/api-reference/system/wdts.html)

## Pytania do obrony projektu

1. Dlaczego tylko kontroler może zapisać GPIO LED i którą klasę wyścigów to eliminuje?
2. Dlaczego payload trafia do FIFO, a sygnał przepełnienia do powiadomienia? Co się stanie, gdy błąd czujnika nadejdzie przy pełnej kolejce?
3. Jak na jednym rdzeniu powstaje inwersja priorytetów i czemu semafor binarny nie daje tego samego zachowania co mutex?
4. Jak oddzielić czas konwersji czujnika, oczekiwanie w kolejce, opóźnienie planisty i reakcję GPIO? Jak wynik zmieni logowanie?
5. Co potwierdza TWDT, gdy zadanie regularnie zgłasza postęp, ale używa przeterminowanych pomiarów?


## Wynik testów hostowych

Kompilator systemowy C w trybie C11 z `-Wall -Wextra -Werror -pedantic`. Pięć grup testów przeszło. Próby zbadały m.in. histerezę, wygaśnięcie próbki, ręczne komendy, błąd czujnika, odzyskanie pomiaru i restart. Testy hostowe nie weryfikują GPIO, RTOS ani czasów sprzętowych.

```bash
cc -std=c11 -Wall -Wextra -Werror -pedantic -Ishared/controller \
  shared/controller/controller.c shared/controller/tests/test_controller.c \
  -o /tmp/openroom-controller-tests
/tmp/openroom-controller-tests
```

## Wybór wariantu i procedura prób

W katalogu `firmware/esp-idf` użyj `idf.py menuconfig` i otwórz menu **OpenRoom Node**. Domyślny obraz uruchamia laboratoria etapu 1. Włącz **Start local controller instead of stage 1 labs**, aby uruchomić etap 2. Ustaw **RTOS experiment** na 0 do zwykłej pracy. Po zmianie konfiguracji wykonaj `idf.py build`. Instalacja obrazu na płytce i wyniki pozostają oddzielnymi próbami.

| Wartość | Przebieg i oczekiwana obserwacja |
| --- | --- |
| 0 | DS18B20 i przycisk publikują do FIFO o ośmiu pozycjach. Krótkie naciśnięcie jest rozliczane przy puszczeniu i przełącza wyjście w MANUAL przy ważnej próbce. Przytrzymanie przez co najmniej sekundę i puszczenie przywraca AUTO. Odłączony czujnik lub wygaśnięcie ostatniej poprawnej próbki wymuszają OFF. |
| 1 | Naciśnij i przytrzymaj przycisk. ISR wysyła znacznik czasu i żąda przełączenia zadania przy wybudzeniu odbiorcy. Log oddziela opóźnienie ISR → task od warunku stabilizacji. |
| 2 | Porównaj log dwóch serii. Trzy sygnały zliczające zachowują licznik 3. Dwa identyczne bity i jeden drugi bit dają maskę `0x3`. |
| 3 | Zapisz opóźnienia zadania wysokiego przy semaforze binarnym oraz mutexie. Log wskazuje także, czy zadanie o średnim priorytecie zdążyło zakończyć pracę przed przejęciem zasobu. |
| 4 | Przy sprawnym DS18B20 pierwsza próbka uruchamia pojedynczą próbę przeciążenia. Kod włącza LED w MANUAL, zapełnia FIFO i wysyła jeszcze jedno zdarzenie. Oczekiwane są OFF, odrzucenie zaległości i wzrost licznika odrzuceń. Kolejna próbka przywraca ważność, a MANUAL pozostaje OFF do nowej komendy. |
| 5 | TWDT nadzoruje zadanie próby przez 2 s. Zadanie oddaje CPU na 3 s i nie potwierdza pracy. Odczytaj raport alarmu z UART. W tym wariancie ustawiono raport bez paniki. Po próbie wgraj ponownie obraz z wartością 0. |

### Pliki do przeglądu

- `shared/controller/controller.c` i `shared/controller/tests/test_controller.c` — reguły, granice czasu i testy hostowe.
- `firmware/esp-idf/main/local_controller.c` — publikowanie, okres pomiaru, debounce, właściciel GPIO, bezpieczne opróżnienie FIFO i metryki.
- `firmware/esp-idf/main/rtos_experiments.c` — osobne eksperymenty ISR, powiadomienia, inwersja i watchdog.
- `firmware/esp-idf/main/Kconfig.projbuild` — wybór trybu i eksperymentu. Eksperyment 4 używa rzeczywistej kolejki kontrolera.

Logi zawierają punkty pomiarowe, z których można obliczyć rozkład opóźnień. Dla zbierania okresu i opóźnienia zwiększ częstotliwość raportów tylko na czas próby i zapisz tę zmianę w warunkach. Limity uzyskane z logów opisują próbę, a sprzętowe zbocze LED nadal wymaga osobnego pomiaru.

Kompilacja ESP-IDF v5.5.6 przeszła dla trybu laboratoriów etapu 1 i zwykłego kontrolera etapu 2. Warianty eksperymentalne i pomiary na płytce wymagają wykonania.
