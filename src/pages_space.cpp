// Space weather summary, CME arrival plot, solar/aurora imagery, satellites, launches.
#include "pages.h"
#include "geodata.h"

static uint16_t scaleColor(int v) { return v >= 3 ? TH.warn : v >= 1 ? TH.caution : TH.good; }
static uint16_t bandColor(const char* b) { return !strcmp(b, "Good") ? TH.good : !strcmp(b, "Fair") ? TH.caution : !strcmp(b, "Poor") ? TH.warn : TH.low; }

// ------------------------------------------------------------------ SPACE summary
void pgSpaceDraw(bool full) {
  clearContent();
  SpaceWx* w = new SpaceWx(); { DataLock l; *w = SW; }
  tft.startWrite();
  // NOAA scales
  const char* nm[3] = {"GEOMAG", "RADIO", "SOLAR RAD"}; int val[3] = {w->g, w->r, w->s}; char lt[3] = {'G', 'R', 'S'};
  for (int i = 0; i < 3; i++) {
    int x = 4 + i * 50; uint16_t c = w->ok ? scaleColor(val[i]) : TH.low;
    tft.drawRect(x, 20, 46, 30, c); if (val[i]) tft.fillRect(x, 20, 46, 30, c);
    txtf(x + 23, 36, val[i] ? TH.bg : c, TH.title, textdatum_t::middle_center, "%c%d", lt[i], val[i]);
    txt(nm[i], x + 23, 52, TH.dim, TH.small, textdatum_t::top_center);
  }
  // x-ray + flare
  txt("X-RAY", 162, 20, TH.dim, TH.small);
  uint16_t xc = w->xray[0] == 'X' ? TH.warn : w->xray[0] == 'M' ? TH.caution : TH.fg;
  txt(w->xray, 162, 30, xc, TH.big);
  char ft[8] = ""; if (w->lastFlareT) fmtLocalTime(w->lastFlareT, ft, sizeof(ft), "%H:%M");
  txtf(SCR_W - 4, 20, TH.dim, TH.small, textdatum_t::top_right, "LAST FLARE");
  txtf(SCR_W - 4, 30, w->lastFlare[0] == 'X' ? TH.warn : w->lastFlare[0] == 'M' ? TH.caution : TH.fg, TH.body, textdatum_t::top_right, "%s", w->lastFlare);
  txtf(SCR_W - 4, 46, TH.dim, TH.small, textdatum_t::top_right, "%s", ft);
  // Kp chart (24 h observed + 24 h predicted)
  int cx = 18, cy = 66, cw = 180, ch = 62;
  tft.drawRect(cx, cy, cw, ch, TH.line);
  int g1 = cy + ch - 5 * ch / 9; for (int x = cx; x < cx + cw; x += 4) tft.drawPixel(x, g1, TH.caution);
  txt("5", cx - 3, g1 - 4, TH.caution, TH.small, textdatum_t::top_right); txt("9", cx - 3, cy, TH.dim, TH.small, textdatum_t::top_right); txt("0", cx - 3, cy + ch - 8, TH.dim, TH.small, textdatum_t::top_right);
  float bw = cw / 16.f; time_t now = nowUtc();
  for (int i = 0; i < w->kpn; i++) {
    int h = w->kp[i] * ch / 9; uint16_t c = w->kp[i] >= 5 ? TH.warn : w->kp[i] >= 4 ? TH.caution : TH.fg;
    int x = cx + 1 + i * bw;
    if (w->kpObs[i]) tft.fillRect(x, cy + ch - 1 - h, bw - 2, h, c); else tft.drawRect(x, cy + ch - 1 - h, bw - 2, h, c);
    if (w->kp0 + i * 10800 <= now && w->kp0 + (i + 1) * 10800 > now) tft.drawFastVLine(x + bw / 2, cy, ch, TH.info);
  }
  txt("KP  24H OBSERVED | 24H FORECAST", cx, cy + ch + 2, TH.dim, TH.small);
  // solar wind
  int rx = 210;
  label(rx, 64, "SOLAR WIND", w->windKms > 0 ? (String((int)w->windKms) + " KM/S").c_str() : "--", w->windKms > 600 ? TH.caution : 0);
  label(rx, 90, "BZ / BT", w->bz > -90 ? (String(w->bz, 0) + " / " + String(w->bt, 0) + " NT").c_str() : "--", w->bz <= -10 ? TH.warn : w->bz <= -5 ? TH.caution : 0);
  label(rx, 116, "R1 / S1 TOMORROW", w->rMinorProb >= 0 ? (String(w->rMinorProb) + "% / " + String(max(0, w->sProb)) + "%").c_str() : "--");
  hline(142);
  // hamqsl solar indices
  if (w->hamOk) {
    char b[80]; snprintf(b, sizeof(b), "SFI %d   SSN %d   A %d   K %d   OVAL %.0fN", w->sfi, w->ssn, w->aIdx, w->kIdx, w->auroraLat);
    txt(b, 4, 146, TH.fg, TH.body);
    // HF band table
    const char* bands[4] = {"80-40M", "30-20M", "17-15M", "12-10M"};
    txt("HF BAND", 4, 166, TH.dim, TH.small); txt("DAY", 74, 166, TH.dim, TH.small); txt("NIGHT", 120, 166, TH.dim, TH.small);
    for (int i = 0; i < 4; i++) {
      int y = 178 + i * 15; txt(bands[i], 4, y, TH.fg, TH.body);
      txt(up(w->band[i]), 74, y, bandColor(w->band[i]), TH.body); txt(up(w->band[4 + i]), 120, y, bandColor(w->band[4 + i]), TH.body);
    }
    label(rx - 30, 166, "GEOMAG FIELD", w->geomag);
    label(rx - 30, 192, "NOISE / MUF", (String(w->noise) + " / " + w->muf).c_str());
    label(rx - 30, 218, "VHF AURORA / ES NA", (String(up(w->vhfAurora)).substring(0, 6) + " / " + String(up(w->esNA)).substring(0, 6)).c_str(), strstr(w->vhfAurora, "Closed") ? TH.dim : TH.good);
  } else txt("HF CONDITIONS: WAITING (HAMQSL.COM)", 4, 150, TH.low, TH.body);
  if (!w->ok) txt(wifiUp() ? "LOADING SWPC..." : "NO WIFI", 200, 20, TH.low, TH.small);
  tft.endWrite();
  delete w;
}

