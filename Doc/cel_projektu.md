# Cel projektu

Przeniesienie (przepisanie) funkcjonalności yoRadio z ESP32-S3 na **Raspberry Pi Pico 2 W**
(RP2350 z modułem Wi-Fi CYW43439).

## Punkt wyjścia

Katalog `YORADIO_ESP32-S3-Touch-LCD-1.54` zawiera działającą wersję referencyjną yoRadio 0.8.8
na płytce Waveshare ESP32-S3-Touch-LCD-1.54:

- ekran ST7789 240x240 (SPI),
- dotyk CST816 (I2C),
- kodek audio ES8311 (I2S + I2C),
- karta microSD (SDMMC),
- interfejs WWW, MQTT, OTA.

## Cel docelowy

Radio internetowe na Pico 2 W z możliwie pełną funkcjonalnością wersji ESP32.

## Zasady

- Wersja ESP32 jest wzorcem i nie jest modyfikowana.
- Ustalenia zapisujemy w pliku `projekt.md`.
