# Rejestr decyzji technicznych

Status prac i dowody zamknięcia zadań są w [roadmapie](../../ROADMAP.md).

| Decyzja | Uzasadnienie i konsekwencje |
| --- | --- |
| ESP-IDF `v5.5.6` dla etapów 1–4 | Uzgodniony punkt odniesienia dla aplikacji bazowej. Każdy późniejszy wariant przypina zgodny zestaw SDK osobno. [Instrukcja środowiska](../stage-0.md#przygotowanie-esp-idf-na-ubuntu) |
| Monorepo z niezależnymi aplikacjami i wspólnym kontrolerem w C | Wspólne reguły działają w testach hostowych bez RTOS i SDK. Aplikacje odpowiadają za sterowniki i protokoły. [Struktura](repository.md) |
| Histereza 24/26°C i pierwszeństwo stanu bezpiecznego | Domyślne progi ograniczają przełączanie przy wahaniach temperatury. Błąd lub wygaśnięcie pomiaru wymusza OFF także w MANUAL. [Reguły kontrolera](controller.md) |
| Przydział GPIO dla DevKitC-1 v1.2 | Zatwierdzono przypisanie sygnałów. Zasilanie modułów i wartości elementów zależą od ich fizycznej identyfikacji. [Połączenia](../../hardware/wiring.md) |
| Radio 802.15.4 przed uruchomieniem Thread | SONOFF Dongle-LMG21 jest kandydatem do kolejnych prób Thread i Zigbee na osobnych firmware. Dobór hosta i zgodność wersji zweryfikujemy na początku etapu 5 przed zakupem. [Firmware producenta](https://dongle.sonoff.tech/guide/dongle-lmg21/supported_firmware/) |
