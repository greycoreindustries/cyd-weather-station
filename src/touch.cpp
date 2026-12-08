// XPT2046 resistive touch, bit-banged on its own pins (CYD / Elegoo E32R28T wire the
// touch controller to IO25 CLK, IO32 DIN, IO39 DOUT, IO33 CS, IO36 IRQ - not the
// display bus; VSPI stays free for the SD card).
//
// Pin source : https://www.lcdwiki.com/2.8inch_ESP32-32E_Display
//              http://wiki.elegoo.com/oshw-parts-%26-accessories/esp32-dispaly-rgbtouch
// Protocol   : XPT2046 datasheet; same command bytes and bit order as Elegoo's
//              TFT_Touch demo (Bodmer/TFT_Touch) and Paul Stoffregen's XPT2046_Touchscreen.
//
// The driver does not trust one sampling convention. Every frame is read twice
// (right after each rising edge and right after each falling edge) and, at boot, a
// chip-internal temperature reading (TEMP0, about 600 mV = ~980 counts) tells us which
// clock phase / bit offset / bit delay decodes correctly. That works with NO touch.
#include "ui.h"

#ifndef TOUCH_PD
#define TOUCH_PD 0              // 0 = power down between conversions (Elegoo demo); 1 = ADC stays on (Paul's lib)
#endif
#define CMD_Y     (0x90 | TOUCH_PD)   // A2..A0 = 001
#define CMD_X     (0xD0 | TOUCH_PD)   // A2..A0 = 101
#define CMD_Z1    (0xB0 | TOUCH_PD)   // 011
#define CMD_Z2    (0xC0 | TOUCH_PD)   // 100
#define CMD_TEMP0 0x87                // 000, 12-bit, single-ended, reference + ADC on
#define TOUCH_Z_MIN 150
#define TOUCH_SPREAD_MAX 140          // max difference between the 3 samples of one touch

static uint8_t g_phase = 1;      // 1 = sample after falling edge, 0 = after rising edge
static int8_t  g_shift = 0;      // bit offset relative to nominal (-1, 0, +1)
static uint8_t g_us = 0;         // delay per clock half-period
static bool g_ok = false;        // self-test decoded TEMP0 sensibly
static bool g_ignoreIrq = false; // IRQ stuck low at idle: poll the chip instead
static int g_rx, g_ry, g_z, g_z1, g_z2;

bool touchOk() { return g_ok; }
bool bootButton() { return digitalRead(PIN_BOOT) == LOW; }

static inline void hd(uint8_t us) { if (us) delayMicroseconds(us); }

// One 24-clock frame: 8 command bits, then 16 clocks. CS must already be low.
// r[k]/f[k] = MISO sampled after the rising / falling edge of clock 9+k.
static void frame(uint8_t cmd, uint8_t us, uint8_t* r, uint8_t* f) {
  for (int i = 7; i >= 0; i--) {
    digitalWrite(PIN_TOUCH_MOSI, (cmd >> i) & 1);
    digitalWrite(PIN_TOUCH_CLK, HIGH); hd(us);
    digitalWrite(PIN_TOUCH_CLK, LOW);  hd(us);
  }
  digitalWrite(PIN_TOUCH_MOSI, LOW);
  for (int k = 0; k < 16; k++) {
    digitalWrite(PIN_TOUCH_CLK, HIGH); hd(us); r[k] = digitalRead(PIN_TOUCH_MISO);
    digitalWrite(PIN_TOUCH_CLK, LOW);  hd(us); f[k] = digitalRead(PIN_TOUCH_MISO);
  }
}

static bool startIdx(uint8_t phase, int shift, int& s) { s = (phase ? 0 : 1) + shift; return s >= 0 && s + 12 <= 16; }
static uint16_t decode(const uint8_t* r, const uint8_t* f, uint8_t phase, int shift) {
  int s; if (!startIdx(phase, shift, s)) return 0;
  const uint8_t* b = phase ? f : r; uint16_t v = 0;
  for (int i = 0; i < 12; i++) v = (v << 1) | (b[s + i] & 1);
  return v;
}

