// NOW dashboard, forecast, alerts list, and the severe-weather takeover.
#include "pages.h"

const char* wmoText(int c) {
  switch (c) {
    case 0: return "Clear"; case 1: return "Mostly clear"; case 2: return "Partly cloudy"; case 3: return "Overcast";
    case 45: case 48: return "Fog"; case 51: case 53: case 55: return "Drizzle"; case 56: case 57: return "Freezing drizzle";
    case 61: return "Light rain"; case 63: return "Rain"; case 65: return "Heavy rain"; case 66: case 67: return "Freezing rain";
    case 71: case 73: case 75: return "Snow"; case 77: return "Snow grains"; case 80: case 81: return "Showers"; case 82: return "Violent showers";
    case 85: case 86: return "Snow showers"; case 95: return "Thunderstorm"; case 96: case 99: return "T-storm with hail";
  }
  return "--";
}
uint16_t sbwColor(const char* ph) {
  if (!strcmp(ph, "TO")) return TH.warn; if (!strcmp(ph, "SV") || !strcmp(ph, "EW")) return TH.caution;
  if (!strcmp(ph, "FF")) return TH.good; return TH.info;
}
const char* sbwName(const char* ph) {
  if (!strcmp(ph, "TO")) return "TORNADO"; if (!strcmp(ph, "SV")) return "SEVERE TSTM"; if (!strcmp(ph, "FF")) return "FLASH FLOOD";
  if (!strcmp(ph, "EW")) return "EXTREME WIND"; if (!strcmp(ph, "SQ")) return "SNOW SQUALL"; if (!strcmp(ph, "MA")) return "MARINE"; return ph;
}
static const char* aqiText(int a) { return a < 0 ? "--" : a <= 50 ? "GOOD" : a <= 100 ? "MODERATE" : a <= 150 ? "SENSITIVE" : a <= 200 ? "UNHEALTHY" : a <= 300 ? "V.UNHEALTHY" : "HAZARDOUS"; }
static uint16_t aqiColor(int a) { return a < 0 ? TH.low : a <= 50 ? TH.good : a <= 100 ? TH.fg : a <= 150 ? TH.caution : TH.warn; }
static uint16_t capeColor(float c) { return c >= 2500 ? TH.warn : c >= 1000 ? TH.caution : c >= 250 ? TH.fg : TH.dim; }

