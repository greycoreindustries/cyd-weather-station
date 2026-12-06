// Grok Bot ask page, settings menu, WiFi setup, location picker.
#include "pages.h"
#include <WiFi.h>

// ------------------------------------------------------------------ GROK
static const char* PRESETS[5][2] = {
  {"FORECAST", "Give me a plain-English forecast for the next 24 hours here, in 3 short sentences."},
  {"STORM?", "Should I worry about the storms near me right now? Be direct: what, where, when, and what to do."},
  {"SPACE WX", "Summarize current space weather in plain English: flares, CMEs, Kp, aurora chances here, HF radio."},
  {"TONIGHT", "What's worth looking up at tonight here: ISS/Starlink passes, launches, aurora, moon?"},
  {"OUTSIDE?", "Is it a good time to work outside or go for a walk in the next few hours here?"},
};
static const Btn GB[6] = {{24, 176, 88, 30}, {116, 176, 88, 30}, {208, 176, 88, 30}, {24, 208, 88, 30}, {116, 208, 88, 30}, {208, 208, 88, 30}};
static int g_grokScroll = 0;

// Attach what the device knows so the bot can answer about *here and now*.
static void grokContext(String& out) {
  Loc L = currentLoc();
  char b[160]; snprintf(b, sizeof(b), "\n[device context] location: %s (%.3f, %.3f)", L.name, L.lat, L.lon); out += b;
  DataLock l;
  if (CUR.ok) { snprintf(b, sizeof(b), "; now %.0fF feels %.0fF, wind %s %.0f G%.0f mph, RH %.0f%%, CAPE %.0f", CUR.t, CUR.feels, compass16(CUR.wdir), CUR.wspd, CUR.gust, CUR.rh, CUR.cape); out += b; }
  if (FC.n) { snprintf(b, sizeof(b), "; NWS %s: %s %dF %d%%", FC.p[0].name, FC.p[0].text, FC.p[0].temp, FC.p[0].pop); out += b; }
  out += "; alerts: "; if (!AL.n) out += "none";
  for (int i = 0; i < AL.n && i < 3; i++) { char e[8]; fmtLocalTime(AL.a[i].expires, e, sizeof(e), "%H:%M"); snprintf(b, sizeof(b), "%s%s until %s", i ? ", " : "", AL.a[i].event, e); out += b; }
  for (int i = 0; i < SBW.n; i++) if (SBW.w[i].distMi < 60 && (!strcmp(SBW.w[i].ph, "TO") || !strcmp(SBW.w[i].ph, "SV"))) { snprintf(b, sizeof(b), "; %s warning %.0f mi %s", SBW.w[i].ph, SBW.w[i].distMi, compass16(SBW.w[i].brg)); out += b; }
  if (SW.ok) { float kp = SW.kpn ? SW.kp[min(7, SW.kpn - 1)] : 0; snprintf(b, sizeof(b), "; Kp %.0f G%d R%d S%d, xray %s, wind %.0f km/s Bz %.0f", kp, SW.g, SW.r, SW.s, SW.xray, SW.windKms, SW.bz); out += b; }
  if (SATS.npass) { char t[8]; fmtLocalTime(SATS.pass[0].start, t, sizeof(t), "%H:%M"); snprintf(b, sizeof(b), "; next pass %s %s max %.0fdeg", SATS.pass[0].name, t, SATS.pass[0].maxEl); out += b; }
  if (LL.n) { snprintf(b, sizeof(b), "; next SpaceX launch %s", LL.l[0].name); out += b; }
  out += ". Reply in under 600 characters for a small screen.";
}
static void ask(const char* q) {
  String t = q; grokContext(t);
  if (t.length() > 590) t = t.substring(0, 590);
  grokAsk(t.c_str()); g_grokScroll = 0;
}
void pgGrokDraw(bool full) {
  clearContent();
  Grok* g = new Grok(); { DataLock l; *g = GROK; }
  tft.startWrite();
  const char* st[5] = {"ASK GROK BOT", "SENDING...", "WAITING FOR GROK BOT...", "REPLY", "ERROR"};
  uint16_t sc[5] = {TH.dim, TH.caution, TH.caution, TH.good, TH.warn};
  txt(st[g->state % 5], 4, 20, sc[g->state % 5], TH.small);
  if (g->state == 3 && g->at) { char t[8]; fmtLocalTime(g->at, t, sizeof(t), "%H:%M"); txt(t, SCR_W - 4, 20, TH.dim, TH.small, textdatum_t::top_right); }
  if (g->asked[0]) { char q[60]; const char* nl = strchr(g->asked, '\n'); size_t n = nl ? min<size_t>(sizeof(q) - 1, nl - g->asked) : sizeof(q) - 1; strlcpy(q, g->asked, n + 1); txt(q, 4, 32, TH.dim, TH.small); }
  tft.drawRect(0, 44, SCR_W, 128, TH.line);
  if (g->reply[0]) { int total; wrapText(g->reply, 6, 48, SCR_W - 14, 170, TH.body, g->state == 4 ? TH.warn : TH.fg, g_grokScroll, &total); if (total > 7) txt("SWIPE", SCR_W - 6, 160, TH.low, TH.small, textdatum_t::top_right); }
  else if (g->state == 0) wrapText("Tap a preset or TYPE to ask Grok Bot. Your location, conditions, alerts and space weather are attached automatically. Replies arrive via ntfy.", 6, 50, SCR_W - 14, 170, TH.body, TH.low, 0);
  else if (g->state == 2) { int n = (millis() / 400) % 4; char dots[5] = "    "; for (int i = 0; i < n; i++) dots[i] = '.'; txt(dots, SCR_W / 2, 108, TH.caution, TH.big, textdatum_t::middle_center); }
  for (int i = 0; i < 5; i++) drawBtn(GB[i], PRESETS[i][0]);
  drawBtn(GB[5], "TYPE...", false, TH.info);
  tft.endWrite();
  delete g;
}
bool pgGrokEv(const TouchEv& e) {
  if (e.type == EV_SWIPE_U) { g_grokScroll += 5; requestFullRedraw(); return true; }
  if (e.type == EV_SWIPE_D) { g_grokScroll = max(0, g_grokScroll - 5); requestFullRedraw(); return true; }
  if (e.type != EV_TAP) return false;
  for (int i = 0; i < 6; i++) if (hit(GB[i], e.x, e.y)) {
    uint8_t st; { DataLock l; st = GROK.state; }
    if (st == 1) { toast("STILL SENDING"); return true; }
    if (i < 5) ask(PRESETS[i][1]);
    else { char buf[200] = ""; if (keyboardRun("ASK GROK BOT", buf, sizeof(buf), false) && buf[0]) ask(buf); }
    requestFullRedraw(); return true;
  }
  if (e.y > 44 && e.y < 172) { char* r = new char[1300]; { DataLock l; strlcpy(r, GROK.reply, 1300); } if (r[0]) textViewer("GROK BOT", r); delete[] r; requestFullRedraw(); return true; }
  return false;
}