static uint16_t readCmd(uint8_t cmd) {
  uint8_t r[16], f[16];
  digitalWrite(PIN_TOUCH_CS, LOW);
  frame(cmd, g_us, r, f);
  digitalWrite(PIN_TOUCH_CS, HIGH);
  return decode(r, f, g_phase, g_shift);
}

static void bits(const uint8_t* b, char* out) { for (int i = 0; i < 16; i++) out[i] = b[i] ? '1' : '0'; out[16] = 0; }

void touchSelfTest(bool verbose) {
  g_ignoreIrq = false;
  int irqIdle = digitalRead(PIN_TOUCH_IRQ);
  Serial.printf("[touch] selftest pins clk=%d mosi=%d miso=%d cs=%d irq=%d boot=%d | irq idle=%d (1 = normal)\n",
                PIN_TOUCH_CLK, PIN_TOUCH_MOSI, PIN_TOUCH_MISO, PIN_TOUCH_CS, PIN_TOUCH_IRQ, PIN_BOOT, irqIdle);
  if (irqIdle == LOW) { g_ignoreIrq = true; Serial.println("[touch] IRQ reads LOW with no touch: ignoring IRQ and polling the chip"); }

  static const uint8_t us[3] = {0, 1, 4};
  bool found = false; int foundTemp = 0;
  for (int ui = 0; ui < 3 && !found; ui++) {
    uint8_t R[6][16], F[6][16];
    for (int n = 0; n < 6; n++) {
      digitalWrite(PIN_TOUCH_CS, LOW); frame(CMD_TEMP0, us[ui], R[n], F[n]); digitalWrite(PIN_TOUCH_CS, HIGH);
      delayMicroseconds(40);
    }
    if (verbose || ui == 0) {
      char a[17], b[17]; bits(R[5], a); bits(F[5], b);
      Serial.printf("[touch] TEMP0 frame us=%u  after-rise=%s  after-fall=%s\n", us[ui], a, b);
    }
    for (int ph = 1; ph >= 0 && !found; ph--) for (int sh = 0; sh != 2 && !found; sh = (sh == 0 ? -1 : (sh == -1 ? 1 : 2))) {
      int s; if (!startIdx(ph, sh, s)) continue;
      int mn = 99999, mx = -1; bool good = true;
      for (int n = 0; n < 6; n++) {
        int v = decode(R[n], F[n], ph, sh); mn = min(mn, v); mx = max(mx, v);
        if (v < 700 || v > 1400) good = false;
      }
      if (good && mx - mn <= 80) { g_us = us[ui]; g_phase = ph; g_shift = sh; found = true; foundTemp = (mn + mx) / 2; }
    }
  }
  g_ok = found;
  if (!found) { g_us = 0; g_phase = 1; g_shift = 0; }
  Serial.printf("[touch] decode %s: us=%u sample=after-%s shift=%d temp0=%d (expect ~700..1400)\n",
                found ? "OK" : "FAILED (no phase/offset gave a plausible TEMP0; wiring or chip not answering - using defaults)",
                g_us, g_phase ? "fall" : "rise", g_shift, foundTemp);
  // idle samples, no touch needed
  for (int i = 0; i < 4; i++) {
    uint16_t z1 = readCmd(CMD_Z1), z2 = readCmd(CMD_Z2), y = readCmd(CMD_Y), x = readCmd(CMD_X);
    Serial.printf("[touch] idle sample %d: x=%u y=%u z1=%u z2=%u irq=%d\n", i, x, y, z1, z2, digitalRead(PIN_TOUCH_IRQ));
    delay(20);
  }
  readCmd(CMD_Y);   // leave the chip in power-down with PENIRQ enabled
}

void touchBegin() {
  pinMode(PIN_TOUCH_CLK, OUTPUT); pinMode(PIN_TOUCH_MOSI, OUTPUT); pinMode(PIN_TOUCH_CS, OUTPUT);
  pinMode(PIN_TOUCH_MISO, INPUT); pinMode(PIN_TOUCH_IRQ, INPUT); pinMode(PIN_BOOT, INPUT_PULLUP);
  digitalWrite(PIN_TOUCH_CS, HIGH); digitalWrite(PIN_TOUCH_CLK, LOW); digitalWrite(PIN_TOUCH_MOSI, LOW);
  delay(10);
  touchSelfTest(false);
}

