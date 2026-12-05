# Test 11b: pierwsze uruchomienie yoRadio na Pico 2 W (start, Wi-Fi, strona, ustawienia)

Cel etapu 11b (projekt.md, „Etap 11 – podział”): yoRadio startuje na Pico 2 W, łączy się z Wi-Fi (albo uruchamia
tryb AP), strona się otwiera, ustawienia zapisują się i zostają po restarcie. Radio (granie stacji) to etap 11c,
ale jeśli zagra już teraz – tym lepiej, zanotuj to.

## Sprzęt

- Raspberry Pi Pico 2 W, MAX98357A jak w etapach 07b/08: BCLK GPIO6, LRC GPIO7, DIN GPIO8.
- Bez ekranu, dotyku, przycisków i karty SD (na razie wyłączone w `myoptions.h`).

## Co jest na płytce po wgraniu

- Strona yoRadio z `data/www` (pliki `.gz`).
- `data/data/playlist.csv` – **Twoja lista stacji z wersji ESP32** (skopiowana razem z projektem).
- Brak `data/data/wifi.csv` – przy pierwszym starcie yoRadio nie zna żadnej sieci i uruchamia **tryb AP**.

## Kroki

W katalogu `YORADIO_PICO2W`:

1. **Obraz plików** (strona i lista stacji), raz na początku:

   ```bash
   pio run -t uploadfs
   ```

2. **Program:**

   ```bash
   pio run -t upload
   ```

3. **Monitor** – zostaw włączony przez cały test:

   ```bash
   pio device monitor
   ```

4. **Pierwszy start – tryb AP.** W logu powinno być „Running in AP mode”.
   - Na telefonie lub komputerze połącz się z siecią **yoRadioAP**, hasło **12345987**.
   - Otwórz **http://192.168.4.1/**.
   - Wpisz swoją sieć Wi-Fi (nazwa i hasło) i zapisz. yoRadio uruchomi się ponownie.

5. **Start z Wi-Fi.** W logu powinno być połączenie z Twoją siecią i adres IP.
   - Otwórz w przeglądarce **http://<adres IP z logu>/** (mDNS „.local” jeszcze nie działa – adres IP).
   - Strona odtwarzacza powinna się załadować i łączyć przez WebSocket (zmienia się stan na stronie).

6. **Ustawienia.** Na stronie ustawień zmień 2–3 rzeczy, które łatwo sprawdzić, np. głośność, strefę czasową,
   włączenie telnetu. Zapisz.

7. **Restart.** Zrestartuj Pico (odłącz USB na kilka sekund albo przycisk restartu na stronie).
   - Po starcie: Pico samo łączy się z Twoją siecią (bez trybu AP).
   - Zmienione ustawienia są zachowane.

8. **Opcjonalnie radio:** wybierz stację z listy na stronie. Jeśli gra – zanotuj; jeśli nie – to zadanie 11c.

## Co przysłać

- **Cały log z monitora od startu** (szczególnie pierwszy start w trybie AP i start po zapisaniu Wi-Fi).
- Czy strona się otworzyła (w trybie AP i potem pod adresem IP) i czy WebSocket działa.
- Które ustawienia zmieniłeś i czy zostały po restarcie.
- Jeśli coś się zawiesi: co było ostatnie w logu i czy przestało odpowiadać całe Pico (terminal milknie).

## Znane ograniczenia (świadomie, na tym etapie)

- Bez ekranu, dotyku, przycisków, karty SD, IR, MQTT, DLNA, mDNS.
- Strona aktualizacji (OTA) zwraca błąd „OTA wyłączone” – firmware wgrywa się przez USB.
- Charczenie dźwięku w czasie zapisu do flash (upload plików, zapis ustawień) – jak w oryginalnym yoRadio.
