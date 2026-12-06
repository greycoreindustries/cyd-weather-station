// XPT2046 resistive touch over bit-banged SPI (CYD wires it to its own pins).
#include "ui.h"
#include <Preferences.h>

static inline uint16_t xfer(uint8_t cmd) {
  for (int i = 7; i >= 0; i--) {
    digitalWrite(PIN_TOUCH_MOSI, (cmd >> i) & 1);
    digitalWrite(PIN_TOUCH_CLK, HIGH); delayMicroseconds(1); digitalWrite(PIN_TOUCH_CLK, LOW); delayMicroseconds(1);
  }
  uint16_t v = 0;
  for (int i = 0; i < 16; i++) {
    digitalWrite(PIN_TOUCH_CLK, HIGH); delayMicroseconds(1);
    v = (v << 1) | digitalRead(PIN_TOUCH_MISO);
    digitalWrite(PIN_TOUCH_CLK, LOW); delayMicroseconds(1);
  }
  return v >> 4;   // 12-bit result (first bit is busy)
}

void touchBegin() {
  pinMode(PIN_TOUCH_CLK, OUTPUT); pinMode(PIN_TOUCH_MOSI, OUTPUT); pinMode(PIN_TOUCH_CS, OUTPUT);
  pinMode(PIN_TOUCH_MISO, INPUT); pinMode(PIN_TOUCH_IRQ, INPUT);
  digitalWrite(PIN_TOUCH_CS, HIGH); digitalWrite(PIN_TOUCH_CLK, LOW);
}

bool touchRaw(int& rx, int& ry, int& z) {
  if (digitalRead(PIN_TOUCH_IRQ) == HIGH) return false;   // IRQ goes low while pressed
  digitalWrite(PIN_TOUCH_CS, LOW);
  int z1 = xfer(0xB1), z2 = xfer(0xC1);
  z = z1 + 4095 - z2;
  long sx = 0, sy = 0;
  xfer(0x91); xfer(0xD1);   // discard first conversions
  for (int i = 0; i < 4; i++) { sy += xfer(0x91); sx += xfer(0xD1); }
  xfer(0x90);               // power down, keep IRQ enabled
  digitalWrite(PIN_TOUCH_CS, HIGH);
  rx = sx / 4; ry = sy / 4;
  return z > 350;
}

bool touchRead(int& x, int& y) {
  int rx, ry, z;
  if (!touchRaw(rx, ry, z)) return false;
  int a = S.calSwap ? ry : rx, b = S.calSwap ? rx : ry;
  x = map(a, S.cal[0], S.cal[1], 0, SCR_W - 1);
  y = map(b, S.cal[2], S.cal[3], 0, SCR_H - 1);
  x = constrain(x, 0, SCR_W - 1); y = constrain(y, 0, SCR_H - 1);
  return true;
}

// Gesture recogniser: tap, long press (700 ms, fires while still held), swipes.
TouchEv touchPoll() {
  static bool down = false, fired = false; static int sx, sy, lx, ly; static uint32_t t0, lastSeen;
  int x, y; TouchEv ev{EV_NONE, 0, 0};
  bool now = touchRead(x, y);
  uint32_t ms = millis();
  if (now) {
    lastSeen = ms;
    if (!down) { down = true; fired = false; sx = lx = x; sy = ly = y; t0 = ms; }
    else { lx = (lx * 3 + x) / 4; ly = (ly * 3 + y) / 4; }
    if (!fired && ms - t0 > 700 && abs(lx - sx) < 18 && abs(ly - sy) < 18) { fired = true; ev = {EV_LONG, (int16_t)sx, (int16_t)sy}; }
    return ev;
  }
  if (down && ms - lastSeen > 40) {      // released (with a little debounce)
    down = false;
    if (fired) return ev;
    int dx = lx - sx, dy = ly - sy;
    if (abs(dx) > 50 && abs(dx) > abs(dy) * 2) ev.type = dx < 0 ? EV_SWIPE_L : EV_SWIPE_R;
    else if (abs(dy) > 45 && abs(dy) > abs(dx) * 2) ev.type = dy < 0 ? EV_SWIPE_U : EV_SWIPE_D;
    else ev.type = EV_TAP;
    ev.x = sx; ev.y = sy;
  }
  return ev;
}

static void waitRelease() { int x, y; uint32_t t = millis(); while (millis() - t < 150) { if (touchRead(x, y)) t = millis(); delay(5); } }

static bool sampleAt(int px, int py, int& rx, int& ry) {
  tft.fillScreen(TH.bg);
  tft.drawLine(px - 10, py, px + 10, py, TH.fg); tft.drawLine(px, py - 10, px, py + 10, TH.fg);
  txt("TAP THE CROSS", SCR_W / 2, SCR_H / 2, TH.fg, TH.body, textdatum_t::middle_center);
  waitRelease();
  long ax = 0, ay = 0; int n = 0, z; uint32_t start = millis();
  while (n < 20 && millis() - start < 15000) { int x, y; if (touchRaw(x, y, z)) { ax += x; ay += y; n++; } delay(10); uiIdle(); }
  if (n < 20) return false;
  rx = ax / n; ry = ay / n; waitRelease(); return true;
}

void touchCalibrate() {
  int ax, ay, bx, by;
  if (!sampleAt(20, 20 + BAR_H, ax, ay) || !sampleAt(SCR_W - 20, SCR_H - 20, bx, by)) { toast("CALIBRATION TIMED OUT"); return; }
  // Which raw channel moves with screen X?
  bool swap = abs(by - ay) > abs(bx - ax);
  int x1 = swap ? ay : ax, x2 = swap ? by : bx, y1 = swap ? ax : ay, y2 = swap ? bx : by;
  // extrapolate from the 20 px insets to the full screen
  float kx = (x2 - x1) / float(SCR_W - 40), ky = (y2 - y1) / float(SCR_H - 40 - BAR_H);
  S.calSwap = swap;
  S.cal[0] = x1 - kx * 20; S.cal[1] = x2 + kx * 20;
  S.cal[2] = y1 - ky * (20 + BAR_H); S.cal[3] = y2 + ky * 20;
  settingsSave();
  toast("TOUCH CALIBRATED");
}
