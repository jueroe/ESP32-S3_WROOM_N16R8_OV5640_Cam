# ESP32-S3 WROOM N16R8 – WLAN-Webcam mit OV5640

Firmware für das ESP32-S3-WROOM-1-N16R8-Kameraboard (Freenove FNK0085, auch als
„ESP32-S3-CAM“ verkauft) mit OV5640. Die Kamera liefert **1920 × 1080 bei 10
Bildern/s** als MJPEG-Stream im Browser, die Einstellungen liegen hinter dem
**Zahnrad** auf der Kameraseite. Der Sensor läuft nur, solange jemand zusieht –
das ist der wichtigste Hebel gegen die Erwärmung.

## Hardware

| | |
|---|---|
| Modul | ESP32-S3-WROOM-1 N16R8 (16 MB Flash, 8 MB OPI-PSRAM) |
| Sensor | OV5640 am 8-Bit-Parallelbus (DVP) |
| USB rechts | USB-UART-Brücke CH343 → **COM22**, Flashen und Monitor |
| USB links | USB-Serial/JTAG des ESP32-S3 → COM21 (nur Konsole) |
| Kühlung | Kupferfolie auf der Sensorbeschichtung, ragt aus dem Gehäuse |

Flashen und Monitor laufen über den **rechten** USB-C-Anschluss: dort sitzt die
CH343-Brücke, deren DTR/RTS an EN/BOOT hängen und den Download-Modus zuverlässig
auslösen. Der native USB-Serial/JTAG-Anschluss links nimmt auf diesem PC kein
esptool-Sync an (esptool 5.x unter Windows), liefert aber die Konsolenausgabe
als Zweitkanal (`CONFIG_ESP_CONSOLE_SECONDARY_USB_SERIAL_JTAG`).

Die Kamerapins stehen in [main/board.h](./main/board.h) – nur dieser Block muss
für eine andere Platine angepasst werden:

| Signal | GPIO | Signal | GPIO |
|---|---|---|---|
| XCLK | 15 | D7 | 16 |
| SCCB SDA | 4 | D6 | 17 |
| SCCB SCL | 5 | D5 | 18 |
| VSYNC | 6 | D4 | 12 |
| HREF | 7 | D3 | 10 |
| PCLK | 13 | D2 | 8 |
| PWDN | – | D1 | 9 |
| RESET | – | D0 | 11 |

## Bauen und flashen

ESP-IDF 6.1 ist installiert (`C:\esp\v6.1\esp-idf`); das Projekt bringt den
Wrapper `idf.cmd` mit, weil die PowerShell das IDF-Profil auf diesem PC nicht
lädt:

```powershell
.\idf build
.\idf -p COM22 flash monitor
```

Der Monitor zeigt die Konsolenausgabe über die CH343-Brücke. Klemmt der Download
doch einmal, hilft **BOOT halten, EN tippen, BOOT loslassen**.

Nach einer Änderung der Pins in `main/board.h` lohnt der Selbsttest: in
[main/main.c](./main/main.c) `APP_CAMERA_SELFTEST` auf `1` setzen – dann
initialisiert das Gerät die Kamera beim Start einmal, loggt
`self test: 1920x1080 JPEG, … bytes` und schaltet sie wieder ab.

## Erste Einrichtung

1. Ohne gespeicherte WLAN-Daten öffnet das Board den Einrichtungs-Zugangspunkt
   `ESP32-Cam-XXXX` (Passwort `esp32cam`, Name und Passwort stehen in
   `main/netcfg_defaults.h`).
2. Mit dem Handy verbinden, `http://192.168.4.1/` öffnen (der Captive-Portal-DNS
   leitet jeden Namen dorthin).
3. Zahnrad → WLAN aus der Liste wählen, Passwort eingeben, speichern – das Gerät
   startet neu und meldet sich im Heimnetz an.

Wer die Zugangsdaten lieber fest einbauen will:

```powershell
Copy-Item main\netcfg_defaults.example.h main\netcfg_defaults.h
```

`main/netcfg_defaults.h` ist in `.gitignore` und wird beim Bauen automatisch
eingebunden; ohne die Datei gelten die Standardwerte (leeres WLAN → Access
Point).

Im Heimnetz ist das Gerät unter `http://<name>.local/` (mDNS) und über die im
Router angezeigte IP erreichbar. Der Name vor `.local` lässt sich im Zahnrad-Menü
unter „Netzwerkname für .local" ändern (Buchstaben, Ziffern, Bindestrich;
leer = aus dem Gerätenamen ableiten). Eine Änderung startet das Gerät neu.