// ------------------------------------------------------------------ NOW
static void nowClock() {
  char t[8] = "--:--", d[24] = "";
  if (timeValid()) { fmtLocalTime(nowUtc(), t, sizeof(t), "%H:%M"); fmtLocalTime(nowUtc(), d, sizeof(d), "%a %b %d"); }
  tft.fillRect(190, 18, 130, 46, TH.bg);
  txt(t, SCR_W - 6, 20, TH.fg, TH.big, textdatum_t::top_right);
  txt(up(d), SCR_W - 6, 50, TH.dim, TH.small, textdatum_t::top_right);
}
// Temperature colour bands (deg F, whatever the display unit).
static uint16_t tempColor(float f) {
  if (f < 40) return lgfx::color565(70, 140, 255);      // blue
  if (f < 60) return lgfx::color565(0, 200, 190);       // blue-green
  if (f < 80) return lgfx::color565(70, 220, 70);       // green
  if (f < 90) return lgfx::color565(255, 225, 0);       // yellow
  if (f < 100) return lgfx::color565(255, 140, 0);      // orange
  return lgfx::color565(255, 40, 40);                   // red
}
// Precip type: 4 thunder, 3 ice / freezing rain, 2 snow, 1 rain, 0 none. WMO code first, then NWS text.
static int wxKindWmo(int c) {
  if (c >= 95) return 4;
  if (c == 56 || c == 57 || c == 66 || c == 67) return 3;
  if ((c >= 71 && c <= 77) || c == 85 || c == 86) return 2;
  if ((c >= 51 && c <= 55) || (c >= 61 && c <= 65) || (c >= 80 && c <= 82)) return 1;
  return 0;
}
static int wxKindText(const char* t) {
  if (!t || !*t) return 0;
  char b[48]; strlcpy(b, up(t), sizeof(b));
  if (strstr(b, "THUNDER") || strstr(b, "T-STORM") || strstr(b, "TSTORM")) return 4;
  if (strstr(b, "FREEZING") || strstr(b, "SLEET") || strstr(b, "ICE")) return 3;
  if (strstr(b, "SNOW") || strstr(b, "FLURR") || strstr(b, "BLIZZARD")) return 2;
  if (strstr(b, "RAIN") || strstr(b, "SHOWER") || strstr(b, "DRIZZLE")) return 1;
  return 0;
}
static void wxIcon(int x, int y, int kind, bool dim) {     // 30 x 30 box, top-left at x,y
  uint16_t cloud = dim ? TH.dim : lgfx::color565(200, 205, 215);
  uint16_t rain = dim ? TH.dim : lgfx::color565(80, 150, 255), snow = dim ? TH.dim : lgfx::color565(235, 240, 255);
  uint16_t ice = dim ? TH.dim : lgfx::color565(120, 230, 255), bolt = dim ? TH.dim : lgfx::color565(255, 220, 0);
  tft.fillCircle(x + 10, y + 11, 6, cloud); tft.fillCircle(x + 18, y + 8, 8, cloud); tft.fillCircle(x + 24, y + 12, 5, cloud);
  tft.fillRect(x + 6, y + 11, 21, 6, cloud);
  switch (kind) {
    case 1: for (int i = 0; i < 3; i++) { int bx = x + 9 + i * 7; tft.drawLine(bx, y + 20, bx - 3, y + 28, rain); tft.drawLine(bx + 1, y + 20, bx - 2, y + 28, rain); } break;
    case 2: for (int i = 0; i < 3; i++) { int bx = x + 8 + i * 8, by = y + 24 - (i & 1) * 2;
              tft.drawLine(bx - 3, by, bx + 3, by, snow); tft.drawLine(bx, by - 3, bx, by + 3, snow); tft.drawLine(bx - 2, by - 2, bx + 2, by + 2, snow); tft.drawLine(bx - 2, by + 2, bx + 2, by - 2, snow); } break;
    case 3: tft.drawLine(x + 9, y + 20, x + 6, y + 26, rain); tft.drawLine(x + 21, y + 20, x + 18, y + 26, rain);
            for (int i = 0; i < 2; i++) { int bx = x + 13 + i * 2, by = y + 23; tft.fillTriangle(bx, by - 3, bx - 3, by, bx + 3, by, ice); tft.fillTriangle(bx, by + 3, bx - 3, by, bx + 3, by, ice); }
            tft.drawFastHLine(x + 4, y + 29, 22, ice); break;
    case 4: tft.fillTriangle(x + 17, y + 15, x + 10, y + 24, x + 16, y + 23, bolt); tft.fillTriangle(x + 16, y + 21, x + 21, y + 21, x + 12, y + 30, bolt); break;
  }
}