// ------------------------------------------------------------------ WIFI
struct ApInfo { char ssid[33]; int rssi; bool open; bool saved; };
void wifiScreen() {
  ApInfo* ap = new ApInfo[24]; int n = 0, first = 0;
  auto scan = [&]() {
    tft.fillScreen(TH.bg); txt("SCANNING...", SCR_W / 2, SCR_H / 2, TH.fg, TH.title, textdatum_t::middle_center);
    g_uiWantsNet = true; bool locked = netLock(20000); g_uiWantsNet = false;
    int found = WiFi.scanNetworks(false, false);
    if (locked) netUnlock();
    char saved[MAX_WIFI_SAVED][33]; int ns = wifiSavedList(saved, MAX_WIFI_SAVED);
    n = 0;
    for (int i = 0; i < found && n < 24; i++) {
      String s = WiFi.SSID(i); if (!s.length()) continue;
      int dup = -1; for (int k = 0; k < n; k++) if (s == ap[k].ssid) dup = k;
      if (dup >= 0) { ap[dup].rssi = max(ap[dup].rssi, (int)WiFi.RSSI(i)); continue; }
      strlcpy(ap[n].ssid, s.c_str(), 33); ap[n].rssi = WiFi.RSSI(i); ap[n].open = WiFi.encryptionType(i) == WIFI_AUTH_OPEN;
      ap[n].saved = false; for (int k = 0; k < ns; k++) if (s == saved[k]) ap[n].saved = true; n++;
    }
    WiFi.scanDelete();
    for (int i = 0; i < n; i++) for (int j = i + 1; j < n; j++) if (ap[j].rssi > ap[i].rssi) { ApInfo t = ap[i]; ap[i] = ap[j]; ap[j] = t; }
    first = 0;
  };
  scan();
  const int top = 30, ih = 26, vis = (SCR_H - top) / ih;
  for (;;) {
    tft.startWrite(); tft.fillScreen(TH.bg);
    txt("WIFI", 6, 6, TH.fg, TH.title);
    if (wifiUp()) txtf(64, 9, TH.good, TH.small, textdatum_t::top_left, "ON %s %s", WiFi.SSID().c_str(), WiFi.localIP().toString().c_str());
    txt("RESCAN", SCR_W - 44, 9, TH.info, TH.small, textdatum_t::top_right); txt("X", SCR_W - 12, 6, TH.dim, TH.title, textdatum_t::top_center);
    tft.drawFastHLine(0, top - 2, SCR_W, TH.line);
    if (!n) txt("NO NETWORKS FOUND", 10, top + 10, TH.low, TH.body);
    for (int i = 0; i < vis && first + i < n; i++) {
      const ApInfo& a = ap[first + i]; int y = top + i * ih;
      for (int b = 0; b < 4; b++) { int h = 3 + b * 3; tft.fillRect(8 + b * 4, y + 18 - h, 3, h, a.rssi > -90 + b * 12 ? TH.fg : TH.line); }
      txt(a.ssid, 32, y + 5, a.saved ? TH.good : TH.fg, TH.body);
      if (!a.open) lockIcon(SCR_W - 70, y + 6, TH.dim);
      txtf(SCR_W - 6, y + 7, TH.low, TH.small, textdatum_t::top_right, "%s%d", a.saved ? "SAVED " : "", a.rssi);
      tft.drawFastHLine(8, y + ih - 1, SCR_W - 16, TH.line);
    }
    tft.endWrite();
    TouchEv e; do { e = touchPoll(); uiIdle(); } while (e.type == EV_NONE);
    if (e.type == EV_SWIPE_U) { first = min(max(0, n - vis), first + vis - 1); continue; }
    if (e.type == EV_SWIPE_D) { first = max(0, first - vis + 1); continue; }
    if (e.type == EV_SWIPE_R) break;
    if (e.type != EV_TAP) continue;
    if (e.y < top) { if (e.x > SCR_W - 30) break; if (e.x > SCR_W - 110) scan(); continue; }
    int k = first + (e.y - top) / ih; if (k >= n) continue;
    ApInfo a = ap[k];
    if (a.saved) {
      const char* it[3] = {"CONNECT", "FORGET THIS NETWORK", "CHANGE PASSWORD"};
      int c = menuRun(a.ssid, it, 3);
      if (c == 0) { WiFi.disconnect(); wifiConnectNow(); toast("CONNECTING..."); delay(800); }
      if (c == 1) { wifiForget(a.ssid); ap[k].saved = false; }
      if (c != 2) continue;
    }
    char pw[65] = "";
    if (!a.open && !keyboardRun((String("PASSWORD FOR ") + a.ssid).c_str(), pw, sizeof(pw), true)) continue;
    wifiSaveNetwork(a.ssid, pw);
    tft.fillScreen(TH.bg); txtf(SCR_W / 2, SCR_H / 2, TH.fg, TH.body, textdatum_t::middle_center, "JOINING %s ...", a.ssid);
    g_uiWantsNet = true; bool locked = netLock(20000); g_uiWantsNet = false;
    WiFi.disconnect(); WiFi.begin(a.ssid, pw);
    uint32_t t0 = millis(); while (WiFi.status() != WL_CONNECTED && millis() - t0 < 15000) { uiIdle(); delay(100); }
    if (locked) netUnlock();
    bool ok = WiFi.status() == WL_CONNECTED;
    tft.fillScreen(TH.bg); txt(ok ? "CONNECTED - SAVED" : "COULD NOT CONNECT (SAVED ANYWAY)", SCR_W / 2, SCR_H / 2, ok ? TH.good : TH.warn, TH.body, textdatum_t::middle_center);
    delay(1500); if (ok) break; ap[k].saved = true;
  }
  delete[] ap;
}

