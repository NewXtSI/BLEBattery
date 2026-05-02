// SPDX-License-Identifier: MIT
// Copyright (c) 2026 BLEBattery Contributors
// See LICENSE file for full license text.

/**
 * BLE Proxy / MitM Sniffer
 *
 * Ablauf:
 *  1. Scan -> Charger per MAC/Name/NUS-UUID finden
 *  2. Peripheral aufsetzen: gleicher Name, NUS-Service, MAC = Charger-MAC + 1 (letztes Byte)
 *  3. Als Central zum echten Charger verbinden
 *  4. Traffic bidirektional weiterleiten + als Hex-Dump loggen:
 *       Charger -> ESP32 (notify)  ->  Phone (notify)
 *       Phone -> ESP32 (write)     ->  Charger (write)
 */

#include <Arduino.h>
#include <NimBLEDevice.h>
#include <WiFi.h>
#include <WebServer.h>
#include <PubSubClient.h>
#include <Preferences.h>
#include "config.h"
#include "i18n.h"

// ---------------------------------------------------------------------------
// ChargerData – aktuelle Messwerte und Konfiguration
// ---------------------------------------------------------------------------
struct TimerInterval { uint8_t startH, startM, endH, endM; bool enabled; };
struct ChargerData {
    // Geraeteinformation (dev 0x00)
    uint16_t hwVersion     = 0;
    uint16_t fwVersion     = 0;
    char     serialNo[13]  = {};

    // Echtzeit-Messdaten (dev 0x01, 0x0001-0x000A)
    uint8_t  battType      = 0;
    float    voltage       = 0;
    float    chargeCurr    = 0;
    float    dischargeCurr = 0;
    float    temperature   = 0;
    uint8_t  pvStatus      = 0;   // 0=Tag 1=Nacht
    uint8_t  loadOutput    = 0;   // 0=Aus 1=An
    uint32_t energyAh      = 0;

    // Konfiguration (dev 0x01, 0x1001-0x1009)
    uint8_t  cfgBattType   = 0;
    uint8_t  clockH        = 0;
    uint8_t  clockM        = 0;
    float    fullVoltage   = 0;
    uint8_t  outputMode    = 0;
    float    cutoffVoltage = 0;
    uint8_t  loadCtrl      = 0;
    uint8_t  voltageMode   = 0;
    float    restoreVoltage= 0;

    // Timer-Block (dev 0x00, 0x1009)
    uint8_t       timerHour  = 0;
    uint8_t       timerMin   = 0;
    bool          mainSwitch = false;
    TimerInterval timers[6]  = {};

    bool     valid         = false;  // mind. einmal Daten empfangen
    uint32_t lastUpdateMs  = 0;
};
static ChargerData g_data;
static bool g_mqttNeedsPublish = false;

// ---------------------------------------------------------------------------
// Proxy-Modus (in NVS gespeichert, Aenderung erfordert Reset)
// ---------------------------------------------------------------------------
static Preferences g_prefs;
static bool        g_proxyMode = true;  // default: Proxy an
static const Translations* g_lang = &TR_EN;  // aktive Sprache (default: Englisch)

// ---------------------------------------------------------------------------
// Ringpuffer fuer BLE-Rohdaten (nur im Proxy-Modus befuellt)
// ---------------------------------------------------------------------------
#define PROXY_BUF_ENTRIES  200
#define PROXY_BUF_DATALEN   64   // max. Nutzdaten pro Frame

struct ProxyEntry {
    uint32_t tsMs;              // millis() beim Empfang
    char     dir[8];            // "P->C" oder "C->P"
    uint8_t  len;
    uint8_t  data[PROXY_BUF_DATALEN];
};

static ProxyEntry  g_proxyBuf[PROXY_BUF_ENTRIES];
static uint16_t    g_proxyHead   = 0;   // naechster Schreib-Index (ringfoermig)
static uint16_t    g_proxyCount  = 0;   // belegter Eintraege (max. PROXY_BUF_ENTRIES)

static void proxyRecord(const char* dir, const uint8_t* data, size_t len) {
    ProxyEntry& e = g_proxyBuf[g_proxyHead];
    e.tsMs = millis();
    strncpy(e.dir, dir, sizeof(e.dir) - 1);
    e.len = (uint8_t)min(len, (size_t)PROXY_BUF_DATALEN);
    memcpy(e.data, data, e.len);
    g_proxyHead = (g_proxyHead + 1) % PROXY_BUF_ENTRIES;
    if (g_proxyCount < PROXY_BUF_ENTRIES) g_proxyCount++;
}

// Hex-String eines Frames als null-terminierter Puffer (max. 2*64+1 = 129 Zeichen)
static void proxyEntryToHex(const ProxyEntry& e, char* out, size_t outLen) {
    int n = snprintf(out, outLen, "[%8lu] %s ", (unsigned long)e.tsMs, e.dir);
    for (int i = 0; i < e.len && n + 2 < (int)outLen; i++, n += 2)
        snprintf(out + n, outLen - n, "%02X", e.data[i]);
}

// ---------------------------------------------------------------------------
// WiFi / MQTT / WebServer
// ---------------------------------------------------------------------------
static WiFiClient   wifiClient;
static PubSubClient mqttClient(wifiClient);
static WebServer    webServer(WEB_PORT);
static uint32_t     lastWifiCheckMs  = 0;
static uint32_t     lastMqttConnMs   = 0;
static uint16_t     g_proxyMqttSent  = 0;  // wie viele Eintraege bereits per MQTT versendet

// Timestamp-Präfix für alle Log-Ausgaben: [   12345] ...
#define LOG(fmt, ...) Serial.printf("[%8lu] " fmt, millis(), ##__VA_ARGS__)

// ---------------------------------------------------------------------------
// NUS UUIDs
// ---------------------------------------------------------------------------
static BLEUUID serviceUUID(NUS_SERVICE_UUID);
static BLEUUID txCharUUID(NUS_TX_CHAR_UUID);  // Charger -> Phone  (notify)
static BLEUUID rxCharUUID(NUS_RX_CHAR_UUID);  // Phone   -> Charger (write)

// ---------------------------------------------------------------------------
// Hex-Dump Hilfsfunktion
// ---------------------------------------------------------------------------
static void hexDump(const char* tag, const uint8_t* data, size_t len) {
    const size_t COLS = 16;
    for (size_t offset = 0; offset < len; offset += COLS) {
        Serial.printf("[%s] %04X  ", tag, (unsigned)offset);
        for (size_t col = 0; col < COLS; col++) {
            if (offset + col < len)
                Serial.printf("%02X ", data[offset + col]);
            else
                Serial.print("   ");
            if (col == 7) Serial.print(" ");
        }
        Serial.print(" |");
        for (size_t col = 0; col < COLS && offset + col < len; col++) {
            uint8_t b = data[offset + col];
            Serial.print((b >= 0x20 && b < 0x7F) ? (char)b : '.');
        }
        Serial.println("|");
    }
}

// ---------------------------------------------------------------------------
// Zustandsmaschine
// ---------------------------------------------------------------------------
enum class State { SCANNING, SETUP_PERIPHERAL, CONNECTING, PROXYING };
static State state = State::SCANNING;

// Central-Seite (ESP32 <-> Charger)
static NimBLEClient*               pCentralClient = nullptr;
static NimBLERemoteCharacteristic* pCentTxChar    = nullptr;  // notify  Charger->ESP32
static NimBLERemoteCharacteristic* pCentRxChar    = nullptr;  // write   ESP32->Charger

// Peripheral-Seite (Phone <-> ESP32)
static NimBLEServer*         pServer       = nullptr;
static NimBLECharacteristic* pPeriphTxChar = nullptr;  // notify  ESP32->Phone
static NimBLECharacteristic* pPeriphRxChar = nullptr;  // write   Phone->ESP32

static NimBLEAddress           foundChargerAddr;
static std::string             foundChargerName;
static volatile bool           doConnect           = false;
static uint32_t                lastReconnectMs     = 0;
static bool                    peripheralSetupDone = false;

// ---------------------------------------------------------------------------
// Modbus RTU Decoder
// ---------------------------------------------------------------------------
static const char* battTypeStr(uint16_t v) {
    switch (v) {
        case 0x0001: return "Lithium";
        case 0x0002: return "Gel";
        case 0x0003: return "Blei-Saeure";
        default:     return "?";
    }
}