void pgNowDraw(bool full) {
  if (!full) { nowClock(); return; }
  clearContent();
  Loc L = currentLoc();
  Current c; Forecast* f = new Forecast(); Air a; SpaceWx* sw = new SpaceWx(); Launches* ll = new Launches(); Alerts* al = new Alerts(); SbwSet* sb = new SbwSet();
  { DataLock l; c = CUR; *f = FC; a = AIR; *sw = SW; *ll = LL; *al = AL; *sb = SBW; }
  tft.startWrite();
  txtf(6, 20, TH.dim, TH.small, textdatum_t::top_left, "%s  [%c]", up(L.name), L.src);
  // temperature
  if (c.ok) {
    String t = fmtTemp(c.t); uint16_t tc = tempColor(c.t); int w;    // CUR.t is always deg F (Open-Meteo is asked for fahrenheit)
    if (TH.hugeDigitsOnly) { tft.setFont(TH.huge); tft.setTextSize(0.75f); tft.setTextDatum(textdatum_t::top_left); tft.setTextColor(tc); tft.drawString(t.c_str(), 6, 30); w = tft.textWidth(t.c_str()); tft.setTextSize(1); degreeMark(6 + w + 6, 34, 3, tc); txt(S.metric ? "C" : "F", 6 + w + 12, 32, tc, TH.body); }
    else { txt(t.c_str(), 6, 30, tc, TH.huge); tft.setFont(TH.huge); w = tft.textWidth(t.c_str()); degreeMark(6 + w + 6, 35, 3, tc); txt(S.metric ? "C" : "F", 6 + w + 12, 33, TH.dim, TH.body); }
    // precip icon: what is falling now (WMO code), else what the current NWS period calls for (drawn dimmer)
    int kNow = wxKindWmo(c.wcode), kFc = f->n ? wxKindText(f->p[0].text) : 0;
    if (kNow || kFc) wxIcon(6 + w + 28, 30, kNow ? kNow : kFc, !kNow);
  } else txt("--", 6, 30, TH.low, TH.huge);
  nowClock();
  // conditions line
  const char* cond = f->n ? f->p[0].text : (c.ok ? wmoText(c.wcode) : "Waiting for data...");
  txt(cond, 6, 68, TH.fg, TH.body);
  hline(86);
  // 4 x 2 grid of readings
  char v[8][20]; uint16_t vc[8]; const char* k[8] = {"FEELS", "WIND", "GUST", "CAPE J/KG", "HUMIDITY", "DEW PT", "PRESSURE", "UPDATED"};
  for (int i = 0; i < 8; i++) { strcpy(v[i], "--"); vc[i] = TH.fg; }
  if (c.ok) {
    snprintf(v[0], 20, "%s", fmtTemp(c.feels).c_str()); snprintf(v[1], 20, "%s %s", compass16(c.wdir), fmtSpeed(c.wspd).c_str());
    snprintf(v[2], 20, "%s", fmtSpeed(c.gust).c_str()); snprintf(v[3], 20, "%d", (int)c.cape); vc[3] = capeColor(c.cape);
    snprintf(v[4], 20, "%d%%", (int)c.rh); snprintf(v[5], 20, "%s", fmtTemp(c.dew).c_str());
    snprintf(v[6], 20, S.metric ? "%.0f HPA" : "%.2f IN", S.metric ? c.pres : c.pres * 0.02953f);
    fmtLocalTime(c.updated, v[7], 20, "%H:%M"); vc[7] = TH.dim; if (c.gust >= 40) vc[2] = TH.caution;
  }
  for (int i = 0; i < 8; i++) label(6 + (i % 4) * 79, 90 + (i / 4) * 26, k[i], v[i], vc[i]);
  // alert banner
  int by = 144;
  uint8_t lvl = 0; const char* ev = nullptr; time_t exp = 0;
  for (int i = 0; i < al->n; i++) if (al->a[i].level >= lvl) { if (!ev || al->a[i].level > lvl) { lvl = al->a[i].level; ev = al->a[i].event; exp = al->a[i].expires; } }
  char ban[64];
  const Sbw* nearTor = nullptr; for (int i = 0; i < sb->n; i++) if (!strcmp(sb->w[i].ph, "TO") && sb->w[i].distMi < TOR_BANNER_MI && (!nearTor || sb->w[i].distMi < nearTor->distMi)) nearTor = &sb->w[i];
  if (ev) { char e[8]; fmtLocalTime(exp, e, sizeof(e), "%H:%M"); snprintf(ban, sizeof(ban), "%s UNTIL %s", up(ev), e); }
  else if (nearTor) { snprintf(ban, sizeof(ban), "TORNADO WARNING %s %s", fmtDist(nearTor->distMi).c_str(), compass16(nearTor->brg)); lvl = 3; }
  else snprintf(ban, sizeof(ban), al->ok ? "NO ACTIVE ALERTS" : "ALERTS: WAITING FOR WIFI");
  uint16_t bc = (ev || nearTor) ? levelColor(lvl) : TH.line;
  if (ev || nearTor) { tft.fillRect(0, by, SCR_W, 20, bc); txt(ban, 6, by + 10, lvl >= 2 ? TH.bg : TH.bg, TH.body, textdatum_t::middle_left); if (al->n > 1) txtf(SCR_W - 6, by + 10, TH.bg, TH.small, textdatum_t::middle_right, "+%d", al->n - 1); }
  else { tft.drawRect(0, by, SCR_W, 20, bc); txt(ban, 6, by + 10, TH.low, TH.body, textdatum_t::middle_left); }
  // tiles
  int ty = 170, tw = 80, th = 68;
  for (int i = 1; i < 4; i++) tft.drawFastVLine(i * tw, ty + 4, th - 8, TH.line);
  // next period
  if (f->n > 1) { const Period& p = f->p[f->n > 0 && f->p[0].day ? 1 : 1];
    txt(up(p.name), 4, ty + 2, TH.dim, TH.small); txtf(4, ty + 14, TH.fg, TH.big, textdatum_t::top_left, "%d", p.temp);
    txtf(4, ty + 44, p.pop >= 60 ? TH.info : TH.dim, TH.body, textdatum_t::top_left, "%d%% PRECIP", p.pop); }
  else txt("FORECAST", 4, ty + 2, TH.dim, TH.small);
  // air
  txt("AIR QUALITY", tw + 4, ty + 2, TH.dim, TH.small);
  if (a.ok && a.aqi >= 0) { txtf(tw + 4, ty + 14, aqiColor(a.aqi), TH.big, textdatum_t::top_left, "%d", a.aqi); txt(aqiText(a.aqi), tw + 4, ty + 46, aqiColor(a.aqi), TH.small); }
  // space
  txt("SPACE WX", 2 * tw + 4, ty + 2, TH.dim, TH.small);
  if (sw->ok) {
    float kp = 0; time_t now = nowUtc(); for (int i = 0; i < sw->kpn; i++) if (sw->kp0 + i * 10800 <= now) kp = sw->kp[i];
    txtf(2 * tw + 4, ty + 14, kp >= 5 ? TH.warn : kp >= 4 ? TH.caution : TH.fg, TH.big, textdatum_t::top_left, "KP%.0f", kp);
    txtf(2 * tw + 4, ty + 46, (sw->g || sw->r || sw->s) ? TH.caution : TH.dim, TH.small, textdatum_t::top_left, "G%d R%d S%d", sw->g, sw->r, sw->s);
  }
  // launch
  txt("NEXT LAUNCH", 3 * tw + 4, ty + 2, TH.dim, TH.small);
  if (ll->n) { const Launch& x = ll->l[0]; char cd[20]; fmtCountdown((long)(x.net - nowUtc()), cd, sizeof(cd));
    txt(cd, 3 * tw + 4, ty + 18, TH.fg, TH.body); const char* nm = strchr(x.name, '|'); nm = nm ? nm + 2 : x.name;
    char n2[14]; strlcpy(n2, nm, sizeof(n2)); txt(up(n2), 3 * tw + 4, ty + 38, TH.dim, TH.small); txt(x.status, 3 * tw + 4, ty + 50, TH.low, TH.small); }
  tft.endWrite();
  delete f; delete sw; delete ll; delete al; delete sb;
}
bool pgNowEv(const TouchEv& e) {
  if (e.type == EV_TAP && e.y >= 144 && e.y < 166) { g_page = 2; requestFullRedraw(); return true; }      // banner -> alerts
  if (e.type == EV_TAP && e.y > 170) { int t = e.x / 80; const int dest[4] = {1, 1, 7, 12}; g_page = dest[t]; requestFullRedraw(); return true; }
  if (e.type == EV_TAP && e.y < 90 && e.y > 20) { locationMenu(); requestFullRedraw(); return true; }
  return false;
}