static uint32_t g_lastRejectLog = 0;
static void reject(const char* why, int a, int b) {
  uint32_t ms = millis();
  if (ms - g_lastRejectLog < 400) return;
  g_lastRejectLog = ms;
  Serial.printf("[touch] reject %s (%d, %d) z1=%d z2=%d\n", why, a, b, g_z1, g_z2);
}

static int median3(int a, int b, int c) { return max(min(a, b), min(max(a, b), c)); }

bool touchRaw(int& rx, int& ry, int& z) {
  if (!g_ignoreIrq && digitalRead(PIN_TOUCH_IRQ) == HIGH) return false;   // IRQ goes low while pressed
  g_z1 = readCmd(CMD_Z1); g_z2 = readCmd(CMD_Z2);
  z = g_z1 + 4095 - g_z2; g_z = z;
  if (z > 4095 || g_z1 > 4095 || g_z2 > 4095) { reject("z above 4095", z, 0); return false; }
  if (z < TOUCH_Z_MIN) return false;                                       // light/no contact, not an error
  readCmd(CMD_Y); readCmd(CMD_X);                                           // first conversions are noisy
  int ys[3], xs[3];
  for (int i = 0; i < 3; i++) { ys[i] = readCmd(CMD_Y); xs[i] = readCmd(CMD_X); }
  int xmin = min(xs[0], min(xs[1], xs[2])), xmax = max(xs[0], max(xs[1], xs[2]));
  int ymin = min(ys[0], min(ys[1], ys[2])), ymax = max(ys[0], max(ys[1], ys[2]));
  if (xmax - xmin > TOUCH_SPREAD_MAX || ymax - ymin > TOUCH_SPREAD_MAX) { reject("unsteady", xmax - xmin, ymax - ymin); return false; }
  rx = median3(xs[0], xs[1], xs[2]); ry = median3(ys[0], ys[1], ys[2]);
  if (rx <= 8 || ry <= 8 || rx >= 4087 || ry >= 4087) { reject("at the rails", rx, ry); return false; }
  if (xmax == xmin && ymax == ymin && rx == ry) { reject("x==y constant", rx, ry); return false; }
  g_rx = rx; g_ry = ry;
  return true;
}

static void mapRaw(int rx, int ry, int& x, int& y) {
  int a = S.calSwap ? ry : rx, b = S.calSwap ? rx : ry;
  int x0 = S.cal[0], x1 = S.cal[1], y0 = S.cal[2], y1 = S.cal[3];
  if (x0 == x1) x1 = x0 + 1;
  if (y0 == y1) y1 = y0 + 1;
  x = map(a, x0, x1, 0, SCR_W - 1);
  y = map(b, y0, y1, 0, SCR_H - 1);
  if (S.calInvX) x = SCR_W - 1 - x;
  if (S.calInvY) y = SCR_H - 1 - y;
  x = constrain(x, 0, SCR_W - 1); y = constrain(y, 0, SCR_H - 1);
}

bool touchRead(int& x, int& y) {
  int rx, ry, z;
  if (!touchRaw(rx, ry, z)) return false;
  mapRaw(rx, ry, x, y);
  return true;
}

static const char* evName(EvType t) {
  switch (t) {
    case EV_TAP: return "TAP"; case EV_LONG: return "LONG";
    case EV_SWIPE_L: return "SWIPE_L"; case EV_SWIPE_R: return "SWIPE_R";
    case EV_SWIPE_U: return "SWIPE_U"; case EV_SWIPE_D: return "SWIPE_D";
    default: return "NONE";
  }
}

static void logTouch(const char* tag, int x, int y) {
  Serial.printf("[touch] %s raw=%d,%d z=%d (z1=%d z2=%d) -> %d,%d  swap=%d inv=%d,%d cal=%d,%d,%d,%d\n",
                tag, g_rx, g_ry, g_z, g_z1, g_z2, x, y,
                S.calSwap ? 1 : 0, S.calInvX ? 1 : 0, S.calInvY ? 1 : 0,
                S.cal[0], S.cal[1], S.cal[2], S.cal[3]);
}

