#include "ui.h"
#include <stdarg.h>

Theme TH;
static inline uint16_t C(uint32_t rgb) { return lgfx::color565(rgb >> 16, (rgb >> 8) & 0xFF, rgb & 0xFF); }

void themeApply() {
  if (S.theme == THEME_AMBER) {
    // Greycore retro-future: amber phosphor on black
    TH = { C(0x000000), C(0xFFB000), C(0xB37B00), C(0x4A3300), C(0x140C00), C(0xFF2A1A), C(0xFF6A00), C(0x3FA9FF), C(0x7A5A1A), C(0xFFD27F),
           &fonts::FreeMonoBold9pt7b, &fonts::Font2, &fonts::Font0, &fonts::Font4, &fonts::Font7, true };
  } else {
    // Mission-control minimal: white and greys on black, thin lines
    TH = { C(0x000000), C(0xFFFFFF), C(0xA0A4A8), C(0x3A3D40), C(0x0E1012), C(0xFF3B30), C(0xFF9F0A), C(0x3A8DFF), C(0x6E7378), C(0x30D158),
           &fonts::FreeSansBold9pt7b, &fonts::Font2, &fonts::Font0, &fonts::Orbitron_Light_24, &fonts::Orbitron_Light_32, false };
  }
}

uint16_t levelColor(uint8_t l) {
  switch (l) { case 0: return TH.low; case 1: return TH.info; case 2: return TH.caution; default: return TH.warn; }
}

const char* up(const char* s) {
  static char buf[4][96]; static int k = 0;
  char* b = buf[k = (k + 1) & 3]; size_t i = 0;
  for (; s && s[i] && i < sizeof(buf[0]) - 1; i++) b[i] = toupper((unsigned char)s[i]);
  b[i] = 0; return b;
}

void txt(const char* s, int x, int y, uint16_t col, const lgfx::IFont* f, textdatum_t d) {
  tft.setFont(f); tft.setTextDatum(d); tft.setTextColor(col); tft.setTextSize(1);
  tft.drawString(s, x, y);
}
void txtf(int x, int y, uint16_t col, const lgfx::IFont* f, textdatum_t d, const char* fmt, ...) {
  char b[128]; va_list a; va_start(a, fmt); vsnprintf(b, sizeof(b), fmt, a); va_end(a);
  txt(b, x, y, col, f, d);
}

// Greedy word wrap. Returns the y after the last drawn line.
int wrapText(const char* s, int x, int y, int w, int maxY, const lgfx::IFont* f, uint16_t col, int skip, int* total) {
  tft.setFont(f); tft.setTextDatum(textdatum_t::top_left); tft.setTextColor(col); tft.setTextSize(1);
  int lh = tft.fontHeight() + 1, line = 0;
  char cur[80]; const char* p = s;
  while (p && *p) {
    if (*p == '\n') { if (line >= skip && y + lh <= maxY) y += lh / 2; line++; p++; continue; }
    // build one line
    int n = 0; const char* lastSpace = nullptr; int lastN = 0;
    const char* q = p;
    while (*q && *q != '\n' && n < 79) {
      cur[n] = *q; cur[n + 1] = 0;
      if (tft.textWidth(cur) > w) break;
      if (*q == ' ') { lastSpace = q; lastN = n; }
      n++; q++;
    }
    if (*q && *q != '\n' && lastSpace && n < 79) { n = lastN; q = lastSpace + 1; }
    else if (*q && *q != '\n' && n == 0) { n = 1; q = p + 1; }
    cur[n] = 0;
    if (line >= skip) {
      if (y + lh <= maxY) { tft.drawString(cur, x, y); y += lh; }
    }
    line++;
    p = q;
    if (*p == '\n') p++;
  }
  if (total) *total = line;
  return y;
}

void degreeMark(int x, int y, int r, uint16_t col) { tft.drawCircle(x, y, r, col); if (r > 2) tft.drawCircle(x, y, r - 1, col); }
void clearContent() { tft.fillRect(0, BAR_H, SCR_W, SCR_H - BAR_H, TH.bg); }
void hline(int y, uint16_t col) { tft.drawFastHLine(0, y, SCR_W, col == 0xFFFF ? TH.line : col); }
void label(int x, int y, const char* k, const char* v, uint16_t vc) {
  txt(up(k), x, y, TH.dim, TH.small);
  txt(v, x, y + 9, vc ? vc : TH.fg, TH.body);
}

