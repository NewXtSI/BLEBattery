// SPDX-License-Identifier: MIT
// Copyright (c) 2026 BLEBattery Contributors
// See LICENSE file for full license text.
#pragma once
// ---------------------------------------------------------------------------
// Internationalisierung (i18n)
// Neue Sprache: struct-Instanz unten anlegen + in LANGUAGES[] eintragen.
// ---------------------------------------------------------------------------

struct Translations {
    const char* langCode;          // fuer NVS + <select>-Value
    const char* langName;          // Anzeigename im Dropdown

    // Seiten-Titel & Ueberschriften
    const char* pageTitle;
    const char* h2Title;

    // Status-Tabelle
    const char* secStatus;
    const char* rowCharger;
    const char* rowPhone;
    const char* rowProxy;
    const char* rowIp;
    const char* rowLastUpdate;
    const char* connected;
    const char* disconnected;
    const char* proxyOn;
    const char* proxyOff;
    const char* btnDisableRestart;
    const char* btnEnableRestart;
    const char* framesInBuffer;    // printf-Format: "%u Frames im Puffer" etc.
    const char* ago;               // "vor" / "ago" / "geleden" etc.
    const char* noData;

    // Messwerte
    const char* secRealtime;
    const char* rowVoltage;
    const char* rowChargeCurr;
    const char* rowDischargeCurr;
    const char* rowTemperature;
    const char* rowPvStatus;
    const char* pvDay;
    const char* pvNight;
    const char* rowLoadOutput;
    const char* rowEnergy;
    const char* on;
    const char* off;

    // Konfiguration
    const char* secConfig;
    const char* rowMainSwitch;
    const char* rowLoadCtrl;
    const char* rowOutputMode;
    const char* rowVoltageMode;
    const char* rowFullVoltage;
    const char* rowCutoffVoltage;
    const char* rowRestoreVoltage;
    const char* rowCountdown;      // Countdown-Timer (0x1002/0x1003)
    const char* countdownNote;     // "(nur aktiv im Modus: Timing)"
    const char* btnSet;
    const char* current;           // "Aktuell:" / "Current:" etc.

    // Lastausgang-Zeitplan (Output-Modus "Manuell")
    const char* secTimer;          // Abschnittsüberschrift
    const char* timerNote;         // Hinweis: nur aktiv im Modus Manuell
    const char* timerSlot;         // "Slot" / "Zeitfenster"
    const char* timerFromTo;       // "Von - Bis" / "From - To"
    const char* timerActive;       // "Aktiv" / "Active"

    // Geräteinformation
    const char* secDevInfo;
    const char* rowHwVersion;
    const char* rowFwVersion;
    const char* rowSerial;

    // Sprach-Auswahl
    const char* secLanguage;
    const char* btnSetLanguage;

    // Fußzeile
    const char* footerRefresh;     // "Auto-Refresh alle 10s" etc.
};

// ---------------------------------------------------------------------------
// Deutsch
// ---------------------------------------------------------------------------
static const Translations TR_DE = {
    "de", "Deutsch",
    "Solar Charger", "&#9889; Solar Charger Monitor",
    "Status", "BLE Charger", "Smartphone", "Proxy-Modus", "IP-Adresse", "Letztes Update",
    "Verbunden", "Getrennt",
    "AN", "AUS",
    "Deaktivieren &amp; Neustart", "Aktivieren &amp; Neustart",
    "%u Frames im Puffer", "vor ", "Noch keine Daten empfangen...",
    "Echtzeit-Messwerte",
    "Batteriespannung", "Ladestrom", "Entladestrom", "Temperatur",
    "PV-Status", "&#9728; Tag", "&#127762; Nacht",
    "Lastausgang", "Energie", "AN", "AUS",
    "Konfiguration &amp; Steuerung",
    "Hauptschalter", "Last-Ausgang", "Output-Modus", "Spannungs-Modus",
    "Voll-Spannung", "Cutoff-Spannung", "Restore-Spannung",
    "Countdown-Timer", "(nur aktiv im Modus: Timing)",
    "Setzen", "Aktuell:",
    "Lastausgang-Zeitplan", "(nur aktiv im Modus: Manuell)", "Zeitfenster", "Von &ndash; Bis", "Aktiv",
    "Ger&auml;teinformation", "HW-Version", "FW-Version", "Seriennummer",
    "Sprache", "Sprache setzen",
    "Auto-Refresh alle 10s",
};