// ------------------------------------------------------------------ FORECAST
static int g_fcScroll = 0;
void pgFcDraw(bool full) {
  clearContent();
  Forecast* f = new Forecast(); Current c; Air a; { DataLock l; *f = FC; c = CUR; a = AIR; }
  tft.startWrite();
  // 24 h chart
  int cx = 26, cy = 22, cw = SCR_W - 34, ch = 62;
  tft.drawRect(cx, cy, cw, ch, TH.line);
  if (c.ok && c.hn > 1) {
    float lo = 1e9, hi = -1e9; for (int i = 0; i < c.hn; i++) { lo = min(lo, c.hT[i]); hi = max(hi, c.hT[i]); }
    if (hi - lo < 6) { hi += 3; lo -= 3; }
    float bw = cw / (float)c.hn;
    for (int i = 0; i < c.hn; i++) { int h = c.hPop[i] * (ch - 2) / 100; if (h) tft.fillRect(cx + 1 + i * bw, cy + ch - 1 - h, max(1.f, bw - 2), h, c.hPop[i] >= 60 ? TH.info : TH.line); }
    for (int i = 0; i < c.hn; i++) if (c.hCape[i] >= 500) tft.fillRect(cx + 1 + i * bw, cy + 1, max(1.f, bw - 2), 3, capeColor(c.hCape[i]));
    int px = 0, py = 0;
    for (int i = 0; i < c.hn; i++) { int x = cx + bw * (i + 0.5f), y = cy + ch - 4 - (c.hT[i] - lo) / (hi - lo) * (ch - 10);
      if (i) { tft.drawLine(px, py, x, y, TH.fg); tft.drawLine(px, py + 1, x, y + 1, TH.fg); } px = x; py = y; }
    txt(fmtTemp(hi).c_str(), cx - 3, cy, TH.dim, TH.small, textdatum_t::top_right);
    txt(fmtTemp(lo).c_str(), cx - 3, cy + ch - 8, TH.dim, TH.small, textdatum_t::top_right);
    for (int i = 0; i < c.hn; i += 6) { char hh[6]; fmtLocalTime(c.h0 + i * 3600, hh, sizeof(hh), "%H"); txt(hh, cx + bw * i + 1, cy + ch + 2, TH.dim, TH.small); }
    txt("TEMP  /  PRECIP %  /  CAPE", cx + cw, cy + ch + 2, TH.low, TH.small, textdatum_t::top_right);
  } else txt("HOURLY: WAITING FOR DATA", cx + cw / 2, cy + ch / 2, TH.low, TH.body, textdatum_t::middle_center);
  // periods
  int y = 98, rh = 18, rows = 6;
  hline(y - 2);
  if (f->n) {
    g_fcScroll = constrain(g_fcScroll, 0, max(0, f->n - rows));
    for (int i = 0; i < rows && g_fcScroll + i < f->n; i++) {
      const Period& p = f->p[g_fcScroll + i]; int yy = y + i * rh;
      txt(up(p.name), 4, yy + 1, p.day ? TH.fg : TH.dim, TH.body);
      txtf(110, yy + 1, p.day ? TH.caution : TH.info, TH.body, textdatum_t::top_right, "%d", p.temp);
      txtf(146, yy + 1, p.pop >= 50 ? TH.info : TH.low, TH.body, textdatum_t::top_right, p.pop ? "%d%%" : "", p.pop);
      char t[30]; strlcpy(t, p.text, sizeof(t)); txt(t, 152, yy + 1, TH.fg, TH.body);
    }
    if (f->n > rows) txtf(SCR_W - 4, y + rows * rh - 10, TH.low, TH.small, textdatum_t::top_right, "%d/%d", g_fcScroll + 1, f->n);
  } else txt(wifiUp() ? "FORECAST: LOADING" : "FORECAST: NO WIFI", 6, y + 4, TH.low, TH.body);
  // air quality / pollen
  int ay = 98 + rows * rh + 4; hline(ay - 2);
  if (a.ok) {
    txtf(4, ay + 2, aqiColor(a.aqi), TH.body, textdatum_t::top_left, "AQI %d %s", a.aqi, aqiText(a.aqi));
    txtf(130, ay + 2, TH.dim, TH.body, textdatum_t::top_left, "PM2.5 %.0f  O3 %.0f", a.pm25, a.o3);
    if (a.pollenOk) txtf(4, ay + 18, TH.fg, TH.small, textdatum_t::top_left, "POLLEN GRASS %.0f  RAGWEED %.0f  BIRCH %.0f", max(0.f, a.pollen[0]), max(0.f, a.pollen[1]), max(0.f, a.pollen[2]));
    else txt("POLLEN: NOT AVAILABLE FOR US LOCATIONS (OPEN-METEO IS EUROPE ONLY)", 4, ay + 20, TH.low, TH.small);
  } else txt("AIR QUALITY: WAITING", 4, ay + 2, TH.low, TH.body);
  tft.endWrite();
  delete f;
}
bool pgFcEv(const TouchEv& e) {
  if (e.type == EV_SWIPE_U) { g_fcScroll += 5; requestFullRedraw(); return true; }
  if (e.type == EV_SWIPE_D) { g_fcScroll = max(0, g_fcScroll - 5); requestFullRedraw(); return true; }
  if (e.type == EV_TAP && e.y >= 98 && e.y < 206) {
    char buf[300]; { DataLock l; if (g_fcScroll == 0 && e.y < 116) strlcpy(buf, FC.detail, sizeof(buf));
      else { int i = g_fcScroll + (e.y - 98) / 18; if (i < FC.n) snprintf(buf, sizeof(buf), "%s\n%d  %s\nWind %s\nPrecip %d%%", FC.p[i].name, FC.p[i].temp, FC.p[i].text, FC.p[i].wind, FC.p[i].pop); else buf[0] = 0; } }
    if (buf[0]) { textViewer("FORECAST", buf); requestFullRedraw(); }
    return true;
  }
  return false;
}