// ---------------------------------------------------------------- status bar
int16_t g_barNextX = 120;
void statusBar(const char* name, int idx, int count, bool force) {
  static char last[64] = "";
  char tbuf[8] = "--:--";
  if (timeValid()) fmtLocalTime(nowUtc(), tbuf, sizeof(tbuf), "%H:%M");
  uint8_t alertLvl = 0; { DataLock l; for (int i = 0; i < AL.n; i++) alertLvl = max(alertLvl, AL.a[i].level);
    for (int i = 0; i < SBW.n; i++) if (SBW.w[i].ph[0] == 'T' && SBW.w[i].ph[1] == 'O' && SBW.w[i].distMi < TOR_BANNER_MI) alertLvl = max<uint8_t>(alertLvl, 3); }
  bool blink = (millis() / 500) & 1;
  int rssi = wifiUp() ? wifiRssi() : 0;
  char sig[64]; snprintf(sig, sizeof(sig), "%s|%d|%s|%d|%d|%d|%d|%d|%d", name, idx, tbuf, alertLvl, alertLvl >= 3 ? blink : 0, G.fix, G.satsUsed, rssi / 10, S.theme);
  if (!force && !strcmp(sig, last)) return;
  strcpy(last, sig);
  tft.startWrite();
  tft.fillRect(0, 0, SCR_W, BAR_H, alertLvl >= 3 && blink ? TH.warn : TH.bg);
  uint16_t fg = alertLvl >= 3 && blink ? C(0xFFFFFF) : TH.fg;
  // [<] NAME [>]: tap the boxes to step pages (hit zones are taller than the 16 px bar, see main.cpp)
  auto arrowBox = [&](int bx, bool left) {
    tft.drawRect(bx, 1, 22, BAR_H - 3, fg);
    int cy = BAR_H / 2 - 1;
    if (left) tft.fillTriangle(bx + 7, cy, bx + 14, cy - 4, bx + 14, cy + 4, fg); else tft.fillTriangle(bx + 15, cy, bx + 8, cy - 4, bx + 8, cy + 4, fg);
  };
  arrowBox(0, true);
  tft.setFont(TH.body); int nameW = tft.textWidth(up(name));
  txtf(27, 1, fg, TH.body, textdatum_t::top_left, "%s", up(name));
  g_barNextX = 27 + nameW + 5; arrowBox(g_barNextX, false);
  // right side, right-to-left
  int x = SCR_W - 3;
  txt(tbuf, x, 1, fg, TH.body, textdatum_t::top_right); x -= tft.textWidth(tbuf) + 8;
  // wifi bars
  for (int i = 0; i < 4; i++) {
    int h = 3 + i * 3; bool on = rssi && rssi > -90 + i * 12;
    tft.fillRect(x - 15 + i * 4, 13 - h, 3, h, on ? fg : TH.line);
  }
  if (!rssi) tft.drawLine(x - 15, 2, x - 1, 13, TH.warn);
  x -= 22;
  // GPS
  char g[8]; if (G.fix) snprintf(g, sizeof(g), "%dSAT", G.satsUsed); else strcpy(g, "NOGPS");
  txt(g, x, 1, G.fix ? fg : TH.low, TH.body, textdatum_t::top_right); x -= tft.textWidth(g) + 8;
  if (g_sdOk) { txt("SD", x, 1, TH.low, TH.body, textdatum_t::top_right); x -= 22; }
  if (alertLvl) {
    uint16_t c = alertLvl >= 3 && blink ? C(0xFFFFFF) : levelColor(alertLvl);
    tft.fillTriangle(x - 12, 13, x - 6, 2, x, 13, c);
    tft.drawFastVLine(x - 6, 6, 4, TH.bg); tft.drawPixel(x - 6, 11, TH.bg);
    x -= 18;
  }
  // page position dots
  int dx = g_barNextX + 28;
  tft.setFont(TH.body);
  for (int i = 0; i < count && dx + i * 5 < x - 6; i++) tft.fillRect(dx + i * 5, 7, 3, 3, i == idx ? fg : TH.line);
  tft.drawFastHLine(0, BAR_H - 1, SCR_W, TH.line);
  tft.endWrite();
}

