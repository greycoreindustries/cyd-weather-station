// =====================================================================
//  CYD Weather Station  -  Greycore Industries
//  Elegoo CYD (ESP32-2432S028R) + GY-NEO6MV2 GPS
//
//  Controls (no on-screen theme/colour buttons any more):
//   * swipe left/right, or tap the left/right screen edge  -> previous/next page
//   * tap the [<] / [>] boxes in the status bar             -> previous/next page
//   * tap the rest of the top status bar                   -> page picker (drag or use the wide bar to scroll)
//   * long-press anywhere (0.7 s)                          -> page actions + SETTINGS + WIFI
//     (Set Home / Add Waypoint live here on MAP and GPS pages)
//   * swipe up/down                                        -> scroll / zoom where it makes sense
//   * System page (last in the list): Wi-Fi setup, calibrate, settings
// =====================================================================
#include "pages.h"
#include <cxxabi.h>
#include <typeinfo>

LGFX tft;
// The UI task also does TLS (image pages) and JPEG decoding: give it more than the 8 KB default.
SET_LOOP_TASK_STACK_SIZE(16 * 1024);

extern const int PAGE_GROK = 13;
extern const int PAGE_RADAR = 3, PAGE_VECTOR = 4, PAGE_SKY = 11, PAGE_QUAKES = 10;
Page PAGES[] = {
  {"Now",      pgNowDraw,    pgNowEv,    nullptr,     nullptr,     1000, true},
  {"Forecast", pgFcDraw,     pgFcEv,     nullptr,     nullptr,     0,    true},
  {"Alerts",   pgAlertsDraw, pgAlertsEv, nullptr,     nullptr,     0,    true},
  {"Radar",    pgRadarDraw,  pgRadarEv,  pgRadarMenu, pgRadarPick, 30000, false},
  {"Storm Vec",pgVecDraw,    pgVecEv,    nullptr,     nullptr,     0,    true},
  {"Map",      pgMapDraw,    pgMapEv,    pgMapMenu,   pgMapPick,   2000, false},
  {"GPS",      pgGpsDraw,    pgGpsEv,       pgGpsMenu,   pgGpsPick,   1000, false},
  {"Space Wx", pgSpaceDraw,  nullptr,    nullptr,     nullptr,     0,    true},
  {"CME",      pgCmeDraw,    nullptr,    nullptr,     nullptr,     0,    true},
  {"Sun",      pgSunDraw,    pgSunEv,    nullptr,     nullptr,     60000, false},
  {"Quakes",   pgQuakeDraw,  pgQuakeEv,  nullptr,     nullptr,     0,    true},
  {"Sky",      pgSkyDraw,    nullptr,    nullptr,     nullptr,     0,    true},
  {"Launch",   pgLaunchDraw, nullptr,    nullptr,     nullptr,     1000, true},
  {"Grok",     pgGrokDraw,   pgGrokEv,   nullptr,     nullptr,     40,   false},   // 25 fps tick for the face; the page redraws its text itself
  {"System",   pgSysDraw,    pgSysEv,    nullptr,     nullptr,     1000, true},
};

const int NUM_PAGES = sizeof(PAGES) / sizeof(PAGES[0]);
int g_page = 0;
static bool g_full = true;
void requestFullRedraw() { g_full = true; }

static void bootScreen(const char* msg) {
  tft.fillScreen(TH.bg);
  txt("CYD WEATHER STATION", SCR_W / 2, 90, TH.fg, TH.title, textdatum_t::middle_center);
  txt("GREYCORE INDUSTRIES", SCR_W / 2, 114, TH.dim, TH.small, textdatum_t::middle_center);
  tft.drawFastHLine(60, 128, 200, TH.line);
  txt(msg, SCR_W / 2, 146, TH.low, TH.body, textdatum_t::middle_center);
}

static void goPage(int p) { g_page = (p + NUM_PAGES) % NUM_PAGES; g_pageVisible = g_page; g_full = true; }

static void contextMenu(const TouchEv& at) {
  const char* items[16]; int n = 0;
  const Page& P = PAGES[g_page];
  if (P.menu) n = P.menu(items);
  int pageItems = n;
  items[n++] = S.theme == THEME_AMBER ? "THEME -> MISSION B/W" : "THEME -> GREYCORE AMBER";
  items[n++] = "SETTINGS...";
  items[n++] = "WIFI...";
  int c = menuRun(P.name, items, n);
  if (c < 0) { g_full = true; return; }
  if (c < pageItems) { g_full = true; P.menuPick(c, at); return; }
  c -= pageItems;
  if (c == 0) { S.theme = S.theme == THEME_AMBER ? THEME_SPACE : THEME_AMBER; themeApply(); settingsSave(); }
  if (c == 1) settingsMenu();
  if (c == 2) wifiScreen();
  g_full = true;
}

static void pagePicker() {
  const char* names[NUM_PAGES]; static char buf[NUM_PAGES][24];
  for (int i = 0; i < NUM_PAGES; i++) { snprintf(buf[i], sizeof(buf[i]), "%2d  %s", i + 1, up(PAGES[i].name)); names[i] = buf[i]; }
  int c = menuRun("GO TO PAGE", names, NUM_PAGES, g_page);
  if (c >= 0) goPage(c); else g_full = true;
}

