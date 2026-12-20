# MDV2Supla
Most pomiędzy klimatyzatorem MDV (Midea) a Supla

Rozwojowa wersja pośrednika opartego na ESP32 pomiędzy klimatyzatorem MDV wyposażonym w fabryczny dongiel WiFi, a serwerem Supla.
Wygenerowano przy pomocy AI Claude

## Konfiguracja i kompilacja

1. Ustaw stały adres IP klimatyzatora lub zarezerwuj adres w DHCP.
2. Skopiuj `secrets.h.example` do `secrets.h`. Wpisz adres IP, port, identyfikator urządzenia oraz token i klucz z msmart-ng. Token musi mieć 128 znaków HEX, a klucz 64 znaki HEX. Pomiń spacje i prefiks `0x`. Plik `secrets.h` jest ignorowany przez Git.
3. W Arduino IDE wybierz płytkę Seeed Studio XIAO ESP32-C6 i schemat partycji **Huge APP**. Do kompilacji użyto Arduino-ESP32 3.3.12 i biblioteki SuplaDevice 26.12.0.

Z zainstalowanymi zależnościami można też skompilować projekt z katalogu repozytorium poleceniem

```sh
arduino-cli compile --fqbn esp32:esp32:XIAO_ESP32C6:PartitionScheme=huge_app .
```

## Testy na komputerze

Testy ramek, konwersji nastaw, czasu oczekiwania i danych HEX działają bez Arduino i bez pliku `secrets.h`.

```sh
g++ -std=c++11 -Wall -Wextra -Werror -I. tests/test_ac.cpp MideaAc.cpp -o /tmp/mdv-test
/tmp/mdv-test
```
