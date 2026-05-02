// SPDX-License-Identifier: MIT
// Copyright (c) 2026 BLEBattery Contributors
// See LICENSE file for full license text.
#pragma once

// Persönliche Konfiguration (Credentials, MAC, SSID ...) – nicht im Git
#include "user_config.h"

// ---------------------------------------------------------------------------
// BLE – Nordic UART Service (NUS) UUIDs
// ---------------------------------------------------------------------------
// Standard NUS UUIDs used by most BLE-enabled solar chargers
#define NUS_SERVICE_UUID    "6E400001-B5A3-F393-E0A9-E50E24DCCA9E"
#define NUS_RX_CHAR_UUID    "6E400003-B5A3-F393-E0A9-E50E24DCCA9E"  // ESP32 → Charger  (write no response)
#define NUS_TX_CHAR_UUID    "6E400002-B5A3-F393-E0A9-E50E24DCCA9E"  // Charger → ESP32  (notify)

// ---------------------------------------------------------------------------
// Target device – set one or both to narrow down the scan target
// (konkrete MAC in user_config.h definieren)
// ---------------------------------------------------------------------------
//#define TARGET_DEVICE_NAME  "SolarCharger"  // BLE-Name des Chargers

// Fallback: leerer Name wenn nicht definiert
#ifndef TARGET_DEVICE_NAME
#define TARGET_DEVICE_NAME  ""
#endif

// ---------------------------------------------------------------------------
// BLE connection parameters
// ---------------------------------------------------------------------------
#define BLE_DEVICE_NAME         "ESP32-C3-BLEBattery"
#define SCAN_DURATION_SEC       30      // seconds per scan attempt
#define RECONNECT_INTERVAL_MS   5000   // ms before retrying after disconnect
#define CONNECT_TIMEOUT_SEC     10     // seconds before giving up on connect

// ---------------------------------------------------------------------------
// WiFi / MQTT / Webserver  (Credentials in user_config.h)
// ---------------------------------------------------------------------------
#define WIFI_TIMEOUT_MS  15000   // ms bis WiFi aufgegeben wird
#define WEB_PORT         80
