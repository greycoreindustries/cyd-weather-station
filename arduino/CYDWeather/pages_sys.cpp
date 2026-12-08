// Grok Bot ask page, settings menu, WiFi setup, location picker.
#include "pages.h"
#include <WiFi.h>
#include "grokface.h"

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
  String t; t.reserve(600); t = q; grokContext(t);
  if (t.length() > 590) t.remove(590);
  grokAsk(t.c_str()); g_grokScroll = 0;
}
// Layout: reply box on the left (x 0..218), animated face in the column to its right (72 px at x 226, clear of the
// 22 px page-flip edge), caption + hints under the face. The face only exists while this page is showing: it is
// allocated here (2.6 KB buffer + ~0.8 KB state) and freed by main.cpp when you leave (gfEnd).
#define GF_SIZE 72
#define GF_X 226
#define GF_Y 24
#define REPLY_W 218
static uint32_t grokSig() { uint8_t st = GROK.state; return (uint32_t)st * 1000003u ^ (uint32_t)GROK.at * 2654435761u ^ (uint32_t)strlen(GROK.reply) ^ ((uint32_t)g_grokScroll << 20); }
static uint32_t g_grokSigLast = 0;
void pgGrokDraw(bool full) {
  if (!gfActive()) { gfBegin(GF_SIZE, GF_X, GF_Y, true); full = true; }
  if (!full) {                                   // 25 fps tick: animate; redraw the text only when the request state changed
    if (grokSig() != g_grokSigLast) full = true;
    else { gfTick(); return; }
  }
  g_grokSigLast = grokSig();
  static Grok gs; Grok* g = &gs; { DataLock l; *g = GROK; }      // static: no heap allocation while a TLS session may own most of it
  tft.startWrite();
  // clear everything except the face rectangle (it repaints itself every frame, so it never blanks)
  tft.fillRect(0, BAR_H, GF_X, 172 - BAR_H, TH.bg);
  tft.fillRect(GF_X, BAR_H, SCR_W - GF_X, GF_Y - BAR_H, TH.bg);
  tft.fillRect(GF_X, GF_Y + GF_SIZE, SCR_W - GF_X, 172 - GF_Y - GF_SIZE, TH.bg);
  tft.fillRect(GF_X + GF_SIZE, GF_Y, SCR_W - GF_X - GF_SIZE, GF_SIZE, TH.bg);
  tft.fillRect(0, 172, SCR_W, SCR_H - 172, TH.bg);
  const char* st[5] = {"ASK GROK BOT", "SENDING...", "WAITING FOR GROK BOT...", "REPLY", "ERROR"};
  uint16_t sc[5] = {TH.dim, TH.caution, TH.caution, TH.good, TH.warn};
  txt(st[g->state % 5], 4, 20, sc[g->state % 5], TH.small);
  if (g->asked[0]) { char q[60]; const char* nl = strchr(g->asked, '\n'); size_t n = nl ? min<size_t>(sizeof(q) - 1, nl - g->asked) : sizeof(q) - 1; strlcpy(q, g->asked, n + 1);
    tft.setClipRect(0, 30, REPLY_W, 12); txt(q, 4, 32, TH.dim, TH.small); tft.clearClipRect(); }
  tft.drawRect(0, 44, REPLY_W, 128, TH.line);
  // caption column under the face
  const int cx = GF_X + GF_SIZE / 2, cy = GF_Y + GF_SIZE + 6;
  if (g->state == 3 && g->at) { char t[8]; fmtLocalTime(g->at, t, sizeof(t), "%H:%M"); txt(t, cx, cy, TH.dim, TH.small, textdatum_t::top_center); }
  if (g->reply[0]) {
    int total; wrapText(g->reply, 6, 48, REPLY_W - 14, 170, TH.body, g->state == 4 ? TH.warn : TH.fg, g_grokScroll, &total);
    if (total > 7) { txt("SWIPE: SCROLL", cx, cy + 14, TH.low, TH.small, textdatum_t::top_center); txt("TAP: FULL TEXT", cx, cy + 26, TH.low, TH.small, textdatum_t::top_center); }
  }
  else if (g->state == 0) wrapText("Tap a preset or TYPE to ask Grok Bot. Your location, conditions, alerts and space weather are attached automatically. Replies arrive via ntfy.", 6, 50, REPLY_W - 14, 170, TH.body, TH.low, 0);
  else if (g->state == 2) { int n = (millis() / 400) % 4; char dots[5] = "    "; for (int i = 0; i < n; i++) dots[i] = '.'; txt(dots, REPLY_W / 2, 108, TH.caution, TH.big, textdatum_t::middle_center); }
  for (int i = 0; i < 5; i++) drawBtn(GB[i], PRESETS[i][0]);
  drawBtn(GB[5], "TYPE...", false, TH.info);
  tft.endWrite();
  gfRedraw();
}
void pgGrokLeave() { gfEnd(); }
static void kbIdle() { gfTick(); }
static void kbRedraw() { gfRedraw(); }
static void kbKey() { gfTyped(); }
bool pgGrokEv(const TouchEv& e) {
  if (e.type == EV_SWIPE_U) { g_grokScroll += 5; requestFullRedraw(); return true; }
  if (e.type == EV_SWIPE_D) { g_grokScroll = max(0, g_grokScroll - 5); requestFullRedraw(); return true; }
  if (e.type != EV_TAP) return false;
  for (int i = 0; i < 6; i++) if (hit(GB[i], e.x, e.y)) {
    uint8_t st; { DataLock l; st = GROK.state; }
    if (st == 1) { toast("STILL SENDING"); return true; }
    if (i < 5) ask(PRESETS[i][1]);
    else {
      static char buf[129]; buf[0] = 0;
      gfEnd(); gfBegin(40, SCR_W - 44, 2, false); gfSetMode(GF_TYPE);          // small face in the keyboard header
      g_uiIdleHook = kbIdle; g_uiRedrawHook = kbRedraw; g_uiKeyHook = kbKey;
      bool sent = keyboardRun("ASK GROK BOT", buf, sizeof(buf), false);
      g_uiIdleHook = nullptr; g_uiRedrawHook = nullptr; g_uiKeyHook = nullptr;
      gfEnd();
      if (sent && buf[0]) { Serial.printf("[grok] typed %u chars\n", (unsigned)strlen(buf)); ask(buf); }
    }
    requestFullRedraw(); return true;
  }
  if (e.x >= GF_X && e.x < GF_X + GF_SIZE && e.y >= GF_Y && e.y < GF_Y + GF_SIZE) { gfPoke(); return true; }       // poke the face
  if (e.x < REPLY_W && e.y > 44 && e.y < 172) { static char r[sizeof(GROK.reply)]; { DataLock l; strlcpy(r, GROK.reply, sizeof(r)); } if (r[0]) textViewer("GROK BOT", r); requestFullRedraw(); return true; }
  return false;
}