// ------------------------------------------------------------------ CME arrival plot
// Top-down ecliptic view, Sun in the middle, Earth fixed straight down.
// DONKI longitudes are Stonyhurst (Earth-facing = 0, west = +, toward Earth's orbital lead).
static float meanLon(float L0, float n, double d) { return fmodf(L0 + n * d, 360.f); }
void pgCmeDraw(bool full) {
  clearContent();
  CmeSet* cs = new CmeSet(); { DataLock l; *cs = CME; }
  tft.startWrite();
  int cx = 104, cy = 128; float au = 62;
  double d = (nowUtc() - 946728000L) / 86400.0;       // days since J2000
  float le = meanLon(100.46f, 0.985609f, d);
  struct Pl { const char* n; float a, L0, rate; uint16_t c; } pl[4] = {{"ME", 0.387f, 252.25f, 4.09233f, TH.dim}, {"VE", 0.723f, 181.98f, 1.60213f, TH.caution}, {"EARTH", 1.0f, 100.46f, 0.985609f, TH.info}, {"MA", 1.524f, 355.43f, 0.524033f, TH.warn}};
  tft.setClipRect(0, BAR_H, 210, SCR_H - BAR_H);
  for (auto& p : pl) tft.drawCircle(cx, cy, p.a * au, TH.line);
  // CMEs as arcs at their current leading-edge distance
  time_t now = nowUtc(); int shown = 0;
  for (int i = 0; i < cs->n; i++) {
    const Cme& c = cs->c[i]; if (!c.t21 || c.speed <= 0) continue;
    float r = 0.1f + c.speed * (float)(now - c.t21) / 1.496e8f;      // 21.5 Rsun ~ 0.1 AU
    if (r < 0.1f || r > 1.75f) continue;
    uint16_t col = c.earth ? (c.glancing ? TH.caution : TH.warn) : TH.fg;
    float half = constrain(c.half, 5.f, 80.f);
    for (float a = -half; a <= half; a += 2) {
      float ang = (c.lon + a) * 0.0174533f;               // 0 = toward Earth (down), +west = counter-clockwise
      int x = cx + r * au * sinf(ang), y = cy + r * au * cosf(ang);
      tft.fillCircle(x, y, 1, col);
    }
    float ang = c.lon * 0.0174533f; tft.drawLine(cx, cy, cx + r * au * sinf(ang), cy + r * au * cosf(ang), TH.line);
    shown++;
  }
  // planets
  for (auto& p : pl) {
    float rel = (meanLon(p.L0, p.rate, d) - le) * 0.0174533f;   // relative to Earth, counter-clockwise
    int x = cx + p.a * au * sinf(rel), y = cy + p.a * au * cosf(rel);
    tft.fillCircle(x, y, p.a == 1.0f ? 4 : 3, p.c); txt(p.n, x + 5, y + 2, p.c, TH.small);
  }
  tft.fillCircle(cx, cy, 6, TH.caution); tft.drawCircle(cx, cy, 8, TH.caution);
  tft.clearClipRect();
  txt("INNER SOLAR SYSTEM  (EARTH FIXED BELOW SUN)", 4, BAR_H + 2, TH.low, TH.small);
  // list
  int x = 212, y = 20;
  tft.drawFastVLine(208, BAR_H, SCR_H - BAR_H, TH.line);
  txt("CMEs  LAST 7 DAYS", x, y, TH.dim, TH.small); y += 12;
  // newest first
  for (int i = 0; i < cs->n; i++) for (int j = i + 1; j < cs->n; j++) if (cs->c[j].t21 > cs->c[i].t21) { Cme t = cs->c[i]; cs->c[i] = cs->c[j]; cs->c[j] = t; }
  const Cme* next = nullptr; for (int i = 0; i < cs->n; i++) if (cs->c[i].earth > now - 6 * 3600 && (!next || cs->c[i].earth < next->earth)) next = &cs->c[i];
  if (next) {
    char cd[20]; fmtCountdown((long)(next->earth - now), cd, sizeof(cd));
    tft.fillRect(x - 2, y, SCR_W - x + 2, 40, next->glancing ? TH.caution : TH.warn);
    txt(next->glancing ? "EARTH GLANCING BLOW" : "EARTH IMPACT", x, y + 2, TH.bg, TH.small);
    txt(cd, x, y + 12, TH.bg, TH.body);
    char at[16]; fmtLocalTime(next->earth, at, sizeof(at), "%a %H:%M"); txtf(x, y + 28, TH.bg, TH.small, textdatum_t::top_left, "%s  KP~%.0f", up(at), next->kp);
    y += 44;
  }
  for (int i = 0; i < cs->n && y < SCR_H - 26; i++) {
    const Cme& c = cs->c[i]; char t[16]; fmtLocalTime(c.t21 ? c.t21 : c.start, t, sizeof(t), "%m-%d %H:%M");
    txt(t, x, y, TH.fg, TH.small);
    txtf(x, y + 9, TH.dim, TH.small, textdatum_t::top_left, "%dKM/S %c%d HW%d", (int)c.speed, c.lon >= 0 ? 'W' : 'E', (int)fabsf(c.lon), (int)c.half);
    if (c.earth) { char a[14]; fmtLocalTime(c.earth, a, sizeof(a), "%m-%d %H:%M"); txtf(x, y + 18, c.glancing ? TH.caution : TH.warn, TH.small, textdatum_t::top_left, "ARR %s", a); y += 30; }
    else { txt("NO EARTH ARRIVAL", x, y + 18, TH.low, TH.small); y += 30; }
  }
  if (!cs->ok) txt(cs->err[0] ? cs->err : (wifiUp() ? "LOADING DONKI" : "NO WIFI"), x, y, TH.low, TH.small);
  else if (!cs->n) txt("NONE", x, y, TH.low, TH.body);
  txt("NASA DONKI / WSA-ENLIL", SCR_W - 4, SCR_H - 10, TH.low, TH.small, textdatum_t::top_right);
  tft.endWrite();
  delete cs;
}

