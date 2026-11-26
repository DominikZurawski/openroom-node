# Specyfikacja kontrolera

Reguły sterowania uzgodnione w etapie 0. Dopuszczalny zakres konfiguracji progów pozostaje do ustalenia. Kontroler przyjmuje dane o pomiarach i polecenia sterowania, a zwraca żądany stan wyjścia. Aplikacja odpowiada za odczyt czujnika, obsługę czasu, ustawienie fizycznego wyjścia, zapis konfiguracji i komunikację.

| Obszar | Reguła |
| --- | --- |
| AUTO | Sterowanie diodą LED na podstawie temperatury DS18B20 w °C. Przy temperaturze ≥ 26°C ustaw ON. Przy temperaturze ≤ 24°C ustaw OFF. Pomiędzy progami zachowaj dotychczasowy stan AUTO. Progi są wartościami domyślnymi do demonstracji. |
| MANUAL | Jawna komenda ustawiająca tryb ręczny zawiera żądany stan ON/OFF. Pomiary nie zmieniają żądanego stanu, ale ich ważność nadal warunkuje możliwość ustawienia ON. |
| Ważność pomiaru | Próbka musi pochodzić z udanej konwersji i przejść weryfikację CRC oraz zakresu. Aplikacja używa czasu monotonicznego i przekazuje wiek próbki. Proponowany okres próbkowania to 2 s, a próbka wygasa przy wieku ≥ 5 s. Jawny błąd odczytu unieważnia poprzednią próbkę od razu. |
| Stan bezpieczny | Brak ważnej próbki wymusza OFF w obu trybach. Awaria anuluje ręczne ON. Po poprawnym pomiarze AUTO wznawia sterowanie od OFF, a MANUAL pozostaje OFF do nowej komendy. MANUAL ON podczas awarii jest odrzucane. |
| Restart | Start w AUTO z wyjściem OFF. Pierwszy poprawny pomiar może zmienić wyjście. Gdy pojawi się trwała konfiguracja, odtwarzamy tylko zweryfikowane progi, z powrotem do domyślnych przy błędzie. |
| Priorytet komend | Stan bezpieczny ma najwyższy priorytet. Lokalny przycisk i zaakceptowane komendy zdalne trafiają do jednego uporządkowanego strumienia zdarzeń. Wygrywa ostatnia przyjęta poprawna komenda, według kolejności przetworzenia przez właściciela stanu. Samo polecenie ON/OFF w AUTO jest odrzucane. Po powrocie z MANUAL do AUTO zastosuj regułę progów do aktualnej próbki, zaczynając od OFF. |
| Błędna konfiguracja | Odrzuć nieprawidłowe dane i zachowaj poprzednią konfigurację. Progi muszą być skończone i mieścić się w uzgodnionym zakresie, a próg dolny musi być niższy od górnego. |

Docelowo reguły powstaną w `shared/controller` jako biblioteka C niezależna od sprzętu, RTOS i protokołów. Do testów hostowych wystarczą dane wejściowe oraz oczekiwane wyniki. Planowane przypadki obejmują przejścia przez oba progi, oscylacje między progami, granice progów, zmianę trybu, restart, błędny lub nieaktualny pomiar oraz odzyskanie poprawnego pomiaru. Interfejs C zostanie określony przy pierwszej implementacji.