// ------------------------------------------------------------------ WIFI
struct ApInfo { char ssid[33]; int rssi; bool open; bool saved; };
enum JoinResult { JOIN_OK, JOIN_FAIL, JOIN_CANCEL };

static void wifiSnap(char* ssid, size_t ssidCap, char* pass, size_t passCap, bool* had) {
  *had = wifiUp();
  if (ssid && ssidCap) ssid[0] = 0;
  if (pass && passCap) pass[0] = 0;
  if (*had) {
    strlcpy(ssid, WiFi.SSID().c_str(), ssidCap);
    wifiGetPass(ssid, pass, passCap);
  }
}

static void wifiRestore(const char* ssid, const char* pass, bool had) {
  if (!had || !ssid || !ssid[0]) return;
  if (wifiUp() && WiFi.SSID() == ssid) return;
  Serial.printf("[wifi] restoring previous network '%s'\n", ssid);
  WiFi.disconnect(false, false);
  WiFi.begin(ssid, pass ? pass : "");
  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 12000) { uiIdle(); delay(50); }
  Serial.printf("[wifi] restore %s\n", wifiUp() ? "ok" : "failed");
}

// Connecting screen with a large Cancel button. Does not save the network.
static JoinResult wifiJoinUI(const char* ssid, const char* pass) {
  const Btn cancel = {50, 168, 220, 48};
  tft.fillScreen(TH.bg);
  txt("CONNECTING...", SCR_W / 2, 70, TH.fg, TH.title, textdatum_t::middle_center);
  txt(ssid, SCR_W / 2, 104, TH.dim, TH.body, textdatum_t::middle_center);
  txt("THIS MAY TAKE A FEW SECONDS", SCR_W / 2, 128, TH.low, TH.small, textdatum_t::middle_center);
  drawBtn(cancel, "CANCEL", false, TH.warn);
  g_uiWantsNet = true; bool locked = netLock(20000); g_uiWantsNet = false;
  WiFi.disconnect(false, false);
  delay(50);
  WiFi.begin(ssid, pass ? pass : "");
  JoinResult r = JOIN_FAIL;
  uint32_t t0 = millis();
  while (millis() - t0 < 20000) {
    if (WiFi.status() == WL_CONNECTED) { r = JOIN_OK; break; }
    TouchEv e = touchPoll(); uiIdle();
    if ((e.type == EV_TAP && hit(cancel, e.x, e.y)) || e.type == EV_SWIPE_R) {
      Serial.printf("[wifi] join cancelled\n");
      WiFi.disconnect(false, false);
      r = JOIN_CANCEL;
      break;
    }
  }
  if (locked) netUnlock();
  return r;
}