// ------------------------------------------------------------------ SUN / corona / aurora imagery
struct SunImg { const char* name; const char* sub; const char* url; int maxW; };
static const SunImg SUN[] = {
  {"AIA 211/193/171", "SDO COMPOSITE CORONA", "https://sdo.gsfc.nasa.gov/assets/img/latest/f_211_193_171_256.jpg", 256},
  {"AIA 193", "CORONA 1.2M K", "https://sdo.gsfc.nasa.gov/assets/img/latest/latest_256_0193.jpg", 256},
  {"AIA 304", "CHROMOSPHERE / PROMINENCES", "https://sdo.gsfc.nasa.gov/assets/img/latest/latest_256_0304.jpg", 256},
  {"AIA 171", "QUIET CORONA LOOPS", "https://sdo.gsfc.nasa.gov/assets/img/latest/latest_256_0171.jpg", 256},
  {"HMI", "VISIBLE SUNSPOTS", "https://sdo.gsfc.nasa.gov/assets/img/latest/latest_256_HMIIC.jpg", 256},
  {"LASCO C2", "INNER CORONA (CMEs)", "https://soho.nascom.nasa.gov/data/realtime/c2/512/latest.jpg", 256},
  {"LASCO C3", "OUTER CORONA (CMEs)", "https://soho.nascom.nasa.gov/data/realtime/c3/512/latest.jpg", 256},
  {"AURORA N", "OVATION 30-90 MIN FORECAST", "https://services.swpc.noaa.gov/images/animations/ovation/north/latest.jpg", 224},
  {"AURORA S", "OVATION 30-90 MIN FORECAST", "https://services.swpc.noaa.gov/images/animations/ovation/south/latest.jpg", 224},
};
static const int NSUN = sizeof(SUN) / sizeof(SUN[0]);
static time_t g_sunAt = 0;
void pgSunDraw(bool full) {
  if (!full && nowUtc() - g_sunAt < IMG_MAX_AGE) return;
  clearContent();
  const SunImg& s = SUN[S.sunImg % NSUN];
  int bx = 0, by = BAR_H, bw = 224, bh = SCR_H - BAR_H;
  // side panel first (image may take a few seconds)
  int x = 230;
  txt(s.name, x, 22, TH.fg, TH.title);
  wrapText(s.sub, x, 44, SCR_W - x - 4, 90, TH.small, TH.dim, 0);
  SpaceWx w; { DataLock l; w = SW; }
  label(x, 96, "X-RAY", w.xray); label(x, 122, "KP", w.kpn ? String(w.kp[min(7, w.kpn - 1)], 0).c_str() : "--");
  label(x, 148, "SUNSPOTS", w.ssn >= 0 ? String(w.ssn).c_str() : "--");
  txtf(x, SCR_H - 24, TH.low, TH.small, textdatum_t::top_left, "%d/%d  TAP: NEXT", S.sunImg % NSUN + 1, NSUN);
  txt("LOADING...", bw / 2, SCR_H / 2, TH.low, TH.body, textdatum_t::middle_center);
  JpegOpts o; o.x = bx; o.y = by; o.clipX = bx; o.clipY = by; o.clipW = bw; o.clipH = bh; o.boxW = bw; o.boxH = bh; o.maxW = s.maxW; o.center = true;
  char key[12]; snprintf(key, sizeof(key), "sun%d", S.sunImg % NSUN);
  tft.fillRect(bx, by, bw, bh, TH.bg);
  bool ok = imageShow(s.url, key, o, false, IMG_MAX_AGE);
  if (!ok) txt(wifiUp() ? "DOWNLOAD FAILED" : "NO WIFI", bw / 2, SCR_H / 2, TH.warn, TH.body, textdatum_t::middle_center);
  g_sunAt = nowUtc();
}
bool pgSunEv(const TouchEv& e) {
  if (e.type == EV_TAP || e.type == EV_SWIPE_U) { S.sunImg = (S.sunImg + 1) % NSUN; settingsSave(); requestFullRedraw(); return true; }
  if (e.type == EV_SWIPE_D) { S.sunImg = (S.sunImg + NSUN - 1) % NSUN; settingsSave(); requestFullRedraw(); return true; }
  return false;
}