static void printReg(uint16_t reg, uint16_t val) {
    switch (reg) {
        // --- Device 0x00, Geraeteinformation ---
        case 0x0000: Serial.printf("  [0x%04X] Feld-00          = 0x%04X\n",         reg, val); break;
        case 0x0001: // faellt durch zu printReg-Aufruf fuer dev 0x00 oder 0x01
        // --- Device 0x01, unterer Block (Messdaten) ---
        // (reg 0x0001 wird je nach Device unterschiedlich interpretiert, s.u.)
        case 0x0002: Serial.printf("  [0x%04X] Batteriespannung = %.1f V\n",         reg, val / 10.0f); break;
        case 0x0003: Serial.printf("  [0x%04X] Ladestrom        = %.1f A\n",         reg, val / 10.0f); break;
        case 0x0004: Serial.printf("  [0x%04X] Entladestrom     = %.1f A\n",         reg, val / 10.0f); break;
        case 0x0005: Serial.printf("  [0x%04X] Temperatur       = %.2f C\n",         reg, val / 100.0f); break;
        case 0x0006: Serial.printf("  [0x%04X] Feld-06          = 0x%04X\n",         reg, val); break;
        case 0x0007: Serial.printf("  [0x%04X] PV-Status        = %u (%s)\n",        reg, val, val==0?"Tag":"Nacht"); break;
        case 0x0008: Serial.printf("  [0x%04X] Lastausgang      = %u (%s)\n",        reg, val, val==0?"Offen":"Aktiv"); break;
        case 0x0009: Serial.printf("  [0x%04X] Energie Hi       = %u\n",             reg, val); break;
        case 0x000A: Serial.printf("  [0x%04X] Energie Lo       = %u Ah\n",          reg, val); break;
        // --- Device 0x01, oberer Block (Konfiguration) ---
        case 0x1001: Serial.printf("  [0x%04X] Batterietyp      = %u (%s)\n",       reg, val, battTypeStr(val)); break;
        case 0x1002: Serial.printf("  [0x%04X] Uhrzeit-Stunde  = %u\n",             reg, val); break;
        case 0x1003: Serial.printf("  [0x%04X] Uhrzeit-Minute  = %u\n",             reg, val); break;
        case 0x1004: Serial.printf("  [0x%04X] Full-Voltage     = %.1f V\n",         reg, val / 10.0f); break;
        case 0x1005: {
            const char* mode = (val==0x0000)?"Manual"
                             : (val==0x0001)?"Automatic"
                             : (val==0x0002)?"Timing"
                             : (val==0x0003)?"Straight-out"
                             : "?";
            Serial.printf("  [0x%04X] Output-Mode      = %u (%s)\n", reg, val, mode);
            break;
        }
        case 0x1006: Serial.printf("  [0x%04X] Cutoff-Voltage   = %.1f V\n",         reg, val / 10.0f); break;
        case 0x1007: Serial.printf("  [0x%04X] Load-Output-Ctrl = %u (%s)\n",        reg, val, val==0?"Aus":"An"); break;
        case 0x1008: {
            const char* mode = (val==0x0000)?"Auto-Detection"
                             : (val==0x0001)?"12V"
                             : (val==0x0002)?"24V"
                             : (val==0x0003)?"36V"
                             : (val==0x0004)?"48V"
                             : "?";
            Serial.printf("  [0x%04X] Voltage-Mode     = %u (%s)\n", reg, val, mode);
            break;
        }
        case 0x1009: Serial.printf("  [0x%04X] Restore-Voltage  = %.1f V\n",         reg, val / 10.0f); break;
        default:     Serial.printf("  [0x%04X] Raw              = 0x%04X\n",         reg, val); break;
    }
}

// Letztes angefragtes Register pro Device merken (fuer Response-Dekodierung)
static uint16_t s_lastReqReg[256] = {};

// Timer-Block (dev=0x00, reg=0x1009): 33 Byte, 6 Zeitintervalle
// Layout: [0-1]=Hdr, [2+(i*4)..(5+i*4)]=start_h/m end_h/m, [27+i]=enable (i=0..5)
static void decodeTimerBlock(const char* dir, const uint8_t* rb, uint8_t rblen) {
    Serial.printf("[MB] %s Timer-Block (%u Bytes):\n", dir, rblen);
    if (rblen >= 2) {
        Serial.printf("  [Uhr] Aktuelle Zeit     = %02u:%02u (vom Phone)\n", rb[0], rb[1]);
        g_data.timerHour = rb[0];
        g_data.timerMin  = rb[1];
    }
    for (int i = 0; i < 6; i++) {
        int o = 2 + i * 4;
        if (rblen < (uint8_t)(o + 4)) break;
        uint8_t sh  = rb[o], sm = rb[o+1], eh = rb[o+2], em = rb[o+3];
        uint8_t ena = (rblen > (uint8_t)(27 + i)) ? rb[27 + i] : 0;
        Serial.printf("  [Int%d] %02u:%02u - %02u:%02u  [%s]\n",
                      i+1, sh, sm, eh, em, ena ? "AN" : "AUS");
        g_data.timers[i] = {sh, sm, eh, em, ena != 0};
    }
    if (rblen > 26) {
        Serial.printf("  [Main] Hauptschalter    = %s\n", rb[26] ? "AN" : "AUS");
        g_data.mainSwitch = rb[26] != 0;
    }
    g_data.valid        = true;
    g_data.lastUpdateMs = millis();
    g_mqttNeedsPublish  = true;
}