// ------------------------------------------------------------------ ALERTS
void pgAlertsDraw(bool full) {
  clearContent();
  Alerts* al = new Alerts(); SbwSet* sb = new SbwSet(); { DataLock l; *al = AL; *sb = SBW; }
  Loc L = currentLoc();
  tft.startWrite();
  int y = 20;
  if (!al->ok) txt(wifiUp() ? "CHECKING NWS ALERTS..." : "NO WIFI - ALERTS UNAVAILABLE", 6, y, TH.low, TH.body), y += 22;
  else if (!al->n) { txtf(6, y, TH.dim, TH.body, textdatum_t::top_left, "NO ACTIVE NWS ALERTS FOR %s", up(L.name)); y += 22; }
  for (int i = 0; i < al->n && y < 150; i++) {
    const Alert& a = al->a[i]; uint16_t c = levelColor(a.level);
    tft.fillRect(0, y, 4, 34, c);
    txt(up(a.event), 10, y, c, TH.body);
    char e[16]; fmtLocalTime(a.expires, e, sizeof(e), "%a %H:%M"); txtf(SCR_W - 4, y + 2, TH.dim, TH.small, textdatum_t::top_right, "UNTIL %s", up(e));
    char ar[52]; strlcpy(ar, a.area, sizeof(ar)); txt(ar, 10, y + 18, TH.dim, TH.small);
    if (a.motionDir >= 0) txtf(SCR_W - 4, y + 18, TH.fg, TH.small, textdatum_t::top_right, "MOVING %s %s", compass16(a.motionDir), fmtSpeed(a.motionKt * 1.15078f).c_str());
    y += 40;
  }
  hline(y); y += 4;
  txt("NEARBY STORM-BASED WARNINGS (IEM)", 6, y, TH.dim, TH.small); y += 12;
  int shown = 0;
  // sort by distance
  for (int i = 0; i < sb->n; i++) for (int j = i + 1; j < sb->n; j++) if (sb->w[j].distMi < sb->w[i].distMi) { Sbw x = sb->w[i]; sb->w[i] = sb->w[j]; sb->w[j] = x; }
  for (int i = 0; i < sb->n && y < SCR_H - 14; i++) {
    const Sbw& w = sb->w[i]; if (w.distMi > 150) continue;
    char e[8]; fmtLocalTime(w.expires, e, sizeof(e), "%H:%M");
    String d = w.distMi == 0 ? String("YOU ARE INSIDE") : fmtDist(w.distMi) + " " + compass16(w.brg);
    txtf(6, y, sbwColor(w.ph), TH.body, textdatum_t::top_left, "%s%s", sbwName(w.ph), w.emergency ? " EMERGENCY" : w.pds ? " PDS" : "");
    txtf(SCR_W - 4, y, TH.fg, TH.body, textdatum_t::top_right, "%s  %s", d.c_str(), e);
    y += 17; shown++;
  }
  if (!shown) txt(sb->ok ? "NONE WITHIN 150 MI" : "WAITING", 6, y, TH.low, TH.body);
  tft.endWrite();
  delete al; delete sb;
}
bool pgAlertsEv(const TouchEv& e) {
  if (e.type != EV_TAP) return false;
  int idx = (e.y - 20) / 40;
  Alert* a = new Alert(); bool ok = false;
  { DataLock l; if (AL.ok && idx >= 0 && idx < AL.n && e.y < 20 + 40 * AL.n) { *a = AL.a[idx]; ok = true; } }
  if (ok) {
    String body = String(a->headline) + "\n\n" + a->desc + "\n\nAREA: " + a->area;
    textViewer(up(a->event), body.c_str(), levelColor(a->level)); requestFullRedraw();
  }
  delete a; return ok;
}