// ---------------------------------------------------------------- widgets
void drawBtn(const Btn& b, const char* l, bool active, uint16_t col) {
  uint16_t c = col ? col : TH.fg;
  tft.fillRect(b.x, b.y, b.w, b.h, active ? c : TH.bg);
  tft.drawRect(b.x, b.y, b.w, b.h, active ? c : TH.line);
  txt(l, b.x + b.w / 2, b.y + b.h / 2, active ? TH.bg : c, TH.body, textdatum_t::middle_center);
}
void chip(int x, int y, const char* s, uint16_t col, bool filled, textdatum_t d) {
  tft.setFont(TH.small); int w = tft.textWidth(s) + 8, h = 12;
  if (d == textdatum_t::top_right) x -= w;
  if (filled) tft.fillRect(x, y, w, h, col); else { tft.fillRect(x, y, w, h, TH.bg); tft.drawRect(x, y, w, h, col); }
  txt(s, x + 4, y + 2, filled ? TH.bg : col, TH.small);
}

static uint32_t g_toastUntil = 0;
void toast(const char* m, uint16_t col) {
  tft.setFont(TH.body); int w = min(SCR_W - 20, (int)tft.textWidth(m) + 24);
  int x = (SCR_W - w) / 2, y = SCR_H - 34;
  tft.fillRect(x, y, w, 24, TH.panel); tft.drawRect(x, y, w, 24, col ? col : TH.fg);
  txt(m, SCR_W / 2, y + 12, col ? col : TH.fg, TH.body, textdatum_t::middle_center);
  g_toastUntil = millis() + 1800;
}
bool toastExpired() { if (g_toastUntil && millis() > g_toastUntil) { g_toastUntil = 0; return true; } return false; }

void (*g_uiIdleHook)() = nullptr; void (*g_uiRedrawHook)() = nullptr; void (*g_uiKeyHook)() = nullptr;
void uiIdle() { gpsLoop(); serialCliPoll(); if (g_uiIdleHook) g_uiIdleHook(); delay(8); }

static void waitUp() { int x, y; uint32_t t = millis(); while (millis() - t < 120) { if (touchRead(x, y)) t = millis(); uiIdle(); } touchReset(); }
static TouchEv nextEvent() { for (;;) { TouchEv e = touchPoll(); if (e.type != EV_NONE) return e; uiIdle(); } }