// Returns 0 = Retry, 1 = Back.
static int wifiFailUI(const char* ssid, bool restored) {
  const Btn retry = {16, 164, 140, 52};
  const Btn back  = {164, 164, 140, 52};
  tft.fillScreen(TH.bg);
  txt("COULD NOT CONNECT", SCR_W / 2, 70, TH.warn, TH.title, textdatum_t::middle_center);
  txt(ssid, SCR_W / 2, 104, TH.fg, TH.body, textdatum_t::middle_center);
  txt("WRONG PASSWORD, OR OUT OF RANGE.", SCR_W / 2, 128, TH.dim, TH.small, textdatum_t::middle_center);
  if (restored) txt("PREVIOUS NETWORK RESTORED.", SCR_W / 2, 142, TH.good, TH.small, textdatum_t::middle_center);
  drawBtn(retry, "RETRY");
  drawBtn(back, "BACK");
  for (;;) {
    TouchEv e = touchPoll(); uiIdle();
    if (e.type == EV_TAP && hit(retry, e.x, e.y)) { Serial.printf("[wifi] fail retry\n"); return 0; }
    if (e.type == EV_SWIPE_R || (e.type == EV_TAP && hit(back, e.x, e.y))) { Serial.printf("[wifi] fail back\n"); return 1; }
  }
}