void setup() {
  Serial.begin(115200);
  diagBegin();
  pinMode(PIN_LED_R, OUTPUT); pinMode(PIN_LED_G, OUTPUT); pinMode(PIN_LED_B, OUTPUT); ledSet(false, false, false);
  if (PIN_AMP_EN >= 0) { pinMode(PIN_AMP_EN, OUTPUT); digitalWrite(PIN_AMP_EN, HIGH); }   // speaker amp off until a beep
  analogSetPinAttenuation(PIN_LDR, ADC_0db);
  dataInit();
  settingsLoad();
  themeApply();
  tft.init(); tft.setRotation(1); tft.setBrightness(200);
  touchBegin();
  bootScreen("STARTING...");
  storageBegin();
  pointsLoad();
  gpsBegin();
  bootScreen(g_sdOk ? "SD CARD OK" : "NO SD CARD - MAP TILES/CACHE OFF");
  netBegin();
  // Touch calibration: runs automatically until it has been saved once. Later boots:
  // hold the screen (or the BOOT button) while the splash is up to run it again.
  // Serial Monitor (115200, Newline): type "help", "cal", "touch" or "wifi" at any time.
  {
    Serial.println("[boot] Serial fallback: type 'help' (line ending Newline). BOOT button at power-up = calibrate.");
    bool bootHeld = bootButton();
    bootScreen(!touchOk() ? "NO TOUCH? HOLD BOOT / USE SERIAL" : S.calibrated ? "HOLD SCREEN OR BOOT = CALIBRATE" : "TAP THE CROSSES TO CALIBRATE");
    uint32_t t0 = millis(); bool held = false; int x, y;
    uint32_t window = S.calibrated ? 1500 : 800;
    while (millis() - t0 < window) {
      if (touchRead(x, y) || bootButton()) held = true;
      serialCliPoll();
      delay(20);
    }
    if (!S.calibrated || held || bootHeld) {
      // if the self-test could not talk to the chip, do not make the user wait a minute for timeouts
      touchCalibrate(touchOk() ? 15000 : 6000);
    }
  }
  // first run: no saved WiFi -> open the WiFi screen straight away
  char saved[MAX_WIFI_SAVED][33];
  if (!wifiSavedList(saved, MAX_WIFI_SAVED)) { delay(400); wifiScreen(); }
  goPage(0);
}

static void loopBody() {
  gpsLoop();
  serialCliPoll();
  static uint32_t lastGen = 0, lastTick = 0, lastBar = 0, lastTakeoverCheck = 0;
  // input
  TouchEv e = touchPoll();
  if (e.type != EV_NONE) {
    const Page& P = PAGES[g_page];
    bool handled = false;
    if (e.type == EV_SWIPE_L) { goPage(g_page + 1); handled = true; }
    else if (e.type == EV_SWIPE_R) { goPage(g_page - 1); handled = true; }
    else if (e.type == EV_LONG) { contextMenu(e); handled = true; }
    // header arrow boxes: generous hit zones (the bar itself is only 16 px tall)
    else if (e.type == EV_TAP && e.y < BAR_H + 10 && e.x < 32) { goPage(g_page - 1); handled = true; }
    else if (e.type == EV_TAP && e.y < BAR_H + 10 && e.x >= g_barNextX - 6 && e.x < g_barNextX + 30) { goPage(g_page + 1); handled = true; }
    else if (e.type == EV_TAP && e.y < BAR_H + 4) { pagePicker(); handled = true; }
    else if (e.type == EV_TAP && e.x < EDGE_W) { goPage(g_page - 1); handled = true; }
    else if (e.type == EV_TAP && e.x > SCR_W - EDGE_W) { goPage(g_page + 1); handled = true; }
    if (!handled && P.onEvent) P.onEvent(e);
  }
  if (g_page != PAGE_GROK) pgGrokLeave();      // the Grok face frees its buffers the moment the page is left (no-op otherwise)
  // severe weather takeover has priority over everything
  if (millis() - lastTakeoverCheck > 1000) { lastTakeoverCheck = millis(); takeoverCheck(); }
  alertIndicators();
  if (toastExpired()) g_full = true;
  // drawing
  const Page& P = PAGES[g_page];
  if (g_full) {
    g_full = false; lastGen = g_dataGen; lastTick = millis();
    statusBar(P.name, g_page, NUM_PAGES, true);
    P.draw(true);
    statusBar(P.name, g_page, NUM_PAGES, true);
  } else {
    if (P.redrawOnData && lastGen != g_dataGen) { lastGen = g_dataGen; P.draw(true); lastTick = millis(); }
    else if (P.tickMs && millis() - lastTick >= P.tickMs) { lastTick = millis(); P.draw(false); }
  }
  if (millis() - lastBar > 500) { lastBar = millis(); statusBar(P.name, g_page, NUM_PAGES, false); }
  delay(5);
}

// Any exception escaping one UI pass is logged and the pass dropped, instead of killing the firmware.
void loop() {
  try { loopBody(); }
  catch (...) {
    const std::type_info* t = abi::__cxa_current_exception_type();
    Serial.printf("[ui] exception %s free=%u max=%u\n", t ? t->name() : "?", ESP.getFreeHeap(), ESP.getMaxAllocHeap());
    g_full = true; delay(50);
  }
}