// ------------------------------------------------------------------ LOCATION
void locationMenu() {
  const char* it[3] = {"AUTO (GPS, THEN HOME, THEN CITY)", "HOME POINT", "PICK A CITY..."};
  int c = menuRun("LOCATION FOR WEATHER", it, 3, S.locMode == LOC_AUTO ? 0 : S.locMode == LOC_HOME ? 1 : 2);
  if (c == 0) S.locMode = LOC_AUTO;
  if (c == 1) { if (!g_homeSet) toast("NO HOME SET - USING AUTO", TH.caution); S.locMode = LOC_HOME; }
  if (c == 2) {
    const char** names = new const char*[NUM_CITIES]; for (int i = 0; i < NUM_CITIES; i++) names[i] = CITIES[i].name;
    int k = menuRun("CITY", names, NUM_CITIES, S.cityIdx); delete[] names;
    if (k >= 0) { S.cityIdx = k; S.locMode = LOC_CITY; }
  }
  if (c >= 0) settingsSave();
}

// ------------------------------------------------------------------ SETTINGS
void settingsMenu() {
  for (;;) {
    static char l[10][44];
    const char* br[4] = {"AUTO (LIGHT SENSOR)", "LOW", "MEDIUM", "HIGH"};
    snprintf(l[0], 44, "THEME: %s", S.theme == THEME_AMBER ? "GREYCORE AMBER" : "MISSION (B/W)");
    snprintf(l[1], 44, "UNITS: %s", S.metric ? "METRIC" : "US");
    snprintf(l[2], 44, "WIFI: %s", wifiUp() ? WiFi.SSID().c_str() : "NOT CONNECTED");
    snprintf(l[3], 44, "LOCATION: %s", S.locMode == LOC_AUTO ? "AUTO" : S.locMode == LOC_HOME ? "HOME" : CITIES[S.cityIdx % NUM_CITIES].name);
    snprintf(l[4], 44, "BRIGHTNESS: %s", br[S.bright % 4]);
    snprintf(l[5], 44, "ALERT SOUND: %s", S.sound ? "ON (SPEAKER JACK)" : "OFF");
    snprintf(l[6], 44, "TEST TORNADO ALERT SCREEN");
    snprintf(l[7], 44, "CALIBRATE TOUCH");
    snprintf(l[8], 44, "REFRESH ALL DATA NOW");
    snprintf(l[9], 44, "ABOUT / STATUS");
    const char* it[10]; for (int i = 0; i < 10; i++) it[i] = l[i];
    int c = menuRun("SETTINGS", it, 10);
    switch (c) {
      case -1: requestFullRedraw(); return;
      case 0: S.theme = S.theme == THEME_AMBER ? THEME_SPACE : THEME_AMBER; themeApply(); break;
      case 1: S.metric = !S.metric; break;
      case 2: wifiScreen(); break;
      case 3: locationMenu(); break;
      case 4: S.bright = (S.bright + 1) % 4; break;
      case 5: S.sound = !S.sound; if (S.sound) beep(1500, 120); break;
      case 6: testTakeover(); break;
      case 7: touchCalibrate(); break;
      case 8: for (int j = 0; j < J_COUNT; j++) if (j != J_TLE && j != J_NTFY) netKick(j); toast("REFRESHING"); delay(600); break;
      case 9: {
        String s = String("CYD WEATHER STATION ") + FW_VERSION + "\nHeap free " + ESP.getFreeHeap() + " / largest block " + ESP.getMaxAllocHeap() +
          "\nSD card: " + (g_sdOk ? "mounted" : "none") + "\nWiFi: " + (wifiUp() ? WiFi.SSID() + " " + WiFi.localIP().toString() + " " + WiFi.RSSI() + "dBm" : String("down")) +
          "\nGPS chars " + G.chars + ", fix " + (G.fix ? "yes" : "no") + "\n\nLast fetch (HTTP code):\n";
        for (int j = 0; j < J_COUNT; j++) { char t[8] = "--:--"; if (g_jobLast[j] > 1700000000) fmtLocalTime(g_jobLast[j], t, sizeof(t), "%H:%M"); s += String(JOB_NAMES[j]) + " " + t + " (" + g_jobCode[j] + ")\n"; }
        textViewer("ABOUT", s.c_str()); break; }
    }
    settingsSave();
  }
}
