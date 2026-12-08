// Serial Monitor fallback so a dead or miscalibrated touch screen never leaves you stuck.
// Open Serial Monitor at 115200 baud with line ending = "Newline" (or "Both NL & CR") and type:
//   help   list commands            wifi   scan, pick a network by number, type the password
//   cal    start touch calibration  touch  self-test + live raw touch dump (5 s)
//   status Wi-Fi / touch status
#include "pages.h"
#include <WiFi.h>

volatile bool g_serialWifiDone = false;

// Read one line (terminated by CR and/or LF). Returns false on timeout.
static bool readLine(char* buf, size_t cap, uint32_t timeoutMs) {
  size_t n = 0; uint32_t t0 = millis();
  while (millis() - t0 < timeoutMs) {
    while (Serial.available()) {
      int c = Serial.read();
      if (c == '\r' || c == '\n') {
        delay(3);
        if (Serial.peek() == (c == '\r' ? '\n' : '\r')) Serial.read();
        buf[n] = 0; return true;
      }
      if (n + 1 < cap) buf[n++] = (char)c;
    }
    uiIdle();
  }
  buf[0] = 0; return false;
}

struct SerAp { char ssid[33]; int rssi; bool open; };

static void cliWifi() {
  static SerAp ap[20]; int n = 0;
  Serial.println("[cli] scanning Wi-Fi...");
  g_uiWantsNet = true; bool locked = netLock(20000); g_uiWantsNet = false;
  if (!locked) { Serial.println("[cli] scan failed (code -4, net lock timeout). Type 'wifi' to rescan."); return; }
  int found = wifiScanLocked();
  if (found < 0) { netUnlock(); Serial.printf("[cli] scan failed (code %d). Type 'wifi' to rescan.\n", found); return; }
  for (int i = 0; i < found && n < 20; i++) {
    String s = WiFi.SSID(i); if (!s.length()) continue;
    int dup = -1; for (int k = 0; k < n; k++) if (s == ap[k].ssid) dup = k;
    if (dup >= 0) { ap[dup].rssi = max(ap[dup].rssi, (int)WiFi.RSSI(i)); continue; }
    strlcpy(ap[n].ssid, s.c_str(), 33); ap[n].rssi = WiFi.RSSI(i); ap[n].open = WiFi.encryptionType(i) == WIFI_AUTH_OPEN; n++;
  }
  WiFi.scanDelete();
  netUnlock();
  for (int i = 0; i < n; i++) for (int j = i + 1; j < n; j++) if (ap[j].rssi > ap[i].rssi) { SerAp t = ap[i]; ap[i] = ap[j]; ap[j] = t; }
  if (!n) { Serial.println("[cli] no networks found. Type 'wifi' to rescan."); return; }
  for (int i = 0; i < n; i++) Serial.printf("[cli]  %2d) %-32s %4d dBm  %s\n", i + 1, ap[i].ssid, ap[i].rssi, ap[i].open ? "open" : "secured");
  Serial.println("[cli] type the network NUMBER and press Enter (blank = cancel):");
  char line[96];
  if (!readLine(line, sizeof(line), 60000) || !line[0]) { Serial.println("[cli] cancelled"); return; }
  int k = atoi(line) - 1;
  if (k < 0 || k >= n) { Serial.println("[cli] not a valid number"); return; }
  char pw[65] = "";
  if (!ap[k].open) {
    Serial.printf("[cli] type the password for '%s' and press Enter (blank = cancel):\n", ap[k].ssid);
    if (!readLine(pw, sizeof(pw), 90000) || !pw[0]) { Serial.println("[cli] cancelled"); return; }
  }
  wifiSaveNetwork(ap[k].ssid, pw);
  Serial.printf("[cli] joining '%s' ...\n", ap[k].ssid);
  g_uiWantsNet = true; locked = netLock(20000); g_uiWantsNet = false;
  WiFi.disconnect(); WiFi.begin(ap[k].ssid, pw);
  uint32_t t0 = millis(); while (WiFi.status() != WL_CONNECTED && millis() - t0 < 20000) { uiIdle(); delay(100); }
  if (locked) netUnlock();
  if (WiFi.status() == WL_CONNECTED) {
    Serial.printf("[cli] CONNECTED to '%s', ip %s (network saved)\n", ap[k].ssid, WiFi.localIP().toString().c_str());
    g_serialWifiDone = true;
  } else {
    Serial.println("[cli] could not connect (wrong password?). Saved anyway; type 'wifi' to try again.");
  }
  requestFullRedraw();
}

static void cliStatus() {
  Serial.printf("[cli] fw %s | wifi %s %s | touch %s calibrated=%d swap=%d cal=%d,%d,%d,%d\n", FW_VERSION,
                wifiUp() ? WiFi.SSID().c_str() : "down", wifiUp() ? WiFi.localIP().toString().c_str() : "",
                touchOk() ? "ok" : "NOT VERIFIED", S.calibrated, S.calSwap, S.cal[0], S.cal[1], S.cal[2], S.cal[3]);
}

void serialCliPoll() {
  static char line[40]; static size_t n = 0;
  while (Serial.available()) {
    int c = Serial.read();
    if (c == '\r' || c == '\n') {
      line[n] = 0; n = 0;
      if (!line[0]) continue;
      for (char* p = line; *p; p++) *p = tolower((unsigned char)*p);
      if (!strcmp(line, "help") || !strcmp(line, "?")) {
        Serial.println("[cli] commands: wifi (pick a network), cal (touch calibration), touch (self-test + live dump), status, help");
        Serial.println("[cli] Serial Monitor: 115200 baud, line ending = Newline");
      } else if (!strcmp(line, "wifi") || !strcmp(line, "scan")) cliWifi();
      else if (!strcmp(line, "cal")) { touchCalibrate(); requestFullRedraw(); }
      else if (!strcmp(line, "touch")) { touchSelfTest(true); touchLiveDump(5000); }
      else if (!strcmp(line, "status")) cliStatus();
      else Serial.printf("[cli] unknown command '%s' (type help)\n", line);
    } else if (n + 1 < sizeof(line)) line[n++] = (char)c;
  }
}