static void decodeModbus(const char* dir, const uint8_t* d, size_t len) {
    if (len < 4) return;
    uint8_t addr = d[0];
    uint8_t func = d[1];

    // --- Func 0x03: Read Holding Registers ---
    if (func == 0x03) {
        if (len == 8) {
            uint16_t reg = (uint16_t)(d[2] << 8 | d[3]);
            uint16_t cnt = (uint16_t)(d[4] << 8 | d[5]);
            s_lastReqReg[addr] = reg;
            Serial.printf("[MB] %s REQ  dev=%02X  ReadHolding reg=0x%04X count=%u\n",
                          dir, addr, reg, cnt);
            return;
        }
        if (len >= 5) {
            uint8_t  bytes    = d[2];
            uint16_t nregs    = bytes / 2;
            uint16_t startReg = s_lastReqReg[addr];  // aus letztem Request
            if (startReg == 0) startReg = 0x0001;    // Fallback

            Serial.printf("[MB] %s RESP dev=%02X  %u Register ab 0x%04X:\n",
                          dir, addr, nregs, startReg);

            // Device 0x00: Timer-Block (0x1xxx) oder Geraeteinformation (0x0xxx)
            if (addr == 0x00) {
                if (startReg >= 0x1000) {
                    decodeTimerBlock(dir, d + 3, d[2]);
                    return;
                }
                for (uint16_t i = 0; i < nregs; i++) {
                    uint16_t val = (uint16_t)(d[3 + i*2] << 8 | d[3 + i*2 + 1]);
                    uint16_t reg = startReg + i;
                    switch (reg) {
                        case 0x0001: Serial.printf("  [0x%04X] Feld-01          = 0x%04X\n", reg, val); break;
                        case 0x0002:
                            Serial.printf("  [0x%04X] HW-Version       = %u\n", reg, val);
                            g_data.hwVersion = val; break;
                        case 0x0003:
                            Serial.printf("  [0x%04X] FW-Version       = %u\n", reg, val);
                            g_data.fwVersion = val; break;
                        case 0x0004: Serial.printf("  [0x%04X] Feld-04          = %u\n", reg, val); break;
                        default: {
                            // Seriennummer als ASCII (2 Zeichen pro Register, ab 0x0005)
                            char hi = (char)(val >> 8), lo = (char)(val & 0xFF);
                            Serial.printf("  [0x%04X] Seriennr-Chunk   = '%c%c' (0x%04X)\n", reg, hi, lo, val);
                            int spos = (reg - 0x0005) * 2;
                            if (spos >= 0 && spos + 1 < 12) {
                                g_data.serialNo[spos]   = hi;
                                g_data.serialNo[spos+1] = lo;
                            }
                            break;
                        }
                    }
                }
            } else {
                for (uint16_t i = 0; i < nregs; i++) {
                    uint16_t val = (uint16_t)(d[3 + i*2] << 8 | d[3 + i*2 + 1]);
                    uint16_t r   = startReg + i;
                    // g_data befuellen
                    switch (r) {
                        case 0x0001: g_data.battType       = (uint8_t)val; break;
                        case 0x0002: g_data.voltage        = val / 10.0f;  break;
                        case 0x0003: g_data.chargeCurr     = val / 10.0f;  break;
                        case 0x0004: g_data.dischargeCurr  = val / 10.0f;  break;
                        case 0x0005: g_data.temperature    = val / 100.0f; break;
                        case 0x0007: g_data.pvStatus       = (uint8_t)val; break;
                        case 0x0008: g_data.loadOutput     = (uint8_t)val; break;
                        case 0x0009: g_data.energyAh       = (uint32_t)val << 16; break;
                        case 0x000A: g_data.energyAh      |= val; break;
                        case 0x1001: g_data.cfgBattType    = (uint8_t)val; break;
                        case 0x1002: g_data.clockH         = (uint8_t)val; break;
                        case 0x1003: g_data.clockM         = (uint8_t)val; break;
                        case 0x1004: g_data.fullVoltage    = val / 10.0f;  break;
                        case 0x1005: g_data.outputMode     = (uint8_t)val; break;
                        case 0x1006: g_data.cutoffVoltage  = val / 10.0f;  break;
                        case 0x1007: g_data.loadCtrl       = (uint8_t)val; break;
                        case 0x1008: g_data.voltageMode    = (uint8_t)val; break;
                        case 0x1009: g_data.restoreVoltage = val / 10.0f;  break;
                        default: break;
                    }
                    if (r == 0x0001) {
                        Serial.printf("  [0x%04X] Batterietyp      = %u (%s)\n",
                                      r, val, battTypeStr(val));
                    } else {
                        printReg(r, val);
                    }
                }
                g_data.valid        = true;
                g_data.lastUpdateMs = millis();
                g_mqttNeedsPublish  = true;
            }
            return;
        }
    }

    // --- Func 0x10: Write Multiple Registers ---
    if (func == 0x10) {
        uint16_t reg = (uint16_t)(d[2] << 8 | d[3]);
        uint16_t cnt = (uint16_t)(d[4] << 8 | d[5]);
        // Request: 7 Byte Header + byteCount Datenbytes + 2 CRC
        // Hinweis: Timer-Block hat byteCount=33 != cnt*2=40 (herstellerspezifisch)
        if (len >= 9 && len == (size_t)(9 + d[6])) {
            if (addr == 0x00 && reg >= 0x1000) {
                Serial.printf("[MB] %s WRITE dev=%02X Timer-Block bei 0x%04X (%u Bytes):\n",
                              dir, addr, reg, d[6]);
                decodeTimerBlock(dir, d + 7, d[6]);
            } else {
                Serial.printf("[MB] %s WRITE dev=%02X reg=0x%04X count=%u:\n",
                              dir, addr, reg, cnt);
                for (uint16_t i = 0; i < cnt; i++) {
                    uint16_t val = (uint16_t)(d[7 + i*2] << 8 | d[7 + i*2 + 1]);
                    printReg(reg + i, val);
                }
            }
            return;
        }
        // Response: len=8 (Echo von Adresse + Registeranzahl)
        if (len == 8) {
            Serial.printf("[MB] %s ACK  dev=%02X reg=0x%04X count=%u OK\n",
                          dir, addr, reg, cnt);
            return;
        }
    }

    Serial.printf("[MB] %s UNKN dev=%02X func=%02X len=%u\n", dir, addr, func, (unsigned)len);
}

// ---------------------------------------------------------------------------
// CRC16 Modbus RTU + autonomes Polling (nur ohne verbundenes Phone)
// ---------------------------------------------------------------------------
static uint16_t crc16modbus(const uint8_t* data, size_t len) {
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) {
            if (crc & 0x0001) crc = (crc >> 1) ^ 0xA001;
            else              crc >>= 1;
        }
    }
    return crc;
}

struct PollReq { uint8_t dev; uint16_t reg; uint16_t cnt; };
// Das Phone sendet zuerst immer 00:0001 (count=5) als "Init-Read", danach antworten
// auch die dev=0x01-Register. Alle Poll-Zyklen starten daher mit dieser Init-Anfrage.
static const PollReq PREQ_ALL[] = {
    {0x00, 0x0001,  5},  // Init-Read (wie Phone) - entsperrt dev=0x01
    {0x01, 0x0001, 16},  // Echtzeit: Spannung, Strom, Temp... (count=16 wie Phone)
    {0x01, 0x1001, 15},  // Konfig: Batterietyp, Uhrzeit, Spannungen... (count=15 wie Phone)
    {0x00, 0x1009, 20},  // Timer-Block + Hauptschalter
};
static const PollReq PREQ_REALTIME[] = {
    {0x00, 0x0001,  5},  // Init-Read
    {0x01, 0x0001, 16},  // Echtzeit-Daten
};
static const PollReq PREQ_SETTINGS[] = {
    {0x00, 0x0001,  5},  // Init-Read
    {0x01, 0x1001, 15},  // Konfig
    {0x00, 0x1009, 20},  // Timer-Block
};

#define RESP_TIMEOUT_MS          2000UL  // Max. Wartezeit auf Antwort
#define POLL_REALTIME_INTERVAL  10000UL  // Echtzeit-Daten alle 10 s
#define POLL_SETTINGS_INTERVAL  30000UL  // Timer + Konfig alle 30 s

static PollReq  s_pollQueue[16];
static int      s_pollQHead      = 0;
static int      s_pollQTail      = 0;
static uint32_t s_lastSendMs     = 0;
static bool     s_waitingForResp = false;  // true bis Antwort empfangen oder Timeout
static uint32_t s_lastRtMs       = 0;
static uint32_t s_lastStMs       = 0;
static bool     s_firstPoll      = true;  // nach (Re-)Connect erstmal alles lesen

static void enqueuePoll(const PollReq* entries, int n) {
    for (int i = 0; i < n; i++) {
        int next = (s_pollQTail + 1) % 16;
        if (next != s_pollQHead) {
            s_pollQueue[s_pollQTail] = entries[i];
            s_pollQTail = next;
        }
    }
}

// Modbus Read Holding Registers senden (ESP32 -> Charger, ohne Phone)
static void sendModbusRead(uint8_t devAddr, uint16_t reg, uint16_t count) {
    if (!pCentRxChar || !pCentralClient || !pCentralClient->isConnected()) return;
    uint8_t req[8];
    req[0] = devAddr;
    req[1] = 0x03;
    req[2] = (reg >> 8) & 0xFF;
    req[3] = reg & 0xFF;
    req[4] = (count >> 8) & 0xFF;
    req[5] = count & 0xFF;
    uint16_t crc = crc16modbus(req, 6);
    req[6] = crc & 0xFF;
    req[7] = (crc >> 8) & 0xFF;
    s_lastReqReg[devAddr] = reg;
    hexDump("POLL->C", req, 8);
    decodeModbus("POLL->C", req, 8);
    pCentRxChar->writeValue(req, 8, false);
    s_waitingForResp = true;
    s_lastSendMs     = millis();
}

// ---------------------------------------------------------------------------
// Charger -> ESP32 (central notification) -> Phone weiterleiten
// ---------------------------------------------------------------------------
static void onChargerNotify(NimBLERemoteCharacteristic* /*pChar*/,
                            uint8_t* pData, size_t length, bool /*isNotify*/) {
    s_waitingForResp = false;  // Antwort empfangen - naechste Anfrage freigeben
    hexDump("C->P", pData, length);
    decodeModbus("C->P", pData, length);

    if (g_proxyMode && pPeriphTxChar && pServer && pServer->getConnectedCount() > 0) {
        proxyRecord("C->P", pData, length);
        pPeriphTxChar->setValue(pData, length);
        pPeriphTxChar->notify();
    }
}