// ------------------------------------------------------------------ SKY: Starlink trains + ISS
static uint16_t groupColor(char g) { return g == 'I' ? TH.fg : g == 'A' ? TH.info : g == 'B' ? TH.caution : TH.good; }
void pgSkyDraw(bool full) {
  clearContent();
  Sats* s = new Sats(); { DataLock l; *s = SATS; }
  Loc L = currentLoc();
  GeoView v; v.box(-80, -180, 80, 180, 0, BAR_H + 2, SCR_W, 142);
  tft.startWrite();
  tft.drawRect(0, v.y, SCR_W, v.h, TH.line);
  for (int la = -60; la <= 60; la += 30) tft.drawFastHLine(0, v.sy(la), SCR_W, TH.panel);
  geoLines(v, GEO_WORLD_LAND, GEO_WORLD_LAND_LEN, TH.dim);
  tft.setClipRect(v.x, v.y, v.w, v.h);
  for (int i = 0; i < s->npos; i++) {
    const SatState& p = s->pos[i]; uint16_t c = groupColor(p.group);
    for (int k = 1; k < TRACK_N; k++) { const GeoPt& a = p.trk[k - 1]; const GeoPt& b = p.trk[k]; if (fabsf(a.lon - b.lon) > 180) continue;
      int x1 = v.sx(a.lon), y1 = v.sy(a.lat), x2 = v.sx(b.lon), y2 = v.sy(b.lat); if (k % 2) tft.drawLine(x1, y1, x2, y2, c); }
    int x = v.sx(p.lon), y = v.sy(p.lat); tft.fillCircle(x, y, 3, c); tft.drawCircle(x, y, 5, c);
    txt(p.group == 'I' ? "ISS" : s->trainName[p.group - 'A'], x + 6, y - 4, c, TH.small);
  }
  int ux = v.sx(L.lon), uy = v.sy(L.lat); tft.drawLine(ux - 5, uy, ux + 5, uy, TH.warn); tft.drawLine(ux, uy - 5, ux, uy + 5, TH.warn);
  tft.clearClipRect();
  // passes
  int y = v.y + v.h + 3;
  txt("NEXT PASSES >10 DEG", 4, y, TH.dim, TH.small); txt("* = SUNLIT, YOU IN DARK", SCR_W - 4, y, TH.low, TH.small, textdatum_t::top_right); y += 11;
  time_t now = nowUtc(); int shown = 0;
  for (int i = 0; i < s->npass && y < SCR_H - 12; i++) {
    const Pass& p = s->pass[i]; if (p.start + 900 < now) continue;
    char t[8]; fmtLocalTime(p.start, t, sizeof(t), "%H:%M");
    long in = p.start - now;
    txtf(4, y, groupColor(p.group), TH.body, textdatum_t::top_left, "%s%s", p.visible ? "*" : " ", p.name);
    txtf(120, y, TH.fg, TH.body, textdatum_t::top_left, "%s", t);
    txtf(170, y, p.maxEl >= 45 ? TH.good : TH.fg, TH.body, textdatum_t::top_left, "%2.0f", p.maxEl); degreeMark(190, y + 3, 2, TH.fg);
    txtf(198, y, TH.dim, TH.body, textdatum_t::top_left, "FROM %s", compass16(p.azStart));
    txtf(SCR_W - 4, y, TH.low, TH.small, textdatum_t::top_right, in > 0 ? "IN %ldH%02ldM" : "NOW", in / 3600, (in % 3600) / 60);
    y += 15; shown++;
  }
  if (!s->ok) txt(wifiUp() ? "LOADING TLEs FROM CELESTRAK (1.7 MB)..." : "NO WIFI", 4, y, TH.low, TH.body);
  else if (!shown) txt("COMPUTING PASSES...", 4, y, TH.low, TH.body);
  tft.endWrite();
  delete s;
}