// Full-screen list menu.
//  * drag the list up/down to scroll it (it follows the finger, one row per 42 px)
//  * or grab the wide scroll bar on the right (44 px) and drag/tap it: the list jumps to that position
//  * a row is selected only by a TAP: short press, finger moved under 14 px. Once a drag starts the tap is cancelled.
//  * BACK (or swipe right) leaves
int menuRun(const char* title, const char* const* items, int n, int sel) {
  const int top = 44, ih = 42, vis = (SCR_H - top) / ih;
  const bool bar = n > vis; const int SBW = bar ? 44 : 0, listW = SCR_W - SBW;
  const int trackY = top, trackH = SCR_H - top, thumbH = bar ? max(36, trackH * vis / n) : trackH;
  const Btn backBtn = {4, 2, 88, 40};
  const int maxFirst = max(0, n - vis);
  int first = constrain(sel > vis - 1 ? sel - vis + 1 : 0, 0, maxFirst);
  waitUp();
  auto drawList = [&]() {
    tft.startWrite();
    tft.fillRect(0, top, SCR_W, SCR_H - top, TH.bg);
    for (int i = 0; i < vis && first + i < n; i++) {
      int k = first + i, y = top + i * ih; bool s = k == sel;
      if (s) tft.fillRect(0, y, listW, ih - 2, TH.panel);
      tft.drawFastHLine(8, y + ih - 2, listW - 16, TH.line);
      tft.setClipRect(0, y, listW - 4, ih); txt(items[k], 12, y + ih / 2 - 1, TH.fg, TH.body, textdatum_t::middle_left); tft.clearClipRect();
      if (s) tft.fillRect(0, y, 3, ih - 2, TH.fg);
    }
    if (bar) {
      int tx = SCR_W - SBW + 4, tw = SBW - 6;
      tft.fillRect(tx, trackY + 2, tw, trackH - 4, TH.panel); tft.drawRect(tx, trackY + 2, tw, trackH - 4, TH.line);
      int ty = trackY + 2 + (trackH - 4 - thumbH) * first / max(1, maxFirst);
      tft.fillRect(tx + 3, ty + 2, tw - 6, thumbH - 4, TH.dim);
      for (int g = -1; g <= 1; g++) tft.drawFastHLine(tx + 10, ty + thumbH / 2 + g * 4, tw - 20, TH.bg);   // grip lines
    }
    tft.endWrite();
  };
  tft.startWrite(); tft.fillScreen(TH.bg);
  drawBtn(backBtn, "BACK");
  txt(up(title), SCR_W / 2 + 30, 22, TH.fg, TH.title, textdatum_t::middle_center);
  tft.drawFastHLine(0, top - 2, SCR_W, TH.line);
  tft.endWrite();
  drawList();
  enum { M_NONE, M_HEADER, M_LIST, M_BAR } mode = M_NONE;
  int sx = 0, sy = 0, lx = 0, ly = 0, dev = 0, startFirst = 0; uint32_t t0 = 0, last = 0; bool down = false, dragging = false;
  for (;;) {
    int x, y; bool now = touchRead(x, y); uint32_t ms = millis();
    if (now) {
      last = ms;
      if (!down) {
        down = true; dragging = false; sx = lx = x; sy = ly = y; dev = 0; t0 = ms; startFirst = first;
        mode = y < top ? M_HEADER : (bar && x >= SCR_W - SBW) ? M_BAR : M_LIST;
      } else { lx = (lx * 3 + x) / 4; ly = (ly * 3 + y) / 4; dev = max(dev, max(abs(lx - sx), abs(ly - sy))); }
      if (dev > 14) dragging = true;
      int nf = first;
      if (mode == M_BAR) nf = constrain((int)lroundf((float)(ly - trackY - thumbH / 2) * maxFirst / max(1, trackH - thumbH)), 0, maxFirst);
      else if (mode == M_LIST && dragging) nf = constrain(startFirst - (int)lroundf((float)(ly - sy) / ih), 0, maxFirst);
      if (nf != first) { first = nf; drawList(); }
      uiIdle(); continue;
    }
    if (down && ms - last > 40) {               // released
      down = false; uint32_t dur = last - t0; int dx = lx - sx, dy = ly - sy;
      if (mode == M_BAR) { Serial.printf("[menu] scrollbar -> first %d\n", first); continue; }
      if (dragging && dx > 60 && abs(dy) < 40) { waitUp(); touchReset(); return -1; }     // swipe right = back
      if (dragging || dur > 600) { Serial.printf("[menu] drag/hold ignored (moved %d px, %lu ms)\n", dev, (unsigned long)dur); continue; }
      if (mode == M_HEADER) {
        if (hit(backBtn, sx, sy) || sx < 120) { Serial.printf("[menu] hit back\n"); waitUp(); touchReset(); return -1; }
        continue;
      }
      int k = first + (sy - top) / ih;
      if (sx < listW && k >= first && k < first + vis && k < n) {
        Serial.printf("[menu] hit item %d '%s' at %d,%d\n", k, items[k], sx, sy);
        waitUp(); touchReset(); return k;
      }
      continue;
    }
    uiIdle();
  }
}