## Hinter einem Reverse Proxy / unter einem Unterpfad

Alle ausgelieferten Seiten verwenden ausschließlich **relative** Verweise
(`stream?t=…`, `api/status`, `config`, `config/save`, `./`, `../`), ohne
führenden Schrägstrich, ohne Host und ohne Port. Die Kamera kann daher unter
einem beliebigen Unterpfad hängen, ohne dass in der Firmware etwas eingestellt
werden muss — auch `location.hostname`/`location.origin` werden im JavaScript
nicht benutzt.

Die Endpunkte des Geräts selbst bleiben `/stream`, `/capture`, `/api/status`,
`/config`, `/config/scan`, `/config/save` und `/config/cancel`.

Beispiel nginx:

```nginx
location /cams/kamera1/ {
    proxy_pass              http://192.168.123.189/;   # Schrägstrich am Ende!
    proxy_http_version      1.1;
    proxy_set_header        Host $host;
    proxy_buffering         off;      # MJPEG nicht puffern
    proxy_read_timeout      3600s;
    proxy_set_header        Connection "";
}
```

Beispiel Caddy (so auf einem Raspberry Pi im Einsatz, von außen über DynDNS
getestet). `handle_path` schneidet das Präfix ab, `flush_interval -1` schaltet
das Puffern für den Stream ab; TLS macht Caddy selbst:

```caddy
kamera.example.org {
    handle_path /cams/kamera1/* {
        reverse_proxy 192.168.123.189:80 {
            flush_interval -1
        }
    }
}
```

Zwei Bedingungen muss der Proxy einhalten:

* **Unterpfad mit Schrägstrich am Ende** (`/cams/kamera1/`) und `proxy_pass`
  ebenfalls mit Schrägstrich, damit das Präfix abgeschnitten wird. Relative
  Verweise werden vom Browser gegen die eigene Adresse aufgelöst; deshalb muss
  der Pfad *hinter* dem Präfix erhalten bleiben.
* **Kein Puffern** für den Stream, sonst kommt das Bild in Blöcken.

Weiterleitungen sind ebenfalls relativ: `/config/scan` antwortet mit
`Location: ../config`, Abbrechen mit `Location: ../`. Damit stimmt die
Navigation auch hinter dem Proxy.


## Bedienung

* **`/`** – Kameraseite: Livebild, Statuszeile, Zahnrad oben rechts.
  Ein Fingertipp aufs Bild schaltet Vollbild ein und aus (`Esc` am PC).
  Das Bild ist ein `<img>` mit MJPEG-Stream; wird der Tab geschlossen oder
  versteckt, endet die Verbindung und die Kamera schaltet ab.
* **`/config`** – Einstellungen: Gerätename, Netzwerkname (mDNS), WLAN,
  Auflösung, JPEG-Qualität, Bilder/s, Spiegeln, Helligkeit/Kontrast/Sättigung,
  Abschaltzeit und die Beleuchtung.
* **`/capture`** – Einzelbild als JPEG.
* **`/api/status`** – JSON mit IP, RSSI, Laufzeit, Chip-Temperatur, Heap und
  Kamerazustand.

### Wärmemanagement

* Die Kamera wird erst beim ersten Zugriff auf `/stream` oder `/capture`
  eingeschaltet (`camera_acquire()`), nicht beim Booten.
* Nach der eingestellten Zeit ohne Betrachter (Standard 10 s, `0` = nie) wird
  der Treiber komplett abgeschaltet: XCLK und DMA stoppen, Frame-Buffer wird
  freigegeben (`camera_tick()` → `esp_camera_deinit()`).
* Ein Frame-Buffer pro Zuschauer nicht nötig: zwei Frame-Buffer
  (`CAMERA_FRAME_BUFFERS` in `camera.c`), `CAMERA_GRAB_LATEST` – damit können
  PC und Handy gleichzeitig schauen. Solange die Kamera eingeschaltet ist,
  nimmt der Sensor dafür kontinuierlich auf; nach der Abschaltzeit ist er
  komplett aus.
* Die Chip-Temperatur steht auf der Konfigurationsseite und in
  `/api/status` (`temp_c`), damit sich die Wirkung der Kupferfolie prüfen lässt.

### Beleuchtung (optional)

Eine LED-Beleuchtung an `BOARD_LAMP_GPIO` (Standard **GPIO21**) leuchtet genau
solange der Sensor läuft: an beim ersten Betrachter, aus mit der Abschaltung.
Geschaltet wird über einen Low-Side-Darlington:

```
GPIO21 --[1 kΩ]-- B   TIP120 / BD681 / ULN2003-Kanal
                C ---- Kathode der LED-Kette
                E ---- GND (gemeinsam mit dem ESP32)
Anode LED-Kette ---- +5 V / +12 V
B --[10 kΩ]-- GND     hält die Lampe im Reset dunkel (Pin ist dann hochohmig)
```

Ein- und ausschalten lässt sie sich im Zahnrad-Menü („Beleuchtung an GPIO21
einschalten, solange der Sensor läuft"), der Zustand steht als
`lamp.on` in `/api/status` und als „· Licht an" auf der Kameraseite.
`BOARD_LAMP_GPIO` auf `-1` setzen entfernt die Funktion samt Schalter.

Beim TIP121/BD681 genügt der Basis-Vorwiderstand (1 kΩ), ein zusätzlicher
Pull-down ist nicht nötig: der Darling­ton hat 7 kΩ Basis-Emitter integriert.
Praxistest mit einer 1-W-Samsung-LM301 an 5 V über 3,3 Ω: Lampe an beim ersten
Betrachter, aus mit der Abschaltung, `lamp.on` im Status passt dazu.

**Stromversorgung:** Ein USB-Port des PCs reicht dafür nicht. WLAN-Sendespitzen
(~340 mA) plus 1 W LED (~200 mA) plus Kamera lassen die 5-V-Schiene einbrechen;
das äußert sich als leichtes Flackern der LED und im schlimmsten Fall als
`ESP_RST_BROWNOUT`. Mit einem **1-A-Netzteil an 5 V** (nicht am PC-USB) ist es
flackerfrei. Der gemeinsame GND von Versorgung, LED-Kette und ESP32 bleibt
Pflicht.

### Funkstrecke – worauf es bei diesem Board ankommt

Ein 1920×1080-JPEG ist rund 130 KB groß, bei 10 Bildern/s also ~1,3 MB/s. Das
geht auf 2,4 GHz nur mit einer sauberen Strecke. Drei Dinge waren dafür nötig
und sind in `wifi.c` bzw. am Aufbau festgehalten:

* **Kein Modem-Sleep**: `esp_wifi_set_ps(WIFI_PS_NONE)` nach dem Verbinden.
  Mit dem Standard-Sparmodus bricht der Durchsatz auf wenige KB/s ein.
* **Sendeleistung auf 11 dBm** (`WIFI_MAX_TX_POWER_QUARTER_DBM` in `wifi.c`,
  vorher 20 dBm): Die PCB-Antenne sitzt direkt unter dem Kameramodul; bei
  Volllast verzerrt der PA an der Fehlanpassung, der Router fällt auf niedrige
  Raten zurück und es kommen trotz gutem RSSI nur Bruchteile an.
* **Kupferfolie nicht parallel zur Antenne**: Die Kühlfolie muss aus der
  Antennenebene herausgebogen werden. Parallel liegend kostete sie Faktor 10
  Durchsatz (12 KB/s statt 120 KB/s).
* **Kein Nagle**: `TCP_NODELAY` auf dem Stream-Socket, und Randzeile +
  Teilheader gehen als *ein* Write raus. Sonst wartet jedes Frame auf die
  Bestätigung der kleinen Writes — bei 720p bringt das 135 → 270 KB/s.

Der Link lässt sich im Log prüfen: `wifi: link "…": channel 6 (+1), bgn,
RSSI -63 dBm, power save 0 (ESP_OK), TX power 11.00 dBm`. Bleibt der Durchsatz
trotzdem niedrig, zuerst 1280×720 oder eine höhere JPEG-Qualität (kleinere
Dateien) einstellen.

## Aufbau

```
main/
  main.c        Start: NVS, WLAN oder Access Point, Webserver, Idle-Tick
  camera.c/.h   OV5640 ein-/ausschalten, Framebuffer, Sensoreinstellungen
  lamp.c/.h     Beleuchtung an BOARD_LAMP_GPIO, folgt dem Sensor
  webserver.c   Seiten, MJPEG-Stream, Snapshot, Konfiguration, JSON
  webui.c       HTML/CSS/JavaScript der beiden Seiten
  netcfg.c/.h   Einstellungen in NVS (Namespace "cam")
  wifi.c/.h     Station, Scan, Access Point
  discovery.c   mDNS (<name>.local)
  portal.c      Captive-Portal-DNS für den Access Point
  thermal.c     Chip-Temperatursensor
  board.h       Kamerapins dieser Platine
```

`partitions.csv` legt eine 4-MB-Application ohne OTA-Slot an (geflasht wird über
USB); die restlichen 12 MB Flash bleiben frei.