// ---------------------------------------------------------------------------
// Phone -> ESP32 (peripheral write) -> Charger weiterleiten
// ---------------------------------------------------------------------------
class PeriphRxCallbacks : public NimBLECharacteristicCallbacks {
    void onWrite(NimBLECharacteristic* pChar, NimBLEConnInfo& /*info*/) override {
        NimBLEAttValue val = pChar->getValue();
        const uint8_t* data = val.data();
        size_t length = val.length();

        hexDump("P->C", data, length);
        decodeModbus("P->C", data, length);

        if (g_proxyMode && pCentRxChar && pCentralClient && pCentralClient->isConnected()) {
            proxyRecord("P->C", data, length);
            pCentRxChar->writeValue(data, length, /*response=*/false);
        }
    }
};

// ---------------------------------------------------------------------------
// Peripheral (Server) Callbacks
// ---------------------------------------------------------------------------
class ServerCallbacks : public NimBLEServerCallbacks {
    void onConnect(NimBLEServer* /*pSrv*/, NimBLEConnInfo& info) override {
        LOG("[PERIPH] %s %s: %s\n",
            g_lang->rowPhone, g_lang->connected,
            info.getAddress().toString().c_str());
    }
    void onDisconnect(NimBLEServer* /*pSrv*/, NimBLEConnInfo& /*info*/, int reason) override {
        LOG("[PERIPH] %s %s (reason: %d) - restart advertising\n",
            g_lang->rowPhone, g_lang->disconnected, reason);
        NimBLEDevice::getAdvertising()->start();
    }
};

// ---------------------------------------------------------------------------
// Central (Client) Callbacks
// ---------------------------------------------------------------------------
class CentralCallbacks : public NimBLEClientCallbacks {
    void onConnect(NimBLEClient* /*pCli*/) override {
        LOG("[CENTRAL] %s %s\n", g_lang->rowCharger, g_lang->connected);
        state = State::PROXYING;
    }
    void onDisconnect(NimBLEClient* /*pCli*/, int reason) override {
        LOG("[CENTRAL] %s %s (reason: %d) - reconnect in %d ms\n",
            g_lang->rowCharger, g_lang->disconnected, reason, RECONNECT_INTERVAL_MS);
        pCentTxChar     = nullptr;
        pCentRxChar     = nullptr;
        doConnect       = false;
        state           = State::SCANNING;
        lastReconnectMs = millis();
        // Poll-Queue leeren; nach Reconnect wieder von vorne starten
        s_pollQHead      = s_pollQTail = 0;
        s_firstPoll      = true;
        s_waitingForResp = false;
        s_lastRtMs       = 0;
        s_lastStMs       = 0;
    }
};

// ---------------------------------------------------------------------------
// Scan Callbacks
// ---------------------------------------------------------------------------
class ScanCallbacks : public NimBLEScanCallbacks {
    // NimBLE v2: onResult nimmt eine Referenz, keinen Pointer
    void onResult(const NimBLEAdvertisedDevice* device) override {
        bool isTarget = false;

        // Prioritaet 1: MAC-Adresse
#ifdef TARGET_DEVICE_ADDR
        if (!isTarget && strlen(TARGET_DEVICE_ADDR) > 0) {
            // NimBLE v2: NimBLEAddress braucht expliziten Adresstyp
            NimBLEAddress targetAddr(std::string(TARGET_DEVICE_ADDR), BLE_ADDR_PUBLIC);
            if (device->getAddress() == targetAddr) isTarget = true;
            // Falls kein Match: auch als Random-Adresse versuchen
            if (!isTarget) {
                NimBLEAddress targetAddrRnd(std::string(TARGET_DEVICE_ADDR), BLE_ADDR_RANDOM);
                if (device->getAddress() == targetAddrRnd) isTarget = true;
            }
        }
#endif
        // Prioritaet 2: Gerätename
        if (!isTarget && strlen(TARGET_DEVICE_NAME) > 0 &&
            device->haveName() && device->getName() == TARGET_DEVICE_NAME)
            isTarget = true;

        // Prioritaet 3: NUS-Service-UUID
        if (!isTarget && device->haveServiceUUID() &&
            device->isAdvertisingService(serviceUUID))
            isTarget = true;

        if (isTarget) {
            // Nur connectable Advertisements -> Charger ist nicht belegt
            if (!device->isConnectable()) {
                LOG("[SCAN] %s found (not connectable - %s busy?): %s  RSSI: %d dBm\n",
                    g_lang->rowCharger, g_lang->rowPhone,
                    device->getAddress().toString().c_str(),
                    device->getRSSI());
                return;
            }
            LOG("[SCAN] %s found: %s (type=%d)  RSSI: %d dBm  Name: %s\n",
                g_lang->rowCharger,
                device->getAddress().toString().c_str(),
                (int)device->getAddress().getType(),
                device->getRSSI(),
                device->haveName() ? device->getName().c_str() : "(no name)");
            // Adresse + Name sichern; stop() wird im Loop aufgerufen (nicht im Callback),
            // damit der BLE-Controller den Scan vollstaendig beendet hat, bevor connect() kommt
            if (!doConnect) {
                foundChargerAddr = device->getAddress();
                foundChargerName = device->haveName() ? device->getName() : "";
                doConnect        = true;
            }
        }
    }
};

// ---------------------------------------------------------------------------
// Spoofed MAC: letztes Byte der Charger-MAC +1 (wrap around)
// NimBLE speichert Adressen little-endian: val[0] = letztes Anzeigebyte
// ---------------------------------------------------------------------------
static NimBLEAddress buildSpoofedAddr(const NimBLEAddress& original) {
    // Direkt mit dem internen ble_addr_t-Struct arbeiten (little-endian, kein Byte-Vertauschen)
    ble_addr_t spoofed = *original.getBase();
    spoofed.type = BLE_ADDR_RANDOM;
    // val[0] = letztes Anzeige-Byte (LE-Speicherung) -> +1
    spoofed.val[0] = (uint8_t)((spoofed.val[0] + 1) & 0xFF);
    // val[5] = MSB / erstes Anzeige-Byte; fuer Static-Random muessen die oberen 2 Bits = '11' sein
    spoofed.val[5] |= 0xC0;
    return NimBLEAddress(spoofed);  // NimBLEAddress(ble_addr_t): kein Byte-Reverse
}

// ---------------------------------------------------------------------------
// Peripheral aufsetzen (NUS-Server bereits in setup() erstellt)
// Hier wird nur der Advertising-Name gesetzt und Advertising gestartet.
// ---------------------------------------------------------------------------
static void startPeripheralAdvertising(const std::string& chargerName) {
    const std::string advName = chargerName.empty()
                                ? std::string(BLE_DEVICE_NAME)
                                : chargerName;

    NimBLEAdvertising* pAdv = NimBLEDevice::getAdvertising();
    pAdv->setName(advName);
    pAdv->addServiceUUID(NUS_SERVICE_UUID);

    if (!pServer->start()) {
        LOG("[PERIPH] FEHLER: Server start() fehlgeschlagen\n");
        return;
    }

    pAdv->start();
    LOG("[PERIPH] Advertising as \"%s\" started\n", advName.c_str());
    peripheralSetupDone = true;
}

// ---------------------------------------------------------------------------
// Als Central mit Charger verbinden und NUS-Characteristics einrichten
// ---------------------------------------------------------------------------
static bool connectToCharger() {
    LOG("[CENTRAL] Connecting to %s %s ...\n",
        g_lang->rowCharger, foundChargerAddr.toString().c_str());

    if (!pCentralClient) {
        pCentralClient = NimBLEDevice::createClient();
        pCentralClient->setClientCallbacks(new CentralCallbacks(), /*deleteOnDisconnect=*/false);
        pCentralClient->setConnectTimeout(CONNECT_TIMEOUT_SEC * 1000UL);  // Parameter ist ms!
    }

    if (!pCentralClient->connect(foundChargerAddr)) {
        LOG("[CENTRAL] Verbindung fehlgeschlagen (err=%d)\n",
            pCentralClient->getLastError());
        NimBLEDevice::deleteClient(pCentralClient);  // Client-Objekt zurücksetzen
        pCentralClient = nullptr;
        return false;
    }

    NimBLERemoteService* pSvc = pCentralClient->getService(serviceUUID);
    if (!pSvc) {
        LOG("[CENTRAL] NUS-Service nicht gefunden\n");
        pCentralClient->disconnect();
        return false;
    }

    // TX: Charger -> ESP32 (notify)
    pCentTxChar = pSvc->getCharacteristic(txCharUUID);
    if (!pCentTxChar || !pCentTxChar->canNotify()) {
        LOG("[CENTRAL] TX-Characteristic fehlt oder kein Notify\n");
        pCentralClient->disconnect();
        return false;
    }
    if (!pCentTxChar->subscribe(/*notify=*/true, onChargerNotify)) {
        LOG("[CENTRAL] Subscribe auf TX fehlgeschlagen\n");
        pCentralClient->disconnect();
        return false;
    }
    LOG("[CENTRAL] Notify subscribed (Charger->Phone)\n");

    // RX: ESP32 -> Charger (write) - optional
    pCentRxChar = pSvc->getCharacteristic(rxCharUUID);
    if (!pCentRxChar || !pCentRxChar->canWriteNoResponse()) {
        LOG("[CENTRAL] RX-Characteristic nicht beschreibbar - Phone->Charger deaktiviert\n");
        pCentRxChar = nullptr;
    } else {
        LOG("[CENTRAL] Write-Characteristic bereit (Phone->Charger)\n");
    }

    return true;  // state wird in onConnect-Callback auf PROXYING gesetzt
}