void touchLiveDump(uint32_t ms) {
  Serial.println("[touch] live: touch the screen now (corners and centre)...");
  uint32_t t0 = millis(), last = 0;
  while (millis() - t0 < ms) {
    int rx, ry, z;
    if (touchRaw(rx, ry, z) && millis() - last > 120) {
      last = millis(); int x, y; mapRaw(rx, ry, x, y);
      Serial.printf("[touch] live raw=%d,%d z=%d -> %d,%d\n", rx, ry, z, x, y);
    }
    delay(5);
  }
  Serial.println("[touch] live: done");
}

// Gesture recogniser: tap, long press (700 ms, fires while still held), swipes.
// Gesture rules (update 8): a TAP is a short press (< 600 ms) that never strays more than TAP_SLOP px from where it
// started. Anything that moved further is a drag: it becomes a swipe if it ends far enough in one direction, otherwise
// it is dropped. Before, any release that was not a full swipe counted as a tap at the start point, so a half scroll
// selected whatever was under the finger.
#define TAP_SLOP 16
#define TAP_MAX_MS 600
static bool t_down = false, t_fired = false; static int t_sx, t_sy, t_lx, t_ly, t_dev; static uint32_t t_t0, t_last;
void touchReset() { t_down = false; t_fired = false; }
TouchEv touchPoll() {
  int x, y; TouchEv ev{EV_NONE, 0, 0};
  bool now = touchRead(x, y);
  uint32_t ms = millis();
  if (now) {
    t_last = ms;
    if (!t_down) { t_down = true; t_fired = false; t_sx = t_lx = x; t_sy = t_ly = y; t_t0 = ms; t_dev = 0; logTouch("down", x, y); }
    else { t_lx = (t_lx * 3 + x) / 4; t_ly = (t_ly * 3 + y) / 4; t_dev = max(t_dev, max(abs(t_lx - t_sx), abs(t_ly - t_sy))); }
    if (!t_fired && ms - t_t0 > 700 && t_dev < 18) {
      t_fired = true; ev = {EV_LONG, (int16_t)t_sx, (int16_t)t_sy};
      Serial.printf("[touch] LONG %d,%d\n", ev.x, ev.y);
    }
    return ev;
  }
  if (t_down && ms - t_last > 40) {      // released (with a little debounce)
    t_down = false;
    if (t_fired) return ev;
    int dx = t_lx - t_sx, dy = t_ly - t_sy; uint32_t dur = t_last - t_t0;
    if (abs(dx) > 50 && abs(dx) > abs(dy) * 2) ev.type = dx < 0 ? EV_SWIPE_L : EV_SWIPE_R;
    else if (abs(dy) > 45 && abs(dy) > abs(dx) * 2) ev.type = dy < 0 ? EV_SWIPE_U : EV_SWIPE_D;
    else if (t_dev <= TAP_SLOP && dur < TAP_MAX_MS) ev.type = EV_TAP;
    else { Serial.printf("[touch] drag ignored (moved %d px, %lu ms)\n", t_dev, (unsigned long)dur); return ev; }
    ev.x = t_sx; ev.y = t_sy;
    Serial.printf("[touch] %s %d,%d\n", evName(ev.type), ev.x, ev.y);
  }
  return ev;
}

// ------------------------------------------------------------------ calibration
static void waitRelease() { int x, y; uint32_t t = millis(); while (millis() - t < 150) { if (touchRead(x, y)) t = millis(); delay(5); } }
static void waitBootRelease() { while (bootButton()) delay(10); delay(30); }

