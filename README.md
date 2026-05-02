# BLEBattery – BLE Solar Charger WiFi Bridge

> **Language / Sprache / Taal / Język:**
> [🇬🇧 English](#english) &nbsp;|&nbsp; [🇩🇪 Deutsch](#deutsch) &nbsp;|&nbsp; [🇳🇱 Nederlands](#nederlands) &nbsp;|&nbsp; [🇵🇱 Polski](#polski)

---

## English

### What is this?

Many inexpensive solar charge controllers sold under brands like **SRNE, Renogy, EPsolar, Victron clones** and numerous white-label products communicate exclusively via Bluetooth Low Energy (BLE) using the **Zhijin Power** app (Android/iOS). These devices have no WiFi, no LAN port, and no open API — making them invisible to home-automation systems.

**BLEBattery** turns an **ESP32-C3** (a €2 microcontroller) into a transparent **BLE-to-WiFi bridge**:

```
[Solar Charger] ←BLE→ [ESP32-C3] ←WiFi→ [MQTT Broker / Web Browser]
                                              ↓
                                  ioBroker · Home Assistant · Node-RED · ...
```

The ESP32 acts as a **BLE Man-in-the-Middle (MITM) proxy**: it clones the charger's BLE identity so the original app can still connect, while simultaneously reading all data autonomously via **Modbus RTU over BLE Nordic UART Service (NUS)**.

### Supported Devices

Any solar charge controller that:
- advertises over BLE using the **Nordic UART Service** (NUS, UUID `6E400001-…`)
- speaks **Modbus RTU** over that UART channel
- is controlled by the **Zhijin Power** app

Confirmed working: devices with BLE name prefix **ZJBE-...** and compatible models.

### Features

| Feature | Details |
|---|---|
| BLE MITM Proxy | Transparent relay — original app keeps working |
| Modbus RTU Decoder | Reads voltage, currents, temperature, PV status, load, energy, timers, config |
| Autonomous Polling | No phone required; polls every 10 s (live) / 30 s (settings) |
| MQTT Publishing | All data fields + raw proxy frames to configurable topics |
| Web Dashboard | Dark-themed, auto-refreshing UI with live data and controls |
| Device Control | Main switch, load output, output mode, voltage mode via web or MQTT |
| Timer Display | Shows the 6 load-output time slots + device clock (only active in Output Mode **Timing**) |
| Proxy Mode Toggle | Switch between MITM and standalone mode, stored in NVS |
| Traffic Log | Ring buffer (200 frames), downloadable as `proxy.log`, published via MQTT |
| Multilingual UI | English, German, Dutch, Polish — switchable in the web UI, stored in NVS |

### Hardware

| Component | Recommended | Notes |
|---|---|---|
| Microcontroller | **ESP32-C3 Super Mini** | ~€2, USB-C, very small |
| Power supply | 5 V USB or 3.3 V direct | |
| Enclosure | Optional | IP65 box if outdoor |

No additional hardware needed — the ESP32-C3 has both BLE and WiFi on-chip.

### Quick Start

#### 1. Prerequisites

- [PlatformIO](https://platformio.org/) (VS Code extension or CLI)
- A BLE solar charger compatible with the Zhijin Power app
- An MQTT broker (e.g. Mosquitto, ioBroker built-in, Home Assistant)

#### 2. Clone and configure

```bash
git clone https://github.com/yourname/BLEBattery.git
cd BLEBattery
cp include/user_config.h.example include/user_config.h
```

Edit `include/user_config.h`:

```cpp
#define TARGET_DEVICE_ADDR  "AA:BB:CC:DD:EE:FF"  // your charger's BLE MAC
#define WIFI_SSID           "your-ssid"
#define WIFI_PASS           "your-password"
#define MQTT_BROKER         "192.168.1.x"
#define MQTT_PORT           1883
#define MQTT_USER           "mqtt-user"
#define MQTT_PASS           "mqtt-password"
#define MQTT_CLIENT_ID      "esp32-btcharger"
#define MQTT_TOPIC          "solar/btcharger"
```

> **Finding the MAC address:** Enable BLE scanning on your phone, open the Zhijin Power app, and note the device address shown — or use a BLE scanner app like *nRF Connect*.

#### 3. Build and flash

```bash
# Build
pio run --environment esp32-c3-supermini

# Flash
pio run --environment esp32-c3-supermini --target upload

# Monitor
pio device monitor
```

#### 4. Access the web dashboard

Open `http://<ESP32-IP>` in a browser. The IP address is printed to the serial monitor on boot.

### MQTT Topics

All topics are published under the prefix defined in `MQTT_TOPIC` (default: `solar/btcharger`).

| Topic | Type | Description |
|---|---|---|
| `.../voltage` | float | Battery voltage (V) |
| `.../charge_curr` | float | Charge current (A) |
| `.../discharge_curr` | float | Discharge current (A) |
| `.../temperature` | float | Controller temperature (°C) |
| `.../pv_status` | int | 0 = Day, 1 = Night |
| `.../load_output` | int | 0/1 — Load output state |
| `.../energy_ah` | int | Energy (Ah) |
| `.../main_switch` | int | 0/1 — Main switch state |
| `.../load_ctrl` | int | 0/1 — Load control |
| `.../output_mode` | int | 0=Manual 1=Auto 2=Timing 3=Straight |
| `.../voltage_mode` | int | 0=Auto 1=12V 2=24V 3=36V 4=48V |
| `.../full_voltage` | float | Full charge voltage (V) |
| `.../cutoff_voltage` | float | Cutoff voltage (V) |
| `.../restore_voltage` | float | Restore voltage (V) |
| `.../hw_version` | int | Hardware version |
| `.../fw_version` | int | Firmware version |
| `.../serial_no` | string | Serial number |
| `.../proxy` | string | Raw proxy frame (hex, timestamped) |

### Home Automation Integration

#### ioBroker (MQTT adapter)

1. Install the **MQTT Client** adapter
2. Set broker address, port, user, password
3. All `solar/btcharger/...` topics appear automatically as data points

#### Home Assistant

Add to `configuration.yaml`:

```yaml
mqtt:
  sensor:
    - name: "Solar Voltage"
      state_topic: "solar/btcharger/voltage"
      unit_of_measurement: "V"
    - name: "Solar Charge Current"
      state_topic: "solar/btcharger/charge_curr"
      unit_of_measurement: "A"
    # ... add more as needed
```

#### Node-RED

Use **MQTT-in** nodes subscribed to `solar/btcharger/#` and connect to dashboard gauges, influx DB writes, notifications, etc.

### Adding a Language

1. Open `include/i18n.h`
2. Copy the `TR_EN` struct block, rename it (e.g. `TR_FR`)
3. Translate all string values
4. Add a pointer to the `LANGUAGES[]` array at the bottom of the file
5. Rebuild and flash — the new language appears in the web UI dropdown

### License

MIT — see [LICENSE](LICENSE). Commercial use, modification, and redistribution are permitted.

---

## Deutsch

### Was ist das?

Viele günstige Solarladeregler, die unter verschiedenen Marken (SRNE, Renogy, Epever-Klone und zahllose No-Name-Produkte) vertrieben werden, kommunizieren ausschließlich über Bluetooth Low Energy (BLE) mit der **Zhijin Power** App (Android/iOS). Diese Geräte besitzen kein WLAN, keine LAN-Schnittstelle und keine offene API — für Heimautomatisierungssysteme sind sie damit unsichtbar.

**BLEBattery** verwandelt einen **ESP32-C3** (ein ~2 € günstiger Mikrocontroller) in eine transparente **BLE-zu-WLAN-Brücke**:

```
[Solarladeregler] ←BLE→ [ESP32-C3] ←WLAN→ [MQTT-Broker / Webbrowser]
                                                ↓
                                ioBroker · Home Assistant · Node-RED · ...
```

Der ESP32 agiert als **BLE Man-in-the-Middle (MITM) Proxy**: Er klont die BLE-Identität des Ladereglers, sodass die Original-App weiter funktioniert, während er gleichzeitig alle Daten über **Modbus RTU über den BLE Nordic UART Service (NUS)** eigenständig ausliest.

### Unterstützte Geräte

Alle Solarladeregler, die:
- BLE über den **Nordic UART Service** (NUS, UUID `6E400001-…`) bewerben
- **Modbus RTU** über diesen UART-Kanal sprechen
- von der **Zhijin Power** App gesteuert werden

Bestätigt funktionsfähig: Geräte mit BLE-Namen **ZJBE-...** und kompatible Modelle.

### Funktionen

| Funktion | Details |
|---|---|
| BLE-MITM-Proxy | Transparente Weiterleitung — Original-App bleibt nutzbar |
| Modbus-RTU-Decoder | Liest Spannung, Ströme, Temperatur, PV-Status, Last, Energie, Timer, Konfiguration |
| Autonomes Polling | Kein Smartphone nötig; Abfrage alle 10 s (Live) / 30 s (Einstellungen) |
| MQTT-Veröffentlichung | Alle Datenfelder + rohe Proxy-Frames auf konfigurierbare Topics |
| Web-Dashboard | Dark-Theme, automatisch aktualisierend mit Live-Daten und Steuerung |
| Gerätesteuerung | Hauptschalter, Lastausgang, Output-Modus, Spannungsmodus per Web oder MQTT |
| Timer-Anzeige | Zeigt die 6 Lastausgang-Zeitfenster + Geräteuhr (nur aktiv im Output-Modus **Timing**) |
| Proxy-Modus-Schalter | Wechsel zwischen MITM- und Standalone-Modus, in NVS gespeichert |
| Datenverkehrsprotokoll | Ringpuffer (200 Frames), als `proxy.log` downloadbar, per MQTT veröffentlicht |
| Mehrsprachige Oberfläche | Englisch, Deutsch, Niederländisch, Polnisch — im Web-UI umschaltbar, in NVS gespeichert |

### Hardware

| Komponente | Empfehlung | Hinweise |
|---|---|---|
| Mikrocontroller | **ESP32-C3 Super Mini** | ~2 €, USB-C, sehr kompakt |
| Stromversorgung | 5 V USB oder 3,3 V direkt | |
| Gehäuse | Optional | IP65-Box bei Außeninstallation |

Keine zusätzliche Hardware erforderlich — der ESP32-C3 hat BLE und WLAN integriert.

### Schnellstart

#### 1. Voraussetzungen

- [PlatformIO](https://platformio.org/) (VS Code-Erweiterung oder CLI)
- Einen BLE-Solarladeregler, der mit der Zhijin Power App kompatibel ist
- Einen MQTT-Broker (z. B. Mosquitto, ioBroker-intern, Home Assistant)

#### 2. Klonen und konfigurieren

```bash
git clone https://github.com/yourname/BLEBattery.git
cd BLEBattery
cp include/user_config.h.example include/user_config.h
```

`include/user_config.h` bearbeiten:

```cpp
#define TARGET_DEVICE_ADDR  "AA:BB:CC:DD:EE:FF"  // BLE-MAC des Ladereglers
#define WIFI_SSID           "Ihr-WLAN-Name"
#define WIFI_PASS           "Ihr-WLAN-Passwort"
#define MQTT_BROKER         "192.168.1.x"
#define MQTT_PORT           1883
#define MQTT_USER           "mqtt-benutzer"
#define MQTT_PASS           "mqtt-passwort"
#define MQTT_CLIENT_ID      "esp32-btcharger"
#define MQTT_TOPIC          "solar/btcharger"
```

> **MAC-Adresse finden:** BLE-Scan auf dem Smartphone aktivieren, Zhijin Power App öffnen und die angezeigte Geräteadresse notieren — oder eine BLE-Scanner-App wie *nRF Connect* verwenden.

#### 3. Bauen und flashen

```bash
# Kompilieren
pio run --environment esp32-c3-supermini

# Flashen
pio run --environment esp32-c3-supermini --target upload

# Serieller Monitor
pio device monitor
```

#### 4. Web-Dashboard öffnen

`http://<ESP32-IP>` im Browser aufrufen. Die IP-Adresse wird beim Start auf der seriellen Konsole ausgegeben.

### MQTT-Topics

Alle Topics werden unter dem in `MQTT_TOPIC` definierten Präfix veröffentlicht (Standard: `solar/btcharger`).

| Topic | Typ | Beschreibung |
|---|---|---|
| `.../voltage` | float | Batteriespannung (V) |
| `.../charge_curr` | float | Ladestrom (A) |
| `.../discharge_curr` | float | Entladestrom (A) |
| `.../temperature` | float | Reglertemperatur (°C) |
| `.../pv_status` | int | 0 = Tag, 1 = Nacht |
| `.../load_output` | int | 0/1 — Lastausgang-Zustand |
| `.../energy_ah` | int | Energie (Ah) |
| `.../main_switch` | int | 0/1 — Hauptschalter |
| `.../load_ctrl` | int | 0/1 — Laststeuerung |
| `.../output_mode` | int | 0=Manuell 1=Auto 2=Timer 3=Durchgehend |
| `.../voltage_mode` | int | 0=Auto 1=12V 2=24V 3=36V 4=48V |
| `.../full_voltage` | float | Voll-Ladespannung (V) |
| `.../cutoff_voltage` | float | Abschaltschwelle (V) |
| `.../restore_voltage` | float | Wiedereinschaltschwelle (V) |
| `.../hw_version` | int | Hardware-Version |
| `.../fw_version` | int | Firmware-Version |
| `.../serial_no` | string | Seriennummer |
| `.../proxy` | string | Roher Proxy-Frame (Hex, mit Zeitstempel) |

### Heimautomatisierung

#### ioBroker (MQTT-Adapter)

1. **MQTT-Client**-Adapter installieren
2. Broker-Adresse, Port, Benutzer, Passwort eintragen
3. Alle `solar/btcharger/...`-Topics erscheinen automatisch als Datenpunkte

#### Home Assistant

In `configuration.yaml` eintragen:

```yaml
mqtt:
  sensor:
    - name: "Solar-Spannung"
      state_topic: "solar/btcharger/voltage"
      unit_of_measurement: "V"
    - name: "Ladestrom"
      state_topic: "solar/btcharger/charge_curr"
      unit_of_measurement: "A"
    # ... weitere nach Bedarf
```

#### Node-RED

**MQTT-in**-Nodes auf `solar/btcharger/#` abonnieren und mit Dashboard-Gauges, InfluxDB-Schreibknoten, Benachrichtigungen usw. verbinden.

### Sprache hinzufügen

1. `include/i18n.h` öffnen
2. Den `TR_EN`-Struct-Block kopieren, umbenennen (z. B. `TR_FR`)
3. Alle Zeichenketten übersetzen
4. Einen Zeiger am Ende des `LANGUAGES[]`-Arrays eintragen
5. Neu kompilieren und flashen — die neue Sprache erscheint im Web-UI-Dropdown

### Lizenz

MIT — siehe [LICENSE](LICENSE). Kommerzielle Nutzung, Modifikation und Weitergabe sind ausdrücklich gestattet.

---

## Nederlands

### Wat is dit?

Veel goedkope zonnepaneel-laadregelaars (SRNE, Renogy, Epever-klonen en tal van naamloze producten) communiceren uitsluitend via Bluetooth Low Energy (BLE) met de **Zhijin Power**-app. Ze hebben geen WiFi, geen LAN-poort en geen open API — voor domotica-systemen zijn ze daardoor onzichtbaar.

**BLEBattery** maakt van een **ESP32-C3** (~€2) een transparante **BLE-naar-WiFi-brug**:

```
[Zonne-laadregelaar] ←BLE→ [ESP32-C3] ←WiFi→ [MQTT-broker / Webbrowser]
                                                    ↓
                                    ioBroker · Home Assistant · Node-RED · ...
```

De ESP32 fungeert als **BLE Man-in-the-Middle (MITM) proxy**: hij kloont de BLE-identiteit van de laadregelaar zodat de originele app blijft werken, terwijl hij tegelijkertijd alle gegevens zelfstandig uitleest via **Modbus RTU over BLE Nordic UART Service (NUS)**.

### Ondersteunde apparaten

Elke zonne-laadregelaar die:
- BLE adverteert via de **Nordic UART Service** (NUS, UUID `6E400001-…`)
- **Modbus RTU** spreekt over dat UART-kanaal
- wordt bediend via de **Zhijin Power**-app

Bevestigd werkend: apparaten met BLE-naam **ZJBE-...** en compatibele modellen.

### Snelstart

#### 1. Vereisten

- [PlatformIO](https://platformio.org/)
- Een compatibele BLE-zonne-laadregelaar
- Een MQTT-broker (bijv. Mosquitto, ioBroker, Home Assistant)

#### 2. Configureren

```bash
git clone https://github.com/yourname/BLEBattery.git
cd BLEBattery
cp include/user_config.h.example include/user_config.h
```

Bewerk `include/user_config.h` met uw WiFi-, MQTT- en apparaatgegevens.

#### 3. Bouwen en flashen

```bash
pio run --environment esp32-c3-supermini --target upload
```

#### 4. Webdashboard

Open `http://<ESP32-IP>` in een browser. Het IP-adres wordt weergegeven op de seriële console bij opstarten.

### Taal toevoegen

1. Open `include/i18n.h`
2. Kopieer het `TR_EN`-struct-blok en hernoem het (bijv. `TR_FR`)
3. Vertaal alle tekenreeksen
4. Voeg een verwijzing toe aan het `LANGUAGES[]`-array onderaan het bestand
5. Compileer opnieuw en flash — de nieuwe taal verschijnt in de webinterface

### Licentie

MIT — zie [LICENSE](LICENSE). Commercieel gebruik, aanpassing en verspreiding zijn uitdrukkelijk toegestaan.

---

## Polski

### Co to jest?

Wiele tanich sterowników ładowania paneli słonecznych (SRNE, Renogy, klony Epever i niezliczone produkty no-name) komunikuje się wyłącznie przez Bluetooth Low Energy (BLE) z aplikacją **Zhijin Power** (Android/iOS). Urządzenia te nie mają WiFi, portu LAN ani otwartego API — przez co są niewidoczne dla systemów automatyki domowej.

**BLEBattery** zamienia **ESP32-C3** (~2 €) w przezroczysty **most BLE-do-WiFi**:

```
[Sterownik ładowania] ←BLE→ [ESP32-C3] ←WiFi→ [Broker MQTT / Przeglądarka]
                                                     ↓
                                     ioBroker · Home Assistant · Node-RED · ...
```

ESP32 działa jako **proxy BLE Man-in-the-Middle (MITM)**: klonuje tożsamość BLE sterownika, dzięki czemu oryginalna aplikacja nadal działa, jednocześnie autonomicznie odczytując wszystkie dane przez **Modbus RTU po BLE Nordic UART Service (NUS)**.

### Obsługiwane urządzenia

Każdy sterownik ładowania słonecznego, który:
- reklamuje się przez BLE używając **Nordic UART Service** (NUS, UUID `6E400001-…`)
- komunikuje się przez **Modbus RTU** po tym kanale UART
- jest obsługiwany przez aplikację **Zhijin Power**

Potwierdzone działanie: urządzenia z nazwą BLE **ZJBE-...** i kompatybilne modele.

### Szybki start

#### 1. Wymagania

- [PlatformIO](https://platformio.org/)
- Kompatybilny sterownik ładowania BLE
- Broker MQTT (np. Mosquitto, ioBroker, Home Assistant)

#### 2. Konfiguracja

```bash
git clone https://github.com/yourname/BLEBattery.git
cd BLEBattery
cp include/user_config.h.example include/user_config.h
```

Edytuj `include/user_config.h` podając dane WiFi, MQTT i adres MAC urządzenia.

#### 3. Kompilacja i wgrywanie

```bash
pio run --environment esp32-c3-supermini --target upload
```

#### 4. Panel WWW

Otwórz `http://<IP-ESP32>` w przeglądarce. Adres IP jest wyświetlany na konsoli szeregowej podczas uruchamiania.

### Dodawanie języka

1. Otwórz `include/i18n.h`
2. Skopiuj blok struct `TR_EN` i zmień nazwę (np. `TR_FR`)
3. Przetłumacz wszystkie ciągi znaków
4. Dodaj wskaźnik na końcu tablicy `LANGUAGES[]`
5. Skompiluj ponownie i wgraj — nowy język pojawi się w menu rozwijanym interfejsu WWW

### Licencja

MIT — patrz [LICENSE](LICENSE). Użycie komercyjne, modyfikacja i redystrybucja są wyraźnie dozwolone.

---

*Generated with ❤️ on ESP32-C3 Super Mini*