// ---------------------------------------------------------------------------
// BLE-Scan starten
// ---------------------------------------------------------------------------
static void startScan() {
    {
        std::string _msg = "[SCAN] Suche nach Charger";
#ifdef TARGET_DEVICE_ADDR
        if (strlen(TARGET_DEVICE_ADDR) > 0) { _msg += " (MAC: "; _msg += TARGET_DEVICE_ADDR; _msg += ")"; }
#endif
        if (strlen(TARGET_DEVICE_NAME) > 0) { _msg += " (Name: "; _msg += TARGET_DEVICE_NAME; _msg += ")"; }
        LOG("%s ...\n", _msg.c_str());
    }

    NimBLEScan* pScan = NimBLEDevice::getScan();
    pScan->setScanCallbacks(new ScanCallbacks(), /*wantDuplicates=*/false);
    pScan->setActiveScan(true);
    pScan->setInterval(100);
    pScan->setWindow(99);
    pScan->start(SCAN_DURATION_SEC, /*isContinue=*/false);
}

// ---------------------------------------------------------------------------
// Modbus Write: einzelne Register senden (ESP32 -> Charger)
// ---------------------------------------------------------------------------
static void sendModbusWriteRegs(uint8_t devAddr, uint16_t startReg,
                                const uint16_t* vals, uint8_t cnt) {
    if (!pCentRxChar || !pCentralClient || !pCentralClient->isConnected()) return;
    uint8_t byteCount = cnt * 2;
    uint8_t frame[7 + byteCount + 2];
    frame[0] = devAddr;
    frame[1] = 0x10;
    frame[2] = (startReg >> 8) & 0xFF;
    frame[3] = startReg & 0xFF;
    frame[4] = 0;
    frame[5] = cnt;
    frame[6] = byteCount;
    for (int i = 0; i < cnt; i++) {
        frame[7 + i*2]   = (vals[i] >> 8) & 0xFF;
        frame[7 + i*2+1] = vals[i] & 0xFF;
    }
    uint16_t crc = crc16modbus(frame, 7 + byteCount);
    frame[7 + byteCount]   = crc & 0xFF;
    frame[7 + byteCount+1] = (crc >> 8) & 0xFF;
    hexDump("ESP->C", frame, sizeof(frame));
    s_lastReqReg[devAddr] = startReg;
    pCentRxChar->writeValue(frame, sizeof(frame), false);
}

// ---------------------------------------------------------------------------
// WiFi
// ---------------------------------------------------------------------------
static void wifiConnect() {
    LOG("[WiFi] Connecting to \"%s\" ...\n", WIFI_SSID);
    WiFi.begin(WIFI_SSID, WIFI_PASS);
    uint32_t t0 = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - t0 < WIFI_TIMEOUT_MS)
        delay(200);
    if (WiFi.status() == WL_CONNECTED)
        LOG("[WiFi] %s - IP: %s\n", g_lang->connected, WiFi.localIP().toString().c_str());
    else
        LOG("[WiFi] %s (SSID: %s)\n", g_lang->disconnected, WIFI_SSID);
}

// ---------------------------------------------------------------------------
// MQTT
// ---------------------------------------------------------------------------
static void mqttPublishAll() {
    if (!mqttClient.connected() || !g_data.valid) return;
    char buf[32];
    auto pub = [&](const char* sub, const char* val) {
        char topic[64];
        snprintf(topic, sizeof(topic), MQTT_TOPIC "/%s", sub);
        mqttClient.publish(topic, val);
    };
    snprintf(buf, sizeof(buf), "%.1f", g_data.voltage);       pub("spannung", buf);
    snprintf(buf, sizeof(buf), "%.1f", g_data.chargeCurr);    pub("ladestrom", buf);
    snprintf(buf, sizeof(buf), "%.1f", g_data.dischargeCurr); pub("entladestrom", buf);
    snprintf(buf, sizeof(buf), "%.1f", g_data.temperature);   pub("temperatur", buf);
    snprintf(buf, sizeof(buf), "%u",   g_data.pvStatus);      pub("pvstatus", buf);
    snprintf(buf, sizeof(buf), "%u",   g_data.loadOutput);    pub("lastausgang", buf);
    snprintf(buf, sizeof(buf), "%u",   g_data.battType);      pub("batterietyp", buf);
    snprintf(buf, sizeof(buf), "%u",   g_data.mainSwitch?1:0);pub("hauptschalter", buf);
    snprintf(buf, sizeof(buf), "%.1f", g_data.fullVoltage);   pub("vollspannung", buf);
    snprintf(buf, sizeof(buf), "%.1f", g_data.cutoffVoltage); pub("cutoff", buf);
    snprintf(buf, sizeof(buf), "%.1f", g_data.restoreVoltage);pub("restore", buf);
    snprintf(buf, sizeof(buf), "%u",   g_data.outputMode);    pub("outputmode", buf);
    snprintf(buf, sizeof(buf), "%u",   g_data.loadCtrl);      pub("loadctrl", buf);
    snprintf(buf, sizeof(buf), "%u",   g_data.voltageMode);   pub("voltagemode", buf);
    snprintf(buf, sizeof(buf), "%u",   (unsigned)g_data.energyAh); pub("energie_ah", buf);
    snprintf(buf, sizeof(buf), "%u",   g_data.clockH);        pub("countdown_h", buf);
    snprintf(buf, sizeof(buf), "%u",   g_data.clockM);        pub("countdown_m", buf);
    g_mqttNeedsPublish = false;
    LOG("[MQTT] Werte veroeffentlicht\n");
}

static void mqttLoop() {
    if (WiFi.status() != WL_CONNECTED) return;
    if (!mqttClient.connected()) {
        uint32_t now = millis();
        if (now - lastMqttConnMs < 10000) return;  // 10s zwischen Reconnect-Versuchen
        lastMqttConnMs = now;
        LOG("[MQTT] Verbinde mit %s:%d ...\n", MQTT_BROKER, MQTT_PORT);
        if (mqttClient.connect(MQTT_CLIENT_ID, MQTT_USER, MQTT_PASS)) {
            LOG("[MQTT] Verbunden\n");
        } else {
            LOG("[MQTT] Fehler (state=%d)\n", mqttClient.state());
            return;
        }
    }
    mqttClient.loop();
    if (g_mqttNeedsPublish) mqttPublishAll();

    // Neue Proxy-Frames per MQTT senden (Topic: MQTT_TOPIC/proxy)
    if (g_proxyMode && g_proxyMqttSent < g_proxyCount) {
        // Startindex im Ringpuffer berechnen
        uint16_t startIdx = (g_proxyCount >= PROXY_BUF_ENTRIES)
                            ? g_proxyHead  // Puffer voll: aeltester Eintrag
                            : 0;
        // g_proxyMqttSent zaehlt wie viele wir schon hatten; jetzt die neuen senden
        while (g_proxyMqttSent < g_proxyCount) {
            uint16_t absIdx = (startIdx + g_proxyMqttSent) % PROXY_BUF_ENTRIES;
            char hex[PROXY_BUF_DATALEN * 2 + 32];
            proxyEntryToHex(g_proxyBuf[absIdx], hex, sizeof(hex));
            char topic[64];
            snprintf(topic, sizeof(topic), MQTT_TOPIC "/proxy");
            mqttClient.publish(topic, hex);
            g_proxyMqttSent++;
            // max. 5 pro Loop-Durchlauf um MQTT-Stack nicht zu blockieren
            if (g_proxyMqttSent % 5 == 0) break;
        }
    }
}