// ------------------------------------------------------------------ TAKEOVER
static uint32_t g_acked[16]; static int g_ackN = 0;
static bool acked(uint32_t h) { for (int i = 0; i < 16; i++) if (g_acked[i] == h) return true; return false; }
static void ack(uint32_t h) { g_acked[g_ackN++ & 15] = h; }

static void drawPolyMini(const GeoPt* p, int n, float lat, float lon, int x, int y, int w, int h, uint16_t col) {
  // fit polygon + you into the box
  float la0 = lat, la1 = lat, lo0 = lon, lo1 = lon;
  for (int i = 0; i < n; i++) { la0 = min(la0, p[i].lat); la1 = max(la1, p[i].lat); lo0 = min(lo0, p[i].lon); lo1 = max(lo1, p[i].lon); }
  GeoView v; float span = max((la1 - la0) * 69.f, (lo1 - lo0) * 69.f * cosf(lat * 0.01745f)) * 1.3f + 4;
  v.center((la0 + la1) / 2, (lo0 + lo1) / 2, span, x, y, w, h);
  tft.drawRect(x, y, w, h, col);
  geoLines(v, nullptr, 0, col);
  geoPoly(v, p, n, col, true);
  youMarker(v.sx(lon), v.sy(lat), col);
  txt("N", x + w - 8, y + 4, col, TH.small);
}