// returns 1 ok, 0 timeout/bad data, -1 cancelled with BOOT
static int sampleAt(int px, int py, int& rx, int& ry, uint32_t timeoutMs) {
  for (int attempt = 0; attempt < 2; attempt++) {
    tft.fillScreen(TH.bg);
    tft.drawLine(px - 10, py, px + 10, py, TH.fg); tft.drawLine(px, py - 10, px, py + 10, TH.fg);
    tft.drawCircle(px, py, 12, TH.line);
    txt(attempt ? "HOLD STEADY - AGAIN" : "TAP THE CROSS", SCR_W / 2, SCR_H / 2, TH.fg, TH.body, textdatum_t::middle_center);
    txt("BOOT = CANCEL", SCR_W / 2, SCR_H / 2 + 18, TH.dim, TH.small, textdatum_t::middle_center);
    waitRelease();
    long ax = 0, ay = 0; int n = 0, z, mnx = 9999, mxx = 0, mny = 9999, mxy = 0; uint32_t start = millis();
    while (n < 20 && millis() - start < timeoutMs) {
      if (bootButton()) { waitBootRelease(); return -1; }
      int x, y;
      if (touchRaw(x, y, z)) { ax += x; ay += y; n++; mnx = min(mnx, x); mxx = max(mxx, x); mny = min(mny, y); mxy = max(mxy, y); }
      delay(10); uiIdle(); serialCliPoll();
    }
    if (n < 20) return 0;
    rx = ax / n; ry = ay / n;
    Serial.printf("[touch] cal corner %d,%d raw avg %d,%d spread %d,%d\n", px, py, rx, ry, mxx - mnx, mxy - mny);
    waitRelease();
    if (mxx - mnx <= 160 && mxy - mny <= 160) return 1;
  }
  return 0;
}

bool touchCalibrate(uint32_t cornerTimeoutMs) {
  // Four corners so swap and invert can be detected reliably.
  const int cx[4] = {20, SCR_W - 20, 20, SCR_W - 20};
  const int cy[4] = {20 + BAR_H, 20 + BAR_H, SCR_H - 20, SCR_H - 20};
  int rx[4], ry[4];
  Serial.println("[touch] calibration: tap each cross (top-left, top-right, bottom-left, bottom-right). BOOT cancels.");
  for (int i = 0; i < 4; i++) {
    int r = sampleAt(cx[i], cy[i], rx[i], ry[i], cornerTimeoutMs);
    if (r < 0) { toast("CALIBRATION CANCELLED"); Serial.println("[touch] calibration cancelled"); return false; }
    if (r == 0) {
      toast(g_ok ? "NO TAP SEEN - TRY CAL AGAIN" : "TOUCH NOT RESPONDING");
      Serial.printf("[touch] calibration failed at corner %d (no valid taps). %s\n", i,
                    g_ok ? "Sensor looked fine at boot; tap the cross harder / use a stylus." : "Self-test failed too: check [touch] selftest lines above.");
      return false;
    }
  }
  // Moving left->right: whichever raw channel changes more is screen X.
  int dRx = (rx[1] + rx[3]) - (rx[0] + rx[2]);
  int dRy = (ry[1] + ry[3]) - (ry[0] + ry[2]);
  bool swap = abs(dRy) > abs(dRx);
  auto rawX = [&](int i) { return swap ? ry[i] : rx[i]; };
  auto rawY = [&](int i) { return swap ? rx[i] : ry[i]; };
  int left = (rawX(0) + rawX(2)) / 2, right = (rawX(1) + rawX(3)) / 2;
  int top  = (rawY(0) + rawY(1)) / 2, bottom = (rawY(2) + rawY(3)) / 2;
  float kx = (right - left) / float(SCR_W - 40);
  float ky = (bottom - top) / float(SCR_H - 40 - BAR_H);
  // The four taps must span a sane part of the 12-bit range, otherwise the sensor is feeding us junk.
  if (abs(right - left) < 1200 || abs(bottom - top) < 900) {
    toast("BAD CALIBRATION - TRY AGAIN", TH.warn);
    Serial.printf("[touch] calibration rejected: span x=%d y=%d too small (corners raw %d,%d %d,%d %d,%d %d,%d)\n",
                  abs(right - left), abs(bottom - top), rx[0], ry[0], rx[1], ry[1], rx[2], ry[2], rx[3], ry[3]);
    return false;
  }
  S.calSwap = swap; S.calInvX = false; S.calInvY = false;   // inversion is baked into the endpoint order
  S.cal[0] = (int16_t)(left - kx * 20);
  S.cal[1] = (int16_t)(right + kx * 20);
  S.cal[2] = (int16_t)(top - ky * (20 + BAR_H));
  S.cal[3] = (int16_t)(bottom + ky * 20);
  S.calibrated = true;
  settingsSave();
  Serial.printf("[touch] calibration saved swap=%d cal=%d,%d,%d,%d\n", swap, S.cal[0], S.cal[1], S.cal[2], S.cal[3]);
  toast("TOUCH CALIBRATED");
  return true;
}