// ---------------------------------------------------------------------------
// Web server HTML Seite
// ---------------------------------------------------------------------------
static const char* outputModeStr(uint8_t m) {
    switch (m) {
        case 0: return "Manual";
        case 1: return "Automatic";
        case 2: return "Timing";
        case 3: return "Straight-out";
        default: return "?";
    }
}
static const char* voltageModeStr(uint8_t m) {
    switch (m) {
        case 0: return "Auto";
        case 1: return "12V";
        case 2: return "24V";
        case 3: return "36V";
        case 4: return "48V";
        default: return "?";
    }
}

static void handleWebRoot() {
    const ChargerData& d = g_data;
    const Translations& T = *g_lang;
    bool chargerOk = (state == State::PROXYING);

    String html = "<!DOCTYPE html><html><head><meta charset='utf-8'>"
        "<meta http-equiv='refresh' content='10'>"
        "<title>"; html += T.pageTitle; html += "</title>"
        "<style>body{font-family:sans-serif;max-width:700px;margin:20px auto;background:#1a1a2e;color:#e0e0e0}"
        "h2{color:#00d4ff}table{border-collapse:collapse;width:100%}"
        "td,th{padding:8px 12px;border:1px solid #333;text-align:left}"
        "th{background:#162032;color:#00d4ff}.val{color:#7fff7f}"
        ".warn{color:#ff7f7f}.btn{padding:8px 16px;border:none;border-radius:4px;"
        "cursor:pointer;font-size:14px;margin:4px}"
        ".on{background:#27ae60;color:#fff}.off{background:#c0392b;color:#fff}"
        "form{display:inline}select,input[type=number]{background:#162032;color:#e0e0e0;"
        "border:1px solid #444;padding:4px;border-radius:3px}"
        "</style></head><body>"
        "<h2>"; html += T.h2Title; html += "</h2>";

    // --- Status ---
    html += "<table><tr><th colspan='2'>"; html += T.secStatus; html += "</th></tr>";
    html += "<tr><td>"; html += T.rowCharger; html += "</td><td class='";
    html += chargerOk ? "val'>" : "warn'>";
    html += chargerOk ? T.connected : T.disconnected;
    html += "</td></tr>";
    html += "<tr><td>"; html += T.rowPhone; html += "</td><td>";
    html += (pServer && pServer->getConnectedCount() > 0) ? T.connected : T.disconnected;
    html += "</td></tr>";

    // Proxy-Modus
    html += "<tr><td>"; html += T.rowProxy; html += "</td><td>";
    if (g_proxyMode) {
        html += "<span class='val'>"; html += T.proxyOn; html += "</span> &nbsp; "
            "<form method='POST' action='/set'>"
            "<input type='hidden' name='cmd' value='proxymode'>"
            "<input type='hidden' name='val' value='0'>"
            "<button class='btn off' type='submit'>"; html += T.btnDisableRestart;
        html += "</button></form>";
        char pbuf[48];
        snprintf(pbuf, sizeof(pbuf), T.framesInBuffer, g_proxyCount);
        html += " &nbsp; ("; html += pbuf; html += ")";
        html += " &nbsp; <a href='/proxy.log' style='color:#00d4ff'>&#8659; proxy.log</a>";
    } else {
        html += "<span class='warn'>"; html += T.proxyOff; html += "</span> &nbsp; "
            "<form method='POST' action='/set'>"
            "<input type='hidden' name='cmd' value='proxymode'>"
            "<input type='hidden' name='val' value='1'>"
            "<button class='btn on' type='submit'>"; html += T.btnEnableRestart;
        html += "</button></form>";
    }
    html += "</td></tr>";

    if (WiFi.status() == WL_CONNECTED) {
        html += "<tr><td>"; html += T.rowIp; html += "</td><td>";
        html += WiFi.localIP().toString(); html += "</td></tr>";
    }
    if (d.valid) {
        char tbuf[16];
        snprintf(tbuf, sizeof(tbuf), "%lus", (unsigned long)((millis() - d.lastUpdateMs) / 1000));
        html += "<tr><td>"; html += T.rowLastUpdate; html += "</td><td>";
        html += T.ago; html += tbuf; html += "</td></tr>";
    }

    // Sprach-Auswahl
    html += "<tr><td>"; html += T.secLanguage; html += "</td><td>"
        "<form method='POST' action='/set'>"
        "<input type='hidden' name='cmd' value='lang'>"
        "<select name='val'>";
    for (int i = 0; i < LANGUAGE_COUNT; i++) {
        html += "<option value='"; html += LANGUAGES[i]->langCode; html += "'";
        if (g_lang == LANGUAGES[i]) html += " selected";
        html += ">"; html += LANGUAGES[i]->langName; html += "</option>";
    }
    html += "</select> <button class='btn on' type='submit'>"; html += T.btnSetLanguage;
    html += "</button></form></td></tr>";

    html += "</table><br>";

    if (!d.valid) {
        html += "<p class='warn'>"; html += T.noData; html += "</p></body></html>";
        webServer.send(200, "text/html", html);
        return;
    }

    // --- Echtzeit-Messwerte ---
    html += "<table><tr><th colspan='2'>"; html += T.secRealtime; html += "</th></tr>";
    char buf[32];
    snprintf(buf, sizeof(buf), "%.1f V", d.voltage);
    html += "<tr><td>"; html += T.rowVoltage;      html += "</td><td class='val'>"; html += buf; html += "</td></tr>";
    snprintf(buf, sizeof(buf), "%.1f A", d.chargeCurr);
    html += "<tr><td>"; html += T.rowChargeCurr;   html += "</td><td class='val'>"; html += buf; html += "</td></tr>";
    snprintf(buf, sizeof(buf), "%.1f A", d.dischargeCurr);
    html += "<tr><td>"; html += T.rowDischargeCurr;html += "</td><td class='val'>"; html += buf; html += "</td></tr>";
    snprintf(buf, sizeof(buf), "%.1f &#8451;", d.temperature);
    html += "<tr><td>"; html += T.rowTemperature;  html += "</td><td class='val'>"; html += buf; html += "</td></tr>";
    html += "<tr><td>"; html += T.rowPvStatus;     html += "</td><td class='val'>";
    html += d.pvStatus == 0 ? T.pvDay : T.pvNight; html += "</td></tr>";
    html += "<tr><td>"; html += T.rowLoadOutput;   html += "</td><td class='val'>";
    html += d.loadOutput ? T.on : T.off;           html += "</td></tr>";
    snprintf(buf, sizeof(buf), "%u Ah", (unsigned)d.energyAh);
    html += "<tr><td>"; html += T.rowEnergy;       html += "</td><td class='val'>"; html += buf; html += "</td></tr>";
    html += "</table><br>";

    // --- Konfiguration & Steuerung ---
    html += "<table><tr><th colspan='2'>"; html += T.secConfig; html += "</th></tr>";

    // Hauptschalter
    html += "<tr><td>"; html += T.rowMainSwitch; html += "</td><td>"
        "<form method='POST' action='/set'><input type='hidden' name='cmd' value='mainswitch'>"
        "<input type='hidden' name='val' value='1'>"
        "<button class='btn on' type='submit'>"; html += T.on;
    html += "</button></form> "
        "<form method='POST' action='/set'><input type='hidden' name='cmd' value='mainswitch'>"
        "<input type='hidden' name='val' value='0'>"
        "<button class='btn off' type='submit'>"; html += T.off;
    html += "</button></form> &nbsp; <span class='val'>"; html += T.current;
    html += " "; html += d.mainSwitch ? T.on : T.off; html += "</span></td></tr>";

    // Lastausgang
    html += "<tr><td>"; html += T.rowLoadCtrl; html += "</td><td>"
        "<form method='POST' action='/set'><input type='hidden' name='cmd' value='loadctrl'>"
        "<input type='hidden' name='val' value='1'>"
        "<button class='btn on' type='submit'>"; html += T.on;
    html += "</button></form> "
        "<form method='POST' action='/set'><input type='hidden' name='cmd' value='loadctrl'>"
        "<input type='hidden' name='val' value='0'>"
        "<button class='btn off' type='submit'>"; html += T.off;
    html += "</button></form> &nbsp; <span class='val'>"; html += T.current;
    html += " "; html += d.loadCtrl ? T.on : T.off; html += "</span></td></tr>";

    // Output-Mode
    html += "<tr><td>"; html += T.rowOutputMode; html += "</td><td>"
        "<form method='POST' action='/set'><input type='hidden' name='cmd' value='outputmode'>"
        "<select name='val'>"
        "<option value='0'"; html += (d.outputMode==0?" selected":""); html += ">Manual</option>"
        "<option value='1'"; html += (d.outputMode==1?" selected":""); html += ">Automatic</option>"
        "<option value='2'"; html += (d.outputMode==2?" selected":""); html += ">Timing</option>"
        "<option value='3'"; html += (d.outputMode==3?" selected":""); html += ">Straight-out</option>"
        "</select> <button class='btn on' type='submit'>"; html += T.btnSet;
    html += "</button></form></td></tr>";

    // Spannungs-Modus
    html += "<tr><td>"; html += T.rowVoltageMode; html += "</td><td>"
        "<form method='POST' action='/set'><input type='hidden' name='cmd' value='voltagemode'>"
        "<select name='val'>"
        "<option value='0'"; html += (d.voltageMode==0?" selected":""); html += ">Auto</option>"
        "<option value='1'"; html += (d.voltageMode==1?" selected":""); html += ">12V</option>"
        "<option value='2'"; html += (d.voltageMode==2?" selected":""); html += ">24V</option>"
        "<option value='3'"; html += (d.voltageMode==3?" selected":""); html += ">36V</option>"
        "<option value='4'"; html += (d.voltageMode==4?" selected":""); html += ">48V</option>"
        "</select> <button class='btn on' type='submit'>"; html += T.btnSet;
    html += "</button></form></td></tr>";

    snprintf(buf, sizeof(buf), "%.1f V", d.fullVoltage);
    html += "<tr><td>"; html += T.rowFullVoltage;    html += "</td><td class='val'>"; html += buf; html += "</td></tr>";
    snprintf(buf, sizeof(buf), "%.1f V", d.cutoffVoltage);
    html += "<tr><td>"; html += T.rowCutoffVoltage;  html += "</td><td class='val'>"; html += buf; html += "</td></tr>";
    snprintf(buf, sizeof(buf), "%.1f V", d.restoreVoltage);
    html += "<tr><td>"; html += T.rowRestoreVoltage; html += "</td><td class='val'>"; html += buf; html += "</td></tr>";

    // Countdown-Timer (0x1002/0x1003)
    snprintf(buf, sizeof(buf), "%uh %02um", d.clockH, d.clockM);
    html += "<tr><td>"; html += T.rowCountdown;
    html += " &nbsp;<small style='color:#aaa'>"; html += T.countdownNote; html += "</small>";
    html += "</td><td class='val'>"; html += buf; html += "</td></tr>";
    html += "</table><br>";

    // --- Lastausgang-Zeitplan ---
    html += "<table><tr><th colspan='3'>"; html += T.secTimer;
    html += " &nbsp;<small style='color:#aaa;font-weight:normal'>"; html += T.timerNote; html += "</small></th></tr>";
    html += "<tr><th>"; html += T.timerSlot; html += "</th><th>";
    html += T.timerFromTo; html += "</th><th>"; html += T.timerActive; html += "</th></tr>";
    for (int i = 0; i < 6; i++) {
        const auto& t = d.timers[i];
        snprintf(buf, sizeof(buf), "%02u:%02u &ndash; %02u:%02u", t.startH, t.startM, t.endH, t.endM);
        html += "<tr><td>"; html += T.timerSlot; html += " "; html += (i+1);
        html += "</td><td>"; html += buf;
        html += "</td><td class='"; html += t.enabled ? "val" : "warn"; html += "'>";
        html += t.enabled ? T.on : T.off; html += "</td></tr>";
    }
    html += "</table>";

    // --- Geräteinformation ---
    if (d.fwVersion > 0) {
        html += "<br><table><tr><th colspan='2'>"; html += T.secDevInfo; html += "</th></tr>";
        snprintf(buf, sizeof(buf), "%u", d.hwVersion);
        html += "<tr><td>"; html += T.rowHwVersion; html += "</td><td>"; html += buf; html += "</td></tr>";
        snprintf(buf, sizeof(buf), "%u", d.fwVersion);
        html += "<tr><td>"; html += T.rowFwVersion; html += "</td><td>"; html += buf; html += "</td></tr>";
        html += "<tr><td>"; html += T.rowSerial;    html += "</td><td>"; html += d.serialNo; html += "</td></tr>";
        html += "</table>";
    }

    html += "<br><small>"; html += T.footerRefresh;
    html += " &nbsp;|&nbsp; "; html += WiFi.localIP().toString();
    html += " &nbsp;|&nbsp; MQTT: " MQTT_TOPIC "</small></body></html>";
    webServer.send(200, "text/html", html);
}