static void runTakeover(const char* title, const char* line2, const char* line3, const GeoPt* poly, int n, uint32_t hash) {
  Loc L = currentLoc();
  uint32_t t0 = millis(), lastBeep = 0; bool phase = false; uint32_t lastFlip = 0;
  uint16_t red = lgfx::color565(220, 0, 0), white = 0xFFFF, black = 0;
  while (true) {
    if (millis() - lastFlip > 600) {
      phase = !phase; lastFlip = millis();
      uint16_t bg = phase ? red : black, fg = phase ? white : red;
      tft.startWrite(); tft.fillScreen(bg);
      txt(title, SCR_W / 2, 18, fg, &fonts::FreeSansBold18pt7b, textdatum_t::top_center);
      txt(line2, 8, 70, fg, &fonts::FreeSansBold12pt7b);
      txt(line3, 8, 100, fg, TH.body);
      if (n >= 3) drawPolyMini(poly, n, L.lat, L.lon, SCR_W - 130, 120, 124, 112, fg);
      txt("TAKE SHELTER NOW", 8, 140, fg, &fonts::FreeSansBold12pt7b);
      txt("LOWEST FLOOR, INTERIOR ROOM", 8, 170, fg, TH.body);
      txt("TAP TO ACKNOWLEDGE", 8, SCR_H - 18, fg, TH.body);
      tft.endWrite();
      tft.setBrightness(phase ? 255 : 90);
      ledSet(phase, false, !phase);
    }
    if (millis() - lastBeep > 1500 && millis() - t0 < 60000) { beep(phase ? 1800 : 1200, 180); lastBeep = millis(); }
    int x, y; if (touchRead(x, y) && millis() - t0 > 1200) break;
    gpsLoop(); delay(20);
    if (millis() - t0 > 15UL * 60 * 1000) break;      // re-arms later if still active
  }
  ack(hash); ledSet(false, false, false); requestFullRedraw();
  { int x, y; uint32_t t = millis(); while (millis() - t < 300) { if (touchRead(x, y)) t = millis(); delay(10); } }
}