void wifiScreen() {
  ApInfo* ap = new ApInfo[24]; int n = 0, first = 0, scanCode = 0;
  char prevSsid[33] = "", prevPass[65] = ""; bool hadPrev = false;
  wifiSnap(prevSsid, sizeof(prevSsid), prevPass, sizeof(prevPass), &hadPrev);

  auto scan = [&]() {
    bool stay = wifiUp();
    tft.fillScreen(TH.bg);
    txt("SCANNING...", SCR_W / 2, 100, TH.fg, TH.title, textdatum_t::middle_center);
    if (stay) txt("STAYING ON THE CURRENT NETWORK", SCR_W / 2, 130, TH.dim, TH.small, textdatum_t::middle_center);
    g_uiWantsNet = true; bool locked = netLock(20000); g_uiWantsNet = false;
    n = 0; first = 0;
    if (!locked) {
      scanCode = -4;
      Serial.println("[wifi] scan: net lock timeout");
      return;
    }
    scanCode = wifiScanLocked();
    if (stay && hadPrev && !wifiUp()) wifiRestore(prevSsid, prevPass, true);
    if (scanCode < 0) { netUnlock(); return; }
    char saved[MAX_WIFI_SAVED][33]; int ns = wifiSavedList(saved, MAX_WIFI_SAVED);
    for (int i = 0; i < scanCode && n < 24; i++) {
      String s = WiFi.SSID(i); if (!s.length()) continue;
      int dup = -1; for (int k = 0; k < n; k++) if (s == ap[k].ssid) dup = k;
      if (dup >= 0) { ap[dup].rssi = max(ap[dup].rssi, (int)WiFi.RSSI(i)); continue; }
      strlcpy(ap[n].ssid, s.c_str(), 33); ap[n].rssi = WiFi.RSSI(i); ap[n].open = WiFi.encryptionType(i) == WIFI_AUTH_OPEN;
      ap[n].saved = false; for (int k = 0; k < ns; k++) if (s == saved[k]) ap[n].saved = true; n++;
    }
    WiFi.scanDelete();
    netUnlock();
    for (int i = 0; i < n; i++) for (int j = i + 1; j < n; j++) if (ap[j].rssi > ap[i].rssi) { ApInfo t = ap[i]; ap[i] = ap[j]; ap[j] = t; }
  };

  auto tryJoin = [&](const char* ssid, const char* pass, bool alreadySaved) -> bool {
    for (;;) {
      JoinResult r = wifiJoinUI(ssid, pass);
      if (r == JOIN_OK) {
        wifiSaveNetwork(ssid, pass);
        wifiSnap(prevSsid, sizeof(prevSsid), prevPass, sizeof(prevPass), &hadPrev);
        tft.fillScreen(TH.bg);
        txt("CONNECTED", SCR_W / 2, 100, TH.good, TH.title, textdatum_t::middle_center);
        txt(ssid, SCR_W / 2, 132, TH.fg, TH.body, textdatum_t::middle_center);
        if (wifiUp()) txt(WiFi.localIP().toString().c_str(), SCR_W / 2, 156, TH.dim, TH.body, textdatum_t::middle_center);
        delay(900);
        return true;
      }
      wifiRestore(prevSsid, prevPass, hadPrev);
      if (r == JOIN_CANCEL) return false;
      if (wifiFailUI(ssid, hadPrev) != 0) return false;   // Back
      // Retry: if this was a new password, try the same one again
      (void)alreadySaved;
    }
  };

  scan();
  const int top = 96, ih = 42, vis = (SCR_H - top) / ih;
  const Btn backBtn = {4, 2, 96, 42};
  const Btn calBtn  = {SCR_W - 100, 2, 96, 42};
  const Btn scanBtn = {SCR_W - 124, 50, 120, 40};
  bool redraw = true;
  for (;;) {
    if (redraw) {
      tft.startWrite(); tft.fillScreen(TH.bg);
      drawBtn(backBtn, "BACK");
      txt("WIFI", SCR_W / 2, 23, TH.fg, TH.title, textdatum_t::middle_center);
      drawBtn(calBtn, "CAL");
      tft.drawFastHLine(0, 46, SCR_W, TH.line);
      if (wifiUp()) {
        tft.setClipRect(8, 50, 180, 20);
        txt(WiFi.SSID().c_str(), 8, 52, TH.good, TH.body);
        tft.clearClipRect();
        txtf(8, 70, TH.dim, TH.small, textdatum_t::top_left, "%d dBm   %s", wifiRssi(), WiFi.localIP().toString().c_str());
      } else {
        txt("NOT CONNECTED", 8, 52, TH.warn, TH.body);
        txt("PICK A NETWORK BELOW", 8, 70, TH.dim, TH.small);
      }
      drawBtn(scanBtn, "RESCAN");
      tft.drawFastHLine(0, top - 2, SCR_W, TH.line);
      if (!n) {
        if (scanCode < 0) txtf(10, top + 12, TH.warn, TH.body, textdatum_t::top_left, "SCAN FAILED (CODE %d), TAP RESCAN", scanCode);
        else txt("NO NETWORKS FOUND", 10, top + 12, TH.low, TH.body);
      }
      for (int i = 0; i < vis && first + i < n; i++) {
        const ApInfo& a = ap[first + i]; int y = top + i * ih;
        bool cur = wifiUp() && WiFi.SSID() == a.ssid;
        if (cur) tft.fillRect(0, y, SCR_W, ih - 2, TH.panel);
        for (int b = 0; b < 4; b++) { int h = 3 + b * 3; tft.fillRect(8 + b * 4, y + 28 - h, 3, h, a.rssi > -90 + b * 12 ? TH.fg : TH.line); }
        txt(a.ssid, 32, y + 6, cur ? TH.good : (a.saved ? TH.good : TH.fg), TH.body);
        const char* tag = cur ? "ON" : (a.saved ? "SAVED" : (a.open ? "OPEN" : ""));
        if (tag[0]) txt(tag, SCR_W - 8, y + 6, cur ? TH.good : TH.dim, TH.small, textdatum_t::top_right);
        txtf(SCR_W - 8, y + 22, TH.low, TH.small, textdatum_t::top_right, "%d", a.rssi);
        if (!a.open && !cur) lockIcon(SCR_W - 70, y + 22, TH.dim);
        tft.drawFastHLine(8, y + ih - 1, SCR_W - 16, TH.line);
      }
      tft.endWrite();
      redraw = false;
    }
    TouchEv e{EV_NONE, 0, 0}; bool leave = false, bootCal = false;
    do {
      e = touchPoll(); uiIdle();
      if (g_serialWifiDone) { g_serialWifiDone = false; leave = true; break; }
      if (bootButton()) { bootCal = true; break; }
    } while (e.type == EV_NONE);
    if (leave) break;
    if (bootCal) { touchCalibrate(); redraw = true; continue; }
    if (e.type == EV_SWIPE_U) { first = min(max(0, n - vis), first + vis - 1); redraw = true; continue; }
    if (e.type == EV_SWIPE_D) { first = max(0, first - vis + 1); redraw = true; continue; }
    if (e.type == EV_SWIPE_R) break;
    if (e.type != EV_TAP) continue;
    if (hit(backBtn, e.x, e.y) || (e.y < 46 && e.x < 120)) { Serial.printf("[wifi] hit back\n"); break; }
    if (hit(calBtn, e.x, e.y) || (e.y < 46 && e.x > SCR_W - 110)) { Serial.printf("[wifi] hit calibrate\n"); touchCalibrate(); redraw = true; continue; }
    if (hit(scanBtn, e.x, e.y)) { Serial.printf("[wifi] hit rescan\n"); scan(); redraw = true; continue; }
    if (e.y < top) { Serial.printf("[wifi] miss %d,%d header\n", e.x, e.y); continue; }
    int k = first + (e.y - top) / ih;
    if (k < first || k >= first + vis || k < 0 || k >= n) {
      Serial.printf("[wifi] miss %d,%d (row %d of %d, first %d)\n", e.x, e.y, k, n, first);
      continue;
    }
    Serial.printf("[wifi] hit row %d '%s' at %d,%d\n", k, ap[k].ssid, e.x, e.y);
    ApInfo a = ap[k];
    redraw = true;
    if (wifiUp() && WiFi.SSID() == a.ssid) {
      const char* it[2] = {"KEEP THIS NETWORK", "FORGET AND DISCONNECT"};
      int c = menuRun(a.ssid, it, 2);
      if (c == 1) { wifiForget(a.ssid); ap[k].saved = false; hadPrev = false; prevSsid[0] = 0; }
      continue;
    }
    char pw[65] = "";
    if (a.saved) {
      const char* it[3] = {"CONNECT", "FORGET THIS NETWORK", "CHANGE PASSWORD"};
      int c = menuRun(a.ssid, it, 3);
      if (c == 1) { wifiForget(a.ssid); ap[k].saved = false; continue; }
      if (c < 0) continue;
      if (c == 0) {
        if (!wifiGetPass(a.ssid, pw, sizeof(pw))) continue;
        if (tryJoin(a.ssid, pw, true)) { ap[k].saved = true; break; }
        continue;
      }
      // c == 2 change password: fall through to keyboard
    }
    if (!a.open && !keyboardRun((String("PASSWORD FOR ") + a.ssid).c_str(), pw, sizeof(pw), true)) continue;
    if (tryJoin(a.ssid, pw, a.saved)) { ap[k].saved = true; break; }
    ap[k].saved = a.saved || wifiGetPass(a.ssid, pw, sizeof(pw));  // only marked saved if we stored it (on success)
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
    snprintf(l[2], 44, "WIFI SETUP: %s", wifiUp() ? WiFi.SSID().c_str() : "NOT CONNECTED");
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

// ------------------------------------------------------------------ SYSTEM PAGE
// Always reachable by swiping to the last page, the page picker, or Settings.
static const Btn SYS_WIFI = {16, 94, 288, 44};
static const Btn SYS_CAL  = {16, 146, 288, 44};
static const Btn SYS_SET  = {16, 198, 288, 40};

void pgSysDraw(bool) {
  clearContent();
  tft.startWrite();
  txt("WIFI", 16, 24, TH.dim, TH.small);
  if (wifiUp()) {
    txt(WiFi.SSID().c_str(), 16, 38, TH.good, TH.title);
    txtf(16, 62, TH.fg, TH.body, textdatum_t::top_left, "%d dBm", wifiRssi());
    txt(WiFi.localIP().toString().c_str(), 16, 78, TH.dim, TH.body);
  } else {
    txt("NOT CONNECTED", 16, 38, TH.warn, TH.title);
    txt("OPEN WIFI SETUP TO JOIN A NETWORK", 16, 66, TH.dim, TH.small);
  }
  drawBtn(SYS_WIFI, "WIFI SETUP");
  drawBtn(SYS_CAL, "CALIBRATE TOUCH");
  drawBtn(SYS_SET, "SETTINGS");
  tft.endWrite();
}

bool pgSysEv(const TouchEv& e) {
  if (e.type != EV_TAP) return false;
  if (hit(SYS_WIFI, e.x, e.y)) { wifiScreen(); requestFullRedraw(); return true; }
  if (hit(SYS_CAL,  e.x, e.y)) { touchCalibrate(); requestFullRedraw(); return true; }
  if (hit(SYS_SET,  e.x, e.y)) { settingsMenu(); requestFullRedraw(); return true; }
  return false;
}