static void handleWebSet() {
    if (!webServer.hasArg("cmd") || !webServer.hasArg("val")) {
        webServer.send(400, "text/plain", "Fehlende Parameter");
        return;
    }
    String cmd = webServer.arg("cmd");
    String valStr = webServer.arg("val");
    int    val = valStr.toInt();

    // Sprache umschalten — kein Charger nötig, kein Neustart
    if (cmd == "lang") {
        for (int i = 0; i < LANGUAGE_COUNT; i++) {
            if (valStr == LANGUAGES[i]->langCode) {
                g_lang = LANGUAGES[i];
                g_prefs.begin("blecharger", false);
                g_prefs.putString("lang", LANGUAGES[i]->langCode);
                g_prefs.end();
                LOG("[Web] Language: %s (%s)\n", LANGUAGES[i]->langName, LANGUAGES[i]->langCode);
                break;
            }
        }
        webServer.sendHeader("Location", "/");
        webServer.send(303);
        return;
    }

    if (!pCentralClient || !pCentralClient->isConnected()) {
        webServer.send(503, "text/plain", "Charger nicht verbunden");
        return;
    }

    uint16_t regVal = (uint16_t)val;
    if (cmd == "loadctrl") {
        sendModbusWriteRegs(0x01, 0x1007, &regVal, 1);
        g_data.loadCtrl = (uint8_t)val;
    } else if (cmd == "outputmode") {
        sendModbusWriteRegs(0x01, 0x1005, &regVal, 1);
        g_data.outputMode = (uint8_t)val;
    } else if (cmd == "voltagemode") {
        sendModbusWriteRegs(0x01, 0x1008, &regVal, 1);
        g_data.voltageMode = (uint8_t)val;
    } else if (cmd == "proxymode") {
        g_prefs.begin("blecharger", false);
        g_prefs.putBool("proxy", val != 0);
        g_prefs.end();
        LOG("[Web] Proxy: %s - restart\n", val ? g_lang->proxyOn : g_lang->proxyOff);
        webServer.sendHeader("Location", "/");
        webServer.send(303);
        delay(200);
        ESP.restart();
        return;
    } else if (cmd == "mainswitch") {
        // Main-Switch sitzt in Timer-Block an Byte 26 - wir muessen den ganzen
        // Block schreiben; wir setzen nur das Mainswitch-Byte und lassen alles andere
        // unveraendert. Der Block wird als 0x10-Write mit count=20, byteCount=33 gesendet.
        // Da der Timer-Block eine herstellerspezifische Laenge hat (33 != 20*2),
        // bauen wir ihn manuell.
        if (pCentRxChar && pCentralClient && pCentralClient->isConnected()) {
            uint8_t frame[7 + 33 + 2];
            frame[0] = 0x00;   // dev
            frame[1] = 0x10;   // Write Multiple Registers
            frame[2] = 0x10; frame[3] = 0x09;  // reg=0x1009
            frame[4] = 0x00; frame[5] = 0x14;  // count=20
            frame[6] = 0x21;                   // byteCount=33
            // Inhalt: Uhrzeit + 6 Intervalle + Hauptschalter
            frame[7]  = g_data.timerHour;
            frame[8]  = g_data.timerMin;
            for (int i = 0; i < 6; i++) {
                int o = 9 + i * 4;
                frame[o]   = g_data.timers[i].startH;
                frame[o+1] = g_data.timers[i].startM;
                frame[o+2] = g_data.timers[i].endH;
                frame[o+3] = g_data.timers[i].endM;
            }
            for (int i = 0; i < 6; i++)
                frame[33 + i] = g_data.timers[i].enabled ? 1 : 0;
            frame[33] = (uint8_t)val;  // Byte 26 = Hauptschalter (Offset 7+26=33)
            uint16_t crc = crc16modbus(frame, 7 + 33);
            frame[7 + 33]   = crc & 0xFF;
            frame[7 + 33+1] = (crc >> 8) & 0xFF;
            hexDump("ESP->C", frame, sizeof(frame));
            s_lastReqReg[0x00] = 0x1009;
            pCentRxChar->writeValue(frame, sizeof(frame), false);
            g_data.mainSwitch = val != 0;
        }
    } else {
        webServer.send(400, "text/plain", "Unbekannter Befehl");
        return;
    }
    // Weiterleitung zurueck zur Hauptseite
    webServer.sendHeader("Location", "/");
    webServer.send(303);
}

