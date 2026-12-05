# Test 11d: yoRadio na Pico 2 W – funkcje bez ekranu (sieci Wi-Fi, lista stacji, telnet)

Cel etapu 11d (projekt.md, „Etap 11 – podział”): pozostałe funkcje yoRadio, które działają bez ekranu.

Decyzje (2026-11-30):

- **Data i godzina w yoRadio: bez zmian.** Oryginalny yoRadio bez wyświetlacza (`DSP_DUMMY`) nie przepisuje czasu
  z zegara systemowego, więc na stronie i w `##SYS.DATE#` jest 1900. Sprawdzimy przy etapie z ekranem.
  W tym teście sprawdzamy tylko, że sam NTP działa (linia `[pico_compat] NTP: czas ustawiony …`).
- **Pogoda:** bez ekranu wyłączona w yoRadio – odłożona do etapu z ekranem.

## Przygotowanie

W katalogu `YORADIO_PICO2W`:

```bash
pio run -e pico2w_200mhz -t upload
```

```bash
pio device monitor -f time
```

Strona: `http://<adres IP z logu>/`. Nie używaj teraz `uploadfs` (kasuje zapisane sieci Wi-Fi i listę stacji).

## Kroki

### 1. Czas z internetu (NTP)

- W logu po starcie: `[pico_compat] NTP: czas ustawiony po … ms: RRRR-MM-DD gg:mm:ss (TZ=…)` – poprawna data
  i godzina polska.

### 2. Sieci Wi-Fi (strona ustawień)

- Lista sieci: zapisana sieć widoczna.
- Dodaj drugą sieć (np. hotspot z telefonu), zapisz. Po restarcie radio łączy się z jedną z nich.
- Opcjonalnie: wyłącz sieć domową na chwilę albo przenieś się poza zasięg – czy radio przechodzi na drugą sieć.

### 3. Lista stacji (strona)

- Edycja listy na stronie: zmień nazwę jednej stacji, dodaj nową stację, usuń jedną, zapisz.
- Po zapisie: lista na stronie i w radiu jest nowa, wybór stacji gra właściwą stację.
- Restart (odłącz USB): lista zostaje.
- Import / upload listy z pliku (np. Twoja „bank 15 polish”) – lista się wczytuje, stacje grają.
- Ważne: w trakcie zapisu listy **nie odłączaj zasilania** – wcześniej (11b) po zawieszeniu w trakcie zapisu
  lista była pusta (pusty indeks).

### 4. Telnet

- Na stronie ustawień włącz telnet (jeśli wyłączony).
- Z komputera:

  ```bash
  telnet <adres IP Pico>
  ```

- Polecenia (wpisz i Enter): `info`, `list`, `vol`, `vol+`, `vol-`, `next`, `prev`, `stop`, `play`, `wifi`,
  `version`. Każde powinno zadziałać jak na stronie i wypisać odpowiedź.
- **Nie** wpisuj `reset` (przywraca ustawienia fabryczne).
- Dwa połączenia telnet naraz + strona: radio dalej gra bez przerw.

## Co przysłać

- Log z monitora (od startu, z blokiem „log od startu programu”).
- Dla każdego punktu 1–4: OK / nie działa (i co się stało).
- Jeśli coś się zawiesi: linie `[hangmon]` i czy terminal całkiem zamilkł.