void takeoverCheck() {
  static Alert sa;                         // UI thread only; static so this once-a-second check never touches the heap
  Alert* a = &sa; Alert* hit = nullptr; Sbw w{}; bool sbwHit = false;
  {
    DataLock l;
    for (int i = 0; i < AL.n; i++) if (AL.a[i].level >= 4 && !acked(AL.a[i].hash) && (!AL.a[i].expires || AL.a[i].expires > nowUtc())) { *a = AL.a[i]; hit = a; break; }
    if (!hit) for (int i = 0; i < SBW.n; i++) {
      const Sbw& s = SBW.w[i];
      if (!strcmp(s.ph, "TO") && s.distMi <= TOR_TAKEOVER_MI && !acked(s.id) && s.expires > nowUtc()) { w = s; sbwHit = true; break; }
    }
  }
  if (hit) {
    Loc L = currentLoc(); char l2[48], l3[64], e[8];
    fmtLocalTime(a->expires, e, sizeof(e), "%H:%M");
    float brg; float d = a->npts >= 3 ? distToPolyMi(a->poly, a->npts, L.lat, L.lon, &brg) : 0;
    if (d <= 0.05f) snprintf(l2, sizeof(l2), "YOU ARE IN THE WARNING"); else snprintf(l2, sizeof(l2), "%s %s OF YOU", fmtDist(d).c_str(), compass16(brg));
    if (a->motionDir >= 0) snprintf(l3, sizeof(l3), "UNTIL %s  MOVING %s %s", e, compass16(a->motionDir), fmtSpeed(a->motionKt * 1.15078f).c_str());
    else snprintf(l3, sizeof(l3), "UNTIL %s", e);
    char title[40]; strlcpy(title, up(a->event), sizeof(title));
    runTakeover(title, l2, l3, a->poly, a->npts, a->hash);
  } else if (sbwHit) {
    char l2[48], l3[48], e[8]; fmtLocalTime(w.expires, e, sizeof(e), "%H:%M");
    if (w.distMi <= 0.05f) snprintf(l2, sizeof(l2), "YOU ARE IN THE WARNING"); else snprintf(l2, sizeof(l2), "%s %s OF YOU", fmtDist(w.distMi).c_str(), compass16(w.brg));
    snprintf(l3, sizeof(l3), "UNTIL %s%s", e, w.emergency ? "  TORNADO EMERGENCY" : w.pds ? "  PDS" : "");
    runTakeover("TORNADO WARNING", l2, l3, w.poly, w.npts, w.id);
  }
}

void testTakeover() {
  Loc L = currentLoc();
  GeoPt p[5] = {{L.lat - 0.15f, L.lon - 0.35f}, {L.lat + 0.05f, L.lon - 0.40f}, {L.lat + 0.12f, L.lon - 0.10f}, {L.lat - 0.05f, L.lon - 0.05f}, {L.lat - 0.15f, L.lon - 0.35f}};
  runTakeover("TEST WARNING", "8.2MI WSW OF YOU", "THIS IS ONLY A TEST", p, 5, 0xDEADBEEF);
  for (int i = 0; i < 16; i++) if (g_acked[i] == 0xDEADBEEF) g_acked[i] = 0;
}

// LED + backlight follow the highest active alert.
void alertIndicators() {
  static uint32_t lastLdr = 0; static int bl = 200;
  uint8_t lvl = 0;
  { DataLock l; for (int i = 0; i < AL.n; i++) lvl = max(lvl, AL.a[i].level);
    for (int i = 0; i < SBW.n; i++) { if (!strcmp(SBW.w[i].ph, "TO") && SBW.w[i].distMi < TOR_BANNER_MI) lvl = max<uint8_t>(lvl, 3); if (!strcmp(SBW.w[i].ph, "SV") && SBW.w[i].distMi < SVR_BANNER_MI) lvl = max<uint8_t>(lvl, 2); } }
  uint32_t ms = millis();
  if (lvl >= 3) ledSet((ms / 400) & 1, false, false);
  else if (lvl == 2) ledSet((ms % 2000) < 300, (ms % 2000) < 300, false);   // orange-ish blip
  else if (lvl == 1) ledSet(false, false, (ms % 4000) < 120);
  else ledSet(false, false, false);
  if (ms - lastLdr > 1500) {
    lastLdr = ms;
    int target;
    switch (S.bright) {
      case BR_LOW: target = 40; break; case BR_MED: target = 130; break; case BR_HIGH: target = 255; break;
#if CYD_BOARD_ELEGOO
      default: target = 200; break;     // IO34 is the battery divider on this board, not an LDR
#else
      default: { int ldr = analogRead(PIN_LDR); target = constrain(map(ldr, 0, 600, 255, 25), 25, 255); }   // CYD LDR reads ~0 in bright light
#endif
    }
    if (lvl >= 3) target = 255;
    bl = (bl * 2 + target) / 3; tft.setBrightness(bl);
  }
}