static void handleWebProxyLog() {
    // Ringpuffer als Textdatei zum Download anbieten
    webServer.setContentLength(CONTENT_LENGTH_UNKNOWN);
    webServer.sendHeader("Content-Disposition", "attachment; filename=\"proxy.log\"");
    webServer.send(200, "text/plain", "");  // Header senden

    uint16_t n    = g_proxyCount;
    uint16_t start = (n >= PROXY_BUF_ENTRIES) ? g_proxyHead : 0;
    char line[PROXY_BUF_DATALEN * 2 + 32];
    for (uint16_t i = 0; i < n; i++) {
        uint16_t idx = (start + i) % PROXY_BUF_ENTRIES;
        proxyEntryToHex(g_proxyBuf[idx], line, sizeof(line));
        webServer.sendContent(line);
        webServer.sendContent("\n");
    }
    webServer.sendContent("");  // Ende
}

static void setupWebServer() {
    webServer.on("/",          HTTP_GET,  handleWebRoot);
    webServer.on("/set",       HTTP_POST, handleWebSet);
    webServer.on("/proxy.log", HTTP_GET,  handleWebProxyLog);
    webServer.begin();
    LOG("[Web] Server gestartet auf Port %d\n", WEB_PORT);
}

// ---------------------------------------------------------------------------
// Setup
// ---------------------------------------------------------------------------
void setup() {
    Serial.begin(115200);
    delay(500);
    LOG("\n[System] BLE Proxy/Sniffer gestartet\n");

    // Gespeicherte Einstellungen laden
    g_prefs.begin("blecharger", true);  // read-only
    g_proxyMode = g_prefs.getBool("proxy", true);  // default: Proxy an
    char savedLang[4] = "en";
    g_prefs.getString("lang", savedLang, sizeof(savedLang));
    g_prefs.end();
    for (int i = 0; i < LANGUAGE_COUNT; i++) {
        if (strcmp(LANGUAGES[i]->langCode, savedLang) == 0) {
            g_lang = LANGUAGES[i]; break;
        }
    }
    LOG("[System] Proxy: %s  Language: %s\n",
        g_proxyMode ? g_lang->proxyOn : g_lang->proxyOff, g_lang->langName);

    NimBLEDevice::init(BLE_DEVICE_NAME);
    NimBLEDevice::setPower(9);  // 9 dBm (NimBLE v2: direkt in dBm, kein esp_power_level_t)

    // Server + Services einmalig beim Start registrieren (vor jeder Verbindung!)
    // pAdv->start() wuerde sonst pServer->start() -> resetGATT() -> ble_svc_gap_init() aufrufen
    // waehrend eine Central-Verbindung aktiv ist -> assert crash
    pServer = NimBLEDevice::createServer();
    pServer->setCallbacks(new ServerCallbacks());
    NimBLEService* pService = pServer->createService(NUS_SERVICE_UUID);
    pPeriphTxChar = pService->createCharacteristic(NUS_TX_CHAR_UUID, NIMBLE_PROPERTY::NOTIFY);
    pPeriphRxChar = pService->createCharacteristic(
        NUS_RX_CHAR_UUID, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR);
    pPeriphRxChar->setCallbacks(new PeriphRxCallbacks());
    pServer->start();  // GATT-Tabellen jetzt registrieren - kein Advertising noch
    LOG("[PERIPH] Server + NUS-Service registriert\n");

    state = State::SCANNING;
    startScan();

    // WiFi + MQTT + WebServer
    WiFi.mode(WIFI_STA);
    wifiConnect();
    mqttClient.setServer(MQTT_BROKER, MQTT_PORT);
    mqttClient.setBufferSize(512);
    setupWebServer();
}

// ---------------------------------------------------------------------------
// Loop
// ---------------------------------------------------------------------------
void loop() {
    if (doConnect) {
        doConnect = false;

        // Scan synchron stoppen - connect() darf erst aufgerufen werden, wenn
        // der BLE-Controller den Scan vollstaendig beendet hat (sonst: EBUSY)
        if (NimBLEDevice::getScan()->isScanning()) {
            NimBLEDevice::getScan()->stop();
        }

        // Central zuerst verbinden (BLE-Controller muss idle sein fuer connect())
        state = State::CONNECTING;
        if (!connectToCharger()) {
            LOG("[System] Verbindung fehlgeschlagen - erneuter Versuch geplant\n");
            state           = State::SCANNING;
            lastReconnectMs = millis();
        } else if (!peripheralSetupDone) {
            startPeripheralAdvertising(foundChargerName);
        }
    }

    // Re-Scan planen wenn nicht verbunden und kein Scan laeuft
    if (state == State::SCANNING &&
        !NimBLEDevice::getScan()->isScanning()) {
        uint32_t now = millis();
        if (now - lastReconnectMs >= RECONNECT_INTERVAL_MS) {
            lastReconnectMs = now;
            startScan();
        }
    }

    // Autonomes Polling wenn Charger verbunden aber kein Phone angeschlossen
    if (state == State::PROXYING && pServer->getConnectedCount() == 0) {
        uint32_t now = millis();
        if (s_firstPoll) {
            LOG("[POLL] Kein Phone verbunden - initialer Komplett-Read\n");
            enqueuePoll(PREQ_ALL, sizeof(PREQ_ALL) / sizeof(PREQ_ALL[0]));
            s_lastRtMs  = now;
            s_lastStMs  = now;
            s_firstPoll = false;
        } else {
            if (now - s_lastRtMs >= POLL_REALTIME_INTERVAL) {
                enqueuePoll(PREQ_REALTIME, sizeof(PREQ_REALTIME) / sizeof(PREQ_REALTIME[0]));
                s_lastRtMs = now;
            }
            if (now - s_lastStMs >= POLL_SETTINGS_INTERVAL) {
                enqueuePoll(PREQ_SETTINGS, sizeof(PREQ_SETTINGS) / sizeof(PREQ_SETTINGS[0]));
                s_lastStMs = now;
            }
        }
        // Naechste Anfrage senden: nur wenn keine Antwort ausstehend (oder Timeout)
        bool respTimeout = s_waitingForResp && (now - s_lastSendMs >= RESP_TIMEOUT_MS);
        if (respTimeout) {
            LOG("[POLL] Timeout - keine Antwort nach %lu ms, naechste Anfrage\n",
                (unsigned long)(now - s_lastSendMs));
            s_waitingForResp = false;
        }
        if (!s_waitingForResp && s_pollQHead != s_pollQTail) {
            PollReq req = s_pollQueue[s_pollQHead];
            s_pollQHead = (s_pollQHead + 1) % 16;
            sendModbusRead(req.dev, req.reg, req.cnt);
        }
    }

    // WiFi-Reconnect alle 30s pruefen
    {
        uint32_t now = millis();
        if (now - lastWifiCheckMs >= 30000) {
            lastWifiCheckMs = now;
            if (WiFi.status() != WL_CONNECTED) {
                LOG("[WiFi] Verbindung verloren - Reconnect...\n");
                wifiConnect();
            }
        }
    }
    webServer.handleClient();
    mqttLoop();

    delay(10);
}