// ---------------------------------------------------------------------------
// Englisch (default)
// ---------------------------------------------------------------------------
static const Translations TR_EN = {
    "en", "English",
    "Solar Charger", "&#9889; Solar Charger Monitor",
    "Status", "BLE Charger", "Phone", "Proxy Mode", "IP Address", "Last Update",
    "Connected", "Disconnected",
    "ON", "OFF",
    "Disable &amp; Restart", "Enable &amp; Restart",
    "%u frames in buffer", "ago ", "No data received yet...",
    "Live Readings",
    "Battery Voltage", "Charge Current", "Discharge Current", "Temperature",
    "PV Status", "&#9728; Day", "&#127762; Night",
    "Load Output", "Energy", "ON", "OFF",
    "Configuration &amp; Control",
    "Main Switch", "Load Control", "Output Mode", "Voltage Mode",
    "Full Voltage", "Cutoff Voltage", "Restore Voltage",
    "Countdown Timer", "(active only in Output Mode: Timing)",
    "Set", "Current:",
    "Load Output Schedule", "(active only in Output Mode: Manual)", "Slot", "From &ndash; To", "Active",
    "Device Information", "HW Version", "FW Version", "Serial Number",
    "Language", "Set Language",
    "Auto-refresh every 10s",
};

// ---------------------------------------------------------------------------
// Niederländisch
// ---------------------------------------------------------------------------
static const Translations TR_NL = {
    "nl", "Nederlands",
    "Solar Charger", "&#9889; Solar Charger Monitor",
    "Status", "BLE Lader", "Telefoon", "Proxy-modus", "IP-adres", "Laatste update",
    "Verbonden", "Verbroken",
    "AAN", "UIT",
    "Uitschakelen &amp; Herstart", "Inschakelen &amp; Herstart",
    "%u frames in buffer", "geleden ", "Nog geen gegevens ontvangen...",
    "Realtime metingen",
    "Accuspanning", "Laadstroom", "Ontlaadstroom", "Temperatuur",
    "PV-status", "&#9728; Dag", "&#127762; Nacht",
    "Belastingsuitgang", "Energie", "AAN", "UIT",
    "Configuratie &amp; Bediening",
    "Hoofdschakelaar", "Belastingsbediening", "Uitvoermodus", "Spanningmodus",
    "Volspanning", "Afschakelspanning", "Herstelspanning",
    "Afteltimer", "(alleen actief in uitvoermodus: Timing)",
    "Instellen", "Huidig:",
    "Belastings-tijdschema", "(alleen actief in uitvoermodus: Manueel)", "Tijdvak", "Van &ndash; Tot", "Actief",
    "Apparaatinformatie", "HW-versie", "FW-versie", "Serienummer",
    "Taal", "Taal instellen",
    "Automatisch vernieuwen elke 10s",
};

// ---------------------------------------------------------------------------
// Polnisch
// ---------------------------------------------------------------------------
static const Translations TR_PL = {
    "pl", "Polski",
    "Solar Charger", "&#9889; Monitor Solar Charger",
    "Status", "BLE Ładowarka", "Telefon", "Tryb proxy", "Adres IP", "Ostatnia aktualizacja",
    "Połączono", "Rozłączono",
    "WŁ", "WYŁ",
    "Wyłącz &amp; Uruchom ponownie", "Włącz &amp; Uruchom ponownie",
    "%u ramek w buforze", "temu ", "Brak danych...",
    "Odczyty na żywo",
    "Napięcie baterii", "Prąd ładowania", "Prąd rozładowania", "Temperatura",
    "Status PV", "&#9728; Dzień", "&#127762; Noc",
    "Wyjście obciążenia", "Energia", "WŁ", "WYŁ",
    "Konfiguracja &amp; Sterowanie",
    "Przełącznik główny", "Sterowanie obciążeniem", "Tryb wyjścia", "Tryb napięcia",
    "Napięcie pełne", "Napięcie odcięcia", "Napięcie przywracania",
    "Timer odliczania", "(aktywny tylko w trybie wyjścia: Timing)",
    "Ustaw", "Aktualnie:",
    "Harmonogram wyj&#347;cia", "(aktywny tylko w trybie wyj&#347;cia: Ręczny)", "Przedzia&#322;", "Od &ndash; Do", "Aktywny",
    "Informacje o urządzeniu", "Wersja HW", "Wersja FW", "Numer seryjny",
    "Język", "Ustaw język",
    "Auto-odświeżanie co 10s",
};

// ---------------------------------------------------------------------------
// Sprachtabelle (Erweiterung: einfach neue Instanz + Eintrag hier)
// ---------------------------------------------------------------------------
static const Translations* const LANGUAGES[] = {
    &TR_EN, &TR_DE, &TR_NL, &TR_PL
};
static const int LANGUAGE_COUNT = sizeof(LANGUAGES) / sizeof(LANGUAGES[0]);