// On-screen keyboard: 4 rows x 10 keys + SHIFT / SYM / SPACE / DEL / OK.
bool keyboardRun(const char* title, char* buf, size_t cap, bool password) {
  static const char* L[3][4] = {
    {"1234567890", "qwertyuiop", "asdfghjkl'", "zxcvbnm,.-"},
    {"1234567890", "QWERTYUIOP", "ASDFGHJKL\"", "ZXCVBNM;:_"},
    {"!@#$%^&*()", "~`+=[]{}\\|", "<>/?;:'\",.", "-_.,!?@#&*"},
  };
  int layer = 0; bool show = !password; size_t len = strlen(buf);
  const int ky = 72, kh = 32, kw = 32;
  const Btn backBtn = {4, 2, 88, 40};
  const Btn showBtn = {SCR_W - 92, 2, 88, 40};
  char work[129]; strlcpy(work, buf, sizeof(work)); if (cap > sizeof(work)) cap = sizeof(work);
  waitUp();
  bool redraw = true;
  for (;;) {
    if (redraw) {
      tft.startWrite(); tft.fillScreen(TH.bg);
      drawBtn(backBtn, "BACK");
      if (password) drawBtn(showBtn, show ? "HIDE" : "SHOW");
      txt(up(title), SCR_W / 2, 22, TH.dim, TH.small, textdatum_t::middle_center);
      tft.drawRect(4, 44, SCR_W - 8, 24, TH.fg);
      char shown[129]; size_t n = strlen(work);
      for (size_t i = 0; i < n; i++) shown[i] = show ? work[i] : '*';
      shown[n] = 0;
      tft.setFont(TH.body); const char* vis = shown; while (tft.textWidth(vis) > SCR_W - 20 && *vis) vis++;
      txt(vis, 8, 56, TH.fg, TH.body, textdatum_t::middle_left);
      tft.drawFastVLine(8 + tft.textWidth(vis) + 1, 48, 16, TH.fg);
      for (int r = 0; r < 4; r++) for (int c = 0; c < 10; c++) {
        int x = c * kw, y = ky + r * kh; char k[2] = {L[layer][r][c], 0};
        if ((uint8_t)k[0] > 127) k[0] = '?';
        tft.drawRect(x + 1, y + 1, kw - 2, kh - 2, TH.line);
        txt(k, x + kw / 2, y + kh / 2, TH.fg, TH.body, textdatum_t::middle_center);
      }
      int y = ky + 4 * kh;
      const char* bl[5] = {layer == 1 ? "abc" : "SHFT", layer == 2 ? "abc" : "#+=", "SPACE", "DEL", "OK"};
      const int bx[6] = {0, 48, 96, 208, 256, 320};
      for (int i = 0; i < 5; i++) {
        tft.drawRect(bx[i] + 1, y + 1, bx[i + 1] - bx[i] - 2, SCR_H - y - 2, i == 4 ? TH.fg : TH.line);
        txt(bl[i], (bx[i] + bx[i + 1]) / 2, y + (SCR_H - y) / 2, i == 4 ? TH.fg : TH.dim, TH.body, textdatum_t::middle_center);
      }
      tft.endWrite(); redraw = false;
      if (g_uiRedrawHook) g_uiRedrawHook();
    }
    TouchEv e = nextEvent();
    if (e.type == EV_SWIPE_R) { waitUp(); return false; }
    if (e.type != EV_TAP) continue;
    if (e.y < 44) {
      if (hit(backBtn, e.x, e.y)) { Serial.printf("[kb] back\n"); waitUp(); return false; }
      if (password && hit(showBtn, e.x, e.y)) { show = !show; redraw = true; }
      continue;
    }
    if (e.y < ky) continue;
    if (e.y < ky + 4 * kh) {
      int r = (e.y - ky) / kh, c = e.x / kw; char ch = L[layer][r][min(c, 9)];
      if ((uint8_t)ch > 127) continue;
      len = strlen(work); if (len + 1 < cap) { work[len] = ch; work[len + 1] = 0; }
      if (g_uiKeyHook) g_uiKeyHook();
      if (layer == 1) layer = 0;
      redraw = true; continue;
    }
    int x = e.x;
    if (x < 48) layer = layer == 1 ? 0 : 1;
    else if (x < 96) layer = layer == 2 ? 0 : 2;
    else if (x < 208) { len = strlen(work); if (len + 1 < cap) { work[len] = ' '; work[len + 1] = 0; } if (g_uiKeyHook) g_uiKeyHook(); }
    else if (x < 256) { len = strlen(work); if (len) work[len - 1] = 0; if (g_uiKeyHook) g_uiKeyHook(); }
    else { strlcpy(buf, work, cap); waitUp(); return true; }
    redraw = true;
  }
}

void textViewer(const char* title, const char* body, uint16_t col) {
  int skip = 0, total = 0;
  waitUp();
  for (;;) {
    tft.startWrite(); tft.fillScreen(TH.bg);
    txt(title, 6, 4, col ? col : TH.fg, TH.title);
    txt("X", SCR_W - 12, 4, TH.dim, TH.title, textdatum_t::top_center);
    tft.drawFastHLine(0, 26, SCR_W, TH.line);
    wrapText(body, 6, 30, SCR_W - 16, SCR_H - 2, TH.body, TH.fg, skip, &total);
    int lh = 17, vis = (SCR_H - 32) / lh;
    if (total > vis) { int bh = max(10, (SCR_H - 32) * vis / total); int by = 30 + (SCR_H - 32 - bh) * skip / max(1, total - vis); tft.fillRect(SCR_W - 4, by, 3, bh, TH.dim); }
    tft.endWrite();
    TouchEv e = nextEvent();
    if (e.type == EV_SWIPE_U || (e.type == EV_TAP && e.y > SCR_H / 2)) skip = min(max(0, total - vis), skip + vis - 2);
    else if (e.type == EV_SWIPE_D || (e.type == EV_TAP && e.y > 30 && e.y <= SCR_H / 2)) skip = max(0, skip - (vis - 2));
    else if ((e.type == EV_TAP && e.y <= 30) || e.type == EV_SWIPE_R || e.type == EV_LONG) { waitUp(); return; }
  }
}