// ------------------------------------------------------------------ LAUNCHES
void pgLaunchDraw(bool full) {
  static Launches* ll = nullptr; if (!ll) ll = new Launches();
  { DataLock l; *ll = LL; }
  time_t now = nowUtc();
  if (full) {
    clearContent();
    tft.startWrite();
    // Starship card
    tft.drawRect(2, 20, SCR_W - 4, 74, TH.fg);
    txt("NEXT STARSHIP", 8, 24, TH.dim, TH.small);
    if (ll->shipOk) {
      const char* nm = strchr(ll->ship.name, '|'); nm = nm ? nm + 2 : ll->ship.name;
      char n[40]; strlcpy(n, up(nm), sizeof(n)); txt(n, 8, 36, TH.fg, TH.body);
      char d[24]; fmtLocalTime(ll->ship.net, d, sizeof(d), "%a %b %d %H:%M"); txtf(8, 76, TH.dim, TH.small, textdatum_t::top_left, "NET %s  %s", up(d), ll->ship.status);
    } else if (ll->shipChecked && !ll->shipErr) txt("NO UPCOMING STARSHIP LISTED", 8, 40, TH.low, TH.body);
    else if (ll->shipErr) { txtf(8, 40, TH.caution, TH.body, textdatum_t::top_left, ll->shipErr == 429 ? "LL2 RATE LIMIT - RETRY IN 1 H" : "LL2 ERROR %d - RETRYING", ll->shipErr); }
    else txt("LOADING (LAUNCH LIBRARY 2)", 8, 40, TH.low, TH.body);
    txt("SPACEX UPCOMING", 4, 100, TH.dim, TH.small);
    for (int i = 0; i < ll->n; i++) {
      int y = 112 + i * 25; const Launch& x = ll->l[i];
      const char* bar = strchr(x.name, '|'); char veh[20] = ""; if (bar) { strlcpy(veh, x.name, min<size_t>(sizeof(veh), bar - x.name)); }
      char mis[34]; strlcpy(mis, bar ? bar + 2 : x.name, sizeof(mis));
      txt(up(mis), 4, y, TH.fg, TH.body);
      char d[20]; fmtLocalTime(x.net, d, sizeof(d), "%m/%d %H:%M"); txtf(4, y + 14, TH.dim, TH.small, textdatum_t::top_left, "%s  %s  %s", up(veh), d, x.status);
      tft.drawFastHLine(4, y + 23, SCR_W - 8, TH.line);
    }
    tft.endWrite();
  }
  // live countdowns
  tft.startWrite();
  if (ll->shipOk) { char cd[20]; fmtCountdown((long)(ll->ship.net - now), cd, sizeof(cd)); tft.fillRect(8, 52, 200, 24, TH.bg); txt(cd, 8, 52, TH.fg, TH.big); }
  for (int i = 0; i < ll->n; i++) { char cd[20]; fmtCountdown((long)(ll->l[i].net - now), cd, sizeof(cd)); int y = 112 + i * 25; tft.fillRect(220, y, 96, 14, TH.bg); txt(cd, SCR_W - 4, y, i == 0 ? TH.fg : TH.dim, TH.body, textdatum_t::top_right); }
  tft.endWrite();
}
