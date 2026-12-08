// Radar imagery, technical vector view, walking map, GPS status, earthquakes.
#include "pages.h"
#include "geodata.h"
#include <SD.h>

// ------------------------------------------------------------------ geo helpers
void GeoView::center(float lat, float lon, float milesAcross, int x_, int y_, int w_, int h_) {
  x = x_; y = y_; w = w_; h = h_; lat0 = lat; lon0 = lon;
  pxLat = w / (milesAcross / 69.05f); pxLon = pxLat * cosf(lat * 0.0174533f);
}
void GeoView::box(float s, float wv, float n, float e, int x_, int y_, int w_, int h_) {
  x = x_; y = y_; w = w_; h = h_; lat0 = (s + n) / 2; lon0 = (wv + e) / 2; pxLat = h / (n - s); pxLon = w / (e - wv);
}
void geoLines(const GeoView& v, const int16_t* d, size_t len, uint16_t col) {
  if (!d) { d = GEO_US_STATES; len = GEO_US_STATES_LEN; }
  float w = v.west() - 1, e = v.east() + 1, s = v.south() - 1, n = v.north() + 1;
  bool have = false; int px = 0, py = 0; bool pin = false;
  tft.setClipRect(v.x, v.y, v.w, v.h);
  for (size_t i = 0; i + 1 < len;) {
    int16_t a = pgm_read_word(&d[i]);
    if (a == GEO_BREAK) { have = false; i++; continue; }
    int16_t b = pgm_read_word(&d[i + 1]); i += 2;
    float lon = a / 100.f, lat = b / 100.f;
    bool in = lon > w && lon < e && lat > s && lat < n;
    int x = v.sx(lon), y = v.sy(lat);
    if (have && (in || pin) && abs(x - px) < 2000 && abs(y - py) < 2000) tft.drawLine(px, py, x, y, col);
    px = x; py = y; have = true; pin = in;
  }
  tft.clearClipRect();
}
void geoPoly(const GeoView& v, const GeoPt* p, int n, uint16_t col, bool thick) {
  tft.setClipRect(v.x, v.y, v.w, v.h);
  for (int i = 0; i < n; i++) {
    const GeoPt& a = p[i]; const GeoPt& b = p[(i + 1) % n];
    int x1 = v.sx(a.lon), y1 = v.sy(a.lat), x2 = v.sx(b.lon), y2 = v.sy(b.lat);
    tft.drawLine(x1, y1, x2, y2, col);
    if (thick) { tft.drawLine(x1 + 1, y1, x2 + 1, y2, col); tft.drawLine(x1, y1 + 1, x2, y2 + 1, col); }
  }
  tft.clearClipRect();
}
void geoRings(const GeoView& v, float lat, float lon, float stepMi, int n, uint16_t col, bool labels) {
  int cx = v.sx(lon), cy = v.sy(lat);
  tft.setClipRect(v.x, v.y, v.w, v.h);
  for (int i = 1; i <= n; i++) {
    int r = stepMi * i / v.milesPerPx();
    tft.drawCircle(cx, cy, r, col);
    if (labels) txt(fmtDist(stepMi * i).c_str(), cx + 3, cy - r + 2, col, TH.small);
  }
  tft.clearClipRect();
}
void youMarker(int x, int y, uint16_t col, float hd) {
  if (hd >= 0) {
    float a = hd * 0.0174533f; int tx = x + 9 * sinf(a), ty = y - 9 * cosf(a);
    int lx = x + 6 * sinf(a + 2.5f), ly = y - 6 * cosf(a + 2.5f), rx = x + 6 * sinf(a - 2.5f), ry = y - 6 * cosf(a - 2.5f);
    tft.fillTriangle(tx, ty, lx, ly, rx, ry, col); tft.drawTriangle(tx, ty, lx, ly, rx, ry, TH.bg);
  } else { tft.fillCircle(x, y, 4, col); tft.drawCircle(x, y, 7, col); tft.drawCircle(x, y, 5, TH.bg); }
}
void houseIcon(int x, int y, uint16_t col) { tft.fillTriangle(x - 6, y - 1, x, y - 7, x + 6, y - 1, col); tft.fillRect(x - 4, y - 1, 9, 6, col); tft.fillRect(x - 1, y + 2, 3, 3, TH.bg); }
void lockIcon(int x, int y, uint16_t col) { tft.drawRoundRect(x + 1, y, 6, 6, 2, col); tft.fillRect(x, y + 4, 8, 6, col); }

static void drawOverlays(const GeoView& v, bool rings) {
  Loc L = currentLoc();
  geoLines(v, nullptr, 0, S.radarMode == 2 ? TH.fg : TH.dim);
  SbwSet* sb = new SbwSet(); Alerts* al = new Alerts(); { DataLock l; *sb = SBW; *al = AL; }
  for (int i = 0; i < sb->n; i++) geoPoly(v, sb->w[i].poly, sb->w[i].npts, sbwColor(sb->w[i].ph), !strcmp(sb->w[i].ph, "TO"));
  for (int i = 0; i < al->n; i++) if (al->a[i].npts >= 3) geoPoly(v, al->a[i].poly, al->a[i].npts, levelColor(al->a[i].level), true);
  if (rings) { float step = v.w * v.milesPerPx() / 6; step = step > 40 ? roundf(step / 25) * 25 : step > 10 ? roundf(step / 10) * 10 : roundf(step); geoRings(v, L.lat, L.lon, max(step, 1.f), 3, TH.line, true); }
  if (g_homeSet && L.src != 'H') houseIcon(v.sx(g_home.lon), v.sy(g_home.lat), TH.info);
  for (int i = 0; i < g_wpCount; i++) { int x = v.sx(g_wp[i].lon), y = v.sy(g_wp[i].lat); if (x < v.x || y < v.y || x >= v.x + v.w || y >= v.y + v.h) continue;
    tft.fillTriangle(x, y - 4, x - 3, y, x + 3, y, TH.fg); tft.fillTriangle(x, y + 4, x - 3, y, x + 3, y, TH.fg); }
  youMarker(v.sx(L.lon), v.sy(L.lat), TH.fg);
  delete sb; delete al;
}

// ------------------------------------------------------------------ RADAR
static const float RADAR_RANGES_MI[] = {60, 120, 250, 600};
static const char* RADAR_MODES[] = {"SAT+RADAR", "RADAR", "SATELLITE"};
static float g_radLat = 0, g_radLon = 0; static time_t g_radAt = 0;
void pgRadarDraw(bool full) {
  Loc L = currentLoc();
  GeoView v; v.center(L.lat, L.lon, RADAR_RANGES_MI[S.radarRange % 4], 0, BAR_H, SCR_W, SCR_H - BAR_H);
  if (!full && nowUtc() - g_radAt < 300) return;          // auto-refresh every 5 minutes
  bool moved = distMi(L.lat, L.lon, g_radLat, g_radLon) > 2; g_radLat = L.lat; g_radLon = L.lon;
  clearContent();
  txt("LOADING IMAGERY...", SCR_W / 2, SCR_H / 2, TH.low, TH.body, textdatum_t::middle_center);
  char bbox[80]; snprintf(bbox, sizeof(bbox), "%.4f,%.4f,%.4f,%.4f", v.west(), v.south(), v.east(), v.north());
  char url[420], key[16]; bool okS = true, okR = true;
  JpegOpts o; o.x = 0; o.y = BAR_H; o.maxW = SCR_W; o.center = false;
  if (S.radarMode != 1) {   // NASA GIBS GOES-East GeoColor (day true colour / night IR + city lights)
    snprintf(url, sizeof(url), "https://gibs.earthdata.nasa.gov/wms/epsg4326/best/wms.cgi?SERVICE=WMS&REQUEST=GetMap&VERSION=1.1.1&LAYERS=GOES-East_ABI_GeoColor&STYLES=&SRS=EPSG:4326&BBOX=%s&WIDTH=%d&HEIGHT=%d&FORMAT=image/jpeg", bbox, v.w, v.h);
    snprintf(key, sizeof(key), "sat%d", S.radarRange);
    okS = imageShow(url, key, o, moved, 600);
  } else tft.fillRect(0, BAR_H, SCR_W, SCR_H - BAR_H, TH.bg);
  if (S.radarMode != 2) {   // IEM NEXRAD base reflectivity mosaic; black = no echo, keyed out over the satellite
    snprintf(url, sizeof(url), "https://mesonet.agron.iastate.edu/cgi-bin/wms/nexrad/n0q.cgi?SERVICE=WMS&REQUEST=GetMap&VERSION=1.1.1&LAYERS=nexrad-n0q-900913&STYLES=&SRS=EPSG:4326&BBOX=%s&WIDTH=%d&HEIGHT=%d&FORMAT=image/jpeg&BGCOLOR=0x000000", bbox, v.w, v.h);
    snprintf(key, sizeof(key), "rdr%d", S.radarRange);
    o.keyBlack = true; o.keyThresh = 40;
    okR = imageShow(url, key, o, moved, 240);
  }
  drawOverlays(v, true);
  g_radAt = nowUtc();
  // control strip
  char t[8]; fmtLocalTime(nowUtc(), t, sizeof(t), "%H:%M");
  chip(26, SCR_H - 16, RADAR_MODES[S.radarMode % 3], TH.fg, true);
  chip(100, SCR_H - 16, fmtDist(RADAR_RANGES_MI[S.radarRange % 4]).c_str(), TH.fg);
  chip(SCR_W - 4, SCR_H - 16, t, TH.dim, false, textdatum_t::top_right);
  if (!okS || !okR) chip(SCR_W - 50, SCR_H - 16, wifiUp() ? "FETCH ERR" : "NO WIFI", TH.warn, false, textdatum_t::top_right);
}
bool pgRadarEv(const TouchEv& e) {
  if (e.type != EV_TAP) return false;
  if (e.y > SCR_H - 22 && e.x < 96) { S.radarMode = (S.radarMode + 1) % 3; settingsSave(); requestFullRedraw(); return true; }
  if (e.y > SCR_H - 22 && e.x < 160) { S.radarRange = (S.radarRange + 1) % 4; settingsSave(); requestFullRedraw(); return true; }
  // tap the image: zoom in one step (wraps from the closest range back to the widest)
  S.radarRange = (S.radarRange + 3) % 4; settingsSave(); requestFullRedraw(); return true;
}
int pgRadarMenu(const char** it) { it[0] = "REFRESH NOW"; it[1] = "NEXT MODE"; it[2] = "NEXT RANGE"; return 3; }
void pgRadarPick(int i, const TouchEv&) {
  if (i == 0) { g_radLat = 999; } if (i == 1) S.radarMode = (S.radarMode + 1) % 3; if (i == 2) S.radarRange = (S.radarRange + 1) % 4;
  settingsSave(); requestFullRedraw();
}

// ------------------------------------------------------------------ VECTOR (technical)
static const float VEC_RANGES_MI[] = {50, 100, 200, 400};
void pgVecDraw(bool full) {
  clearContent();
  Loc L = currentLoc();
  GeoView v; v.center(L.lat, L.lon, VEC_RANGES_MI[S.vecRange % 4], 0, BAR_H, SCR_W, SCR_H - BAR_H);
  Cells* cs = new Cells(); { DataLock l; *cs = CELLS; }
  tft.startWrite();
  // lat/lon graticule every degree
  for (int lo = floorf(v.west()); lo <= ceilf(v.east()); lo++) tft.drawFastVLine(v.sx(lo), BAR_H, SCR_H - BAR_H, TH.panel);
  for (int la = floorf(v.south()); la <= ceilf(v.north()); la++) tft.drawFastHLine(0, v.sy(la), SCR_W, TH.panel);
  drawOverlays(v, true);
  // storm cells + 30/60 min motion
  float kx = cosf(L.lat * 0.0174533f) * 69.17f;
  const Cell* threat = nullptr; float threatEta = 1e9, threatMiss = 0;
  tft.setClipRect(0, BAR_H, SCR_W, SCR_H - BAR_H);
  for (int i = 0; i < cs->n; i++) {
    const Cell& c = cs->c[i]; int x = v.sx(c.lon), y = v.sy(c.lat);
    uint16_t col = c.tvs ? TH.warn : c.dbz >= 60 ? TH.warn : c.dbz >= 50 ? TH.caution : c.dbz >= 40 ? TH.fg : TH.dim;
    float hd = (c.drct + 180) % 360 * 0.0174533f;          // NEXRAD reports where the storm comes FROM
    float mph = c.sknt * 1.15078f;
    if (mph > 1) {
      float dx = sinf(hd) * mph, dy = cosf(hd) * mph;    // miles per hour east/north
      int x1 = v.sx(c.lon + dx * 0.5f / kx), y1 = v.sy(c.lat + dy * 0.5f / 69.05f), x2 = v.sx(c.lon + dx / kx), y2 = v.sy(c.lat + dy / 69.05f);
      tft.drawLine(x, y, x2, y2, TH.dim); tft.fillCircle(x1, y1, 1, TH.dim); tft.fillCircle(x2, y2, 1, TH.dim);
      // closest approach to you
      float px = (c.lon - L.lon) * kx, py = (c.lat - L.lat) * 69.05f, vv = dx * dx + dy * dy, t = -(px * dx + py * dy) / vv;
      if (t > 0 && t < 1.5f) { float mx = px + dx * t, my = py + dy * t, miss = sqrtf(mx * mx + my * my);
        if (miss < 6 && c.dbz >= 45 && t < threatEta) { threat = &c; threatEta = t; threatMiss = miss; } }
    }
    int r = c.dbz >= 60 ? 4 : c.dbz >= 50 ? 3 : 2;
    tft.fillCircle(x, y, r, col);
    if (c.meso) tft.drawCircle(x, y, r + 3, TH.caution);
    if (c.tvs) { tft.fillTriangle(x - 6, y - 9, x + 6, y - 9, x, y - 1, TH.warn); }
    if (c.posh >= 50) txtf(x + 5, y + 2, TH.info, TH.small, textdatum_t::top_left, "%.1f\"", c.maxSize);
  }
  tft.clearClipRect();
  // legend + info
  txtf(4, BAR_H + 3, TH.dim, TH.small, textdatum_t::top_left, "CELLS %d  RANGE %s", cs->n, fmtDist(VEC_RANGES_MI[S.vecRange % 4] / 2).c_str());
  int lx = SCR_W - 4;
  const char* lg[4] = {"TOR", "SVR", "FFW", "TVS/MESO"}; uint16_t lc[4] = {TH.warn, TH.caution, TH.good, TH.warn};
  for (int i = 0; i < 4; i++) { txt(lg[i], lx, BAR_H + 3 + i * 10, lc[i], TH.small, textdatum_t::top_right); }
  if (threat) {
    char b[64]; snprintf(b, sizeof(b), "CELL %s %dDBZ  ETA %dMIN  PASSES %s", threat->id, threat->dbz, (int)(threatEta * 60), fmtDist(threatMiss).c_str());
    tft.fillRect(0, SCR_H - 18, SCR_W, 18, threat->tvs ? TH.warn : TH.caution); txt(b, 4, SCR_H - 9, TH.bg, TH.body, textdatum_t::middle_left);
  } else {
    char u[8] = "--"; if (cs->updated) fmtLocalTime(cs->updated, u, sizeof(u), "%H:%M");
    txtf(4, SCR_H - 12, TH.low, TH.small, textdatum_t::top_left, "NEXRAD STORM ATTRIBUTES (IEM) %s  TAP: RANGE", u);
  }
  tft.endWrite();
  delete cs;
}
bool pgVecEv(const TouchEv& e) { if (e.type != EV_TAP) return false; S.vecRange = (S.vecRange + 1) % 4; settingsSave(); netKick(J_CELLS); requestFullRedraw(); return true; }

// ------------------------------------------------------------------ MAP (walking)
// Web-Mercator. Tiles (if any) come from SD: /tiles/{z}/{x}/{y}.jpg (256 px, baseline JPEG).
static bool g_follow = true; static double g_mapLat = 0, g_mapLon = 0; static int g_lastPx = -9999, g_lastPy = -9999;
static inline double mx(double lon, int z) { return (lon + 180.0) / 360.0 * 256.0 * (1 << z); }
static inline double my(double lat, int z) { double r = lat * M_PI / 180; return (1 - log(tan(r) + 1 / cos(r)) / M_PI) / 2 * 256.0 * (1 << z); }
static inline double mlon(double x, int z) { return x / (256.0 * (1 << z)) * 360.0 - 180; }
static inline double mlat(double y, int z) { double n = M_PI - 2 * M_PI * y / (256.0 * (1 << z)); return 180 / M_PI * atan(0.5 * (exp(n) - exp(-n))); }
static const Btn BZ_IN = {250, 22, 30, 28}, BZ_OUT = {250, 54, 30, 28}, BZ_FOL = {250, 86, 30, 28};

// Base map: USGS National Map "USGSTopo" tiles (public domain, US coverage, baseline 256 px JPEG of ~10-25 KB, cached
// levels 0-16). Fetched on demand over one keep-alive TLS session and kept on the SD card as /tiles/{z}/{x}/{y}.jpg (the
// same layout tools/fetch_tiles.py writes), so each tile is downloaded once. Without a card tiles are streamed straight
// to the screen and the map only re-renders after a bigger move. Above z16 the z16 tile is pixel-doubled.
#define TILE_HOST "basemap.nationalmap.gov"
#define TILE_PATH "/arcgis/rest/services/USGSTopo/MapServer/tile/%d/%d/%d"     // z / y / x
#define TILE_MAXZ 16
struct TileMiss { int8_t z; int32_t x, y; uint32_t at; };
static TileMiss g_tileMiss[24]; static int g_tileMissN = 0;
static bool tileMissed(int z, int x, int y) {
  for (int i = 0; i < g_tileMissN; i++) if (g_tileMiss[i].z == z && g_tileMiss[i].x == x && g_tileMiss[i].y == y && millis() - g_tileMiss[i].at < 600000) return true;
  return false;
}
static void tileMiss(int z, int x, int y) { TileMiss& m = g_tileMiss[g_tileMissN < 24 ? g_tileMissN++ : (int)(millis() % 24)]; m = {(int8_t)z, x, y, millis()}; }
static char g_tileNote[28] = "";

// Draws every tile that covers the map area. Returns how many were drawn.
static int drawTiles(int z, double cxp, double cyp, int ox, int oy) {
  int tz = min(z, TILE_MAXZ), u = 1 << (z - tz), T = 256 * u, nt = 1 << tz;
  int tx0 = (int)floor((cxp - ox) / T), tx1 = (int)floor((cxp + SCR_W - ox - 1) / T);
  int ty0 = (int)floor((cyp - (oy - BAR_H)) / T), ty1 = (int)floor((cyp + (SCR_H - oy) - 1) / T);
  struct Need { int tx, ty, px, py; bool done; } need[9]; int nn = 0, drawn = 0;
  for (int ty = ty0; ty <= ty1; ty++) for (int tx = tx0; tx <= tx1 && nn < 9; tx++) {
    int px = (int)(tx * (double)T - lround(cxp)) + ox, py = (int)(ty * (double)T - lround(cyp)) + oy;
    need[nn++] = {tx, ty, px, py, false};
  }
  auto opts = [&](const Need& n) { JpegOpts o; o.x = n.px; o.y = n.py; o.maxW = 256; o.center = false; o.up = u; return o; };
  // 1) the SD card
  int missing = 0;
  for (int i = 0; i < nn; i++) {
    Need& n = need[i]; if (n.ty < 0 || n.ty >= nt) continue;      // beyond the poles: left blank
    int wx = ((n.tx % nt) + nt) % nt; char p[48]; snprintf(p, sizeof(p), "/tiles/%d/%d/%d.jpg", tz, wx, n.ty);
    if (g_sdOk && SD.exists(p) && jpegDrawFile(p, opts(n))) { n.done = true; drawn++; } else missing++;
  }
  // 2) the network, one TLS session for all missing tiles
  if (missing && wifiUp()) {
    const char* paths[9]; char pbuf[9][72]; int idx[9], np = 0;
    for (int i = 0; i < nn; i++) { Need& n = need[i]; if (n.done || n.ty < 0 || n.ty >= nt) continue; int wx = ((n.tx % nt) + nt) % nt;
      if (tileMissed(tz, wx, n.ty)) continue;
      snprintf(pbuf[np], sizeof(pbuf[np]), TILE_PATH, tz, n.ty, wx); paths[np] = pbuf[np]; idx[np++] = i; }
    if (np) {
      tft.fillRect(0, BAR_H + 14, 150, 14, TH.bg); txtf(4, BAR_H + 16, TH.caution, TH.small, textdatum_t::top_left, "LOADING %d TILE%s...", np, np > 1 ? "S" : "");
      tft.endWrite();
      g_uiWantsNet = true; bool locked = netLock(20000); g_uiWantsNet = false;
      if (locked) {
        int got = httpGetMany(TILE_HOST, paths, np, [&](int k, int code, Stream& s, int len) {
          Need& n = need[idx[k]]; int wx = ((n.tx % nt) + nt) % nt;
          if (code != 200 || len <= 0) { Serial.printf("[tiles] z%d %d/%d -> %d\n", tz, wx, n.ty, code); tileMiss(tz, wx, n.ty); return false; }
          bool ok;
          if (g_sdOk) {
            char d[32], p[48], tmp[56]; snprintf(d, sizeof(d), "/tiles/%d/%d", tz, wx); sdMkdirs(d);
            snprintf(p, sizeof(p), "%s/%d.jpg", d, n.ty); snprintf(tmp, sizeof(tmp), "%s.part", p);
            File f = SD.open(tmp, FILE_WRITE); ok = (bool)f; int total = 0;
            if (f) { uint8_t b[512]; while (total < len) { size_t r = s.readBytes((char*)b, min(len - total, (int)sizeof(b))); if (!r) break; f.write(b, r); total += r; } f.close(); }
            ok = ok && total == len;
            if (ok) { SD.remove(p); ok = SD.rename(tmp, p); } else SD.remove(tmp);
            tft.startWrite(); if (ok) ok = jpegDrawFile(p, opts(n)); tft.endWrite();
            if (!ok) SD.remove(p);
          } else ok = jpegDrawStream(s, len, opts(n));
          if (ok) { n.done = true; drawn++; } else tileMiss(tz, wx, n.ty);
          return ok;
        });
        netUnlock();
        snprintf(g_tileNote, sizeof(g_tileNote), got < 0 ? "TILE SERVER UNREACHABLE" : got < np ? "SOME TILES MISSING" : "");
      } else strlcpy(g_tileNote, "NET BUSY", sizeof(g_tileNote));
      tft.startWrite();
    }
  } else if (missing && !wifiUp()) strlcpy(g_tileNote, g_sdOk ? "NO WIFI: CACHED TILES ONLY" : "NO WIFI", sizeof(g_tileNote));
  else g_tileNote[0] = 0;
  for (int i = 0; i < nn; i++) if (!need[i].done) {
    const Need& n = need[i]; int cx0 = max(n.px, 0), cy0 = max(n.py, BAR_H), cx1 = min(n.px + T, SCR_W), cy1 = min(n.py + T, SCR_H);
    if (cx1 > cx0 && cy1 > cy0) tft.fillRect(cx0, cy0, cx1 - cx0, cy1 - cy0, TH.bg);
  }
  return drawn;
}

static void mapCenter(double& la, double& lo) {
  if (g_follow) { if (G.fix) { la = G.lat; lo = G.lon; } else if (g_homeSet) { la = g_home.lat; lo = g_home.lon; } else { Loc L = currentLoc(); la = L.lat; lo = L.lon; } g_mapLat = la; g_mapLon = lo; }
  else { la = g_mapLat; lo = g_mapLon; }
}
void pgMapDraw(bool full) {
  int z = constrain(S.mapZoom, 3, 19);
  double la, lo; mapCenter(la, lo);
  double cxp = mx(lo, z), cyp = my(la, z);
  int ox = SCR_W / 2, oy = BAR_H + (SCR_H - BAR_H) / 2;
  auto SX = [&](double lon) { return (int)lround(mx(lon, z) - cxp) + ox; };
  auto SY = [&](double lat) { return (int)lround(my(lat, z) - cyp) + oy; };
  // redraw only if we moved a few pixels (or forced)
  int youX = G.fix ? SX(G.lon) : -1, youY = G.fix ? SY(G.lat) : -1;
  int moveThr = g_sdOk ? 4 : 40;            // without a card every re-render downloads the tiles again
  if (!full && abs(youX - g_lastPx) < moveThr && abs(youY - g_lastPy) < moveThr) return;
  g_lastPx = youX; g_lastPy = youY;
  tft.startWrite();
  // base layer
  bool tiles = drawTiles(z, cxp, cyp, ox, oy) > 0;
  // metric grid (vector mode, or on top of tiles faintly)
  double mpp = 156543.03 * cos(la * M_PI / 180) / (1 << z);
  const float steps[] = {10, 25, 50, 100, 250, 500, 1000, 2500, 5000, 10000, 25000, 50000};
  float step = steps[11]; for (float s : steps) if (s / mpp >= 45) { step = s; break; }
  if (!tiles) {
    double kx = 111320.0 * cos(la * M_PI / 180), ky = 110540.0;
    double gx0 = floor((lo - SCR_W * mpp / kx) * kx / step) * step / kx, gy0 = floor((la - SCR_H * mpp / ky) * ky / step) * step / ky;
    for (double g = gx0; SX(g) < SCR_W; g += step / kx) { int x = SX(g); if (x >= 0) tft.drawFastVLine(x, BAR_H, SCR_H - BAR_H, TH.panel == TH.bg ? TH.line : TH.line); }
    for (double g = gy0; g < la + SCR_H * mpp / ky; g += step / ky) { int y = SY(g); if (y >= BAR_H && y < SCR_H) tft.drawFastHLine(0, y, SCR_W, TH.line); }
  }
  tft.setClipRect(0, BAR_H, SCR_W, SCR_H - BAR_H);
  // breadcrumb track
  int px = 0, py = 0;
  for (int i = 0; i < g_trackCount; i++) {
    const GeoPt& p = g_track[(g_trackHead - g_trackCount + i + TRACK_POINTS) % TRACK_POINTS];
    int x = SX(p.lon), y = SY(p.lat);
    if (i) { tft.drawLine(px, py, x, y, TH.info); tft.drawLine(px + 1, py, x + 1, y, TH.info); }
    px = x; py = y;
  }
  // home + waypoints
  if (g_homeSet) houseIcon(SX(g_home.lon), SY(g_home.lat), TH.caution);
  for (int i = 0; i < g_wpCount; i++) {
    int x = SX(g_wp[i].lon), y = SY(g_wp[i].lat); bool sel = i == g_wpSel; uint16_t c = sel ? TH.warn : TH.fg;
    tft.fillTriangle(x, y - 6, x - 5, y, x + 5, y, c); tft.fillTriangle(x, y + 6, x - 5, y, x + 5, y, c);
    txt(g_wp[i].name, x + 7, y - 4, c, TH.small);
  }
  // you
  if (G.fix) {
    if (g_wpSel >= 0) { int wx = SX(g_wp[g_wpSel].lon), wy = SY(g_wp[g_wpSel].lat);
      for (int k = 0; k < 20; k += 2) { tft.drawLine(youX + (wx - youX) * k / 20, youY + (wy - youY) * k / 20, youX + (wx - youX) * (k + 1) / 20, youY + (wy - youY) * (k + 1) / 20, TH.warn); } }
    youMarker(youX, youY, TH.fg, G.kmh > 1.5f ? G.course : -1);
  }
  tft.clearClipRect();
  // scale bar
  int sl = step / mpp; tft.fillRect(6, SCR_H - 40, sl, 3, TH.fg);
  txt(step >= 1000 ? (String(step / 1000, step >= 10000 ? 0 : 1) + "KM").c_str() : (String((int)step) + "M").c_str(), 6, SCR_H - 52, TH.fg, TH.small);
  // buttons
  drawBtn(BZ_IN, "+"); drawBtn(BZ_OUT, "-"); drawBtn(BZ_FOL, g_follow ? "@" : "o", g_follow);
  txtf(4, BAR_H + 3, tiles ? TH.fg : TH.dim, TH.small, textdatum_t::top_left, "Z%d %s%s", z, tiles ? (z > TILE_MAXZ ? "USGS TOPO (ZOOMED)" : "USGS TOPO") : "GRID", g_sdOk ? "" : "  NO SD");
  if (g_tileNote[0]) txt(g_tileNote, 4, BAR_H + 16, TH.caution, TH.small);
  if (tiles) txt("USGS NATIONAL MAP", SCR_W - 4, SCR_H - 42, TH.dim, TH.small, textdatum_t::top_right);
  // info strip
  tft.fillRect(0, SCR_H - 30, SCR_W, 30, TH.bg); tft.drawFastHLine(0, SCR_H - 30, SCR_W, TH.line);
  if (!G.fix) txt("NO GPS FIX - SHOWING HOME/CITY", 4, SCR_H - 22, TH.caution, TH.body);
  else {
    if (g_wpSel >= 0) { float d = distMi(G.lat, G.lon, g_wp[g_wpSel].lat, g_wp[g_wpSel].lon), b = bearingDeg(G.lat, G.lon, g_wp[g_wpSel].lat, g_wp[g_wpSel].lon);
      txtf(4, SCR_H - 28, TH.warn, TH.body, textdatum_t::top_left, "%s %s %03d %s", g_wp[g_wpSel].name, fmtDist(d).c_str(), (int)b, compass16(b)); }
    if (g_homeSet) { float d = distMi(G.lat, G.lon, g_home.lat, g_home.lon), b = bearingDeg(G.lat, G.lon, g_home.lat, g_home.lon);
      txtf(4, SCR_H - 13, TH.caution, TH.small, textdatum_t::top_left, "HOME %s %03d %s", fmtDist(d).c_str(), (int)b, compass16(b)); }
    txtf(SCR_W - 4, SCR_H - 26, TH.fg, TH.small, textdatum_t::top_right, "%s", fmtSpeed(G.kmh / 1.609f).c_str());
    txtf(SCR_W - 4, SCR_H - 13, TH.dim, TH.small, textdatum_t::top_right, "TRK %d PTS", g_trackCount);
  }
  tft.endWrite();
}
bool pgMapEv(const TouchEv& e) {
  if (e.type == EV_TAP) {
    if (hit(BZ_IN, e.x, e.y)) { S.mapZoom = min(19, S.mapZoom + 1); settingsSave(); requestFullRedraw(); return true; }
    if (hit(BZ_OUT, e.x, e.y)) { S.mapZoom = max(3, S.mapZoom - 1); settingsSave(); requestFullRedraw(); return true; }
    if (hit(BZ_FOL, e.x, e.y)) { g_follow = !g_follow; requestFullRedraw(); return true; }
    // tap a waypoint to select it
    int z = S.mapZoom; double la, lo; mapCenter(la, lo); double cx = mx(lo, z), cy = my(la, z);
    for (int i = 0; i < g_wpCount; i++) { int x = (int)(mx(g_wp[i].lon, z) - cx) + SCR_W / 2, y = (int)(my(g_wp[i].lat, z) - cy) + BAR_H + (SCR_H - BAR_H) / 2;
      if (abs(x - e.x) < 14 && abs(y - e.y) < 14) { g_wpSel = i; pointsSave(); requestFullRedraw(); return true; } }
    // otherwise recentre on the tap (stops following)
    g_follow = false; g_mapLat = mlat(cy + (e.y - BAR_H - (SCR_H - BAR_H) / 2), z); g_mapLon = mlon(cx + (e.x - SCR_W / 2), z); requestFullRedraw(); return true;
  }
  if (e.type == EV_SWIPE_U) { S.mapZoom = min(19, S.mapZoom + 1); requestFullRedraw(); return true; }
  if (e.type == EV_SWIPE_D) { S.mapZoom = max(3, S.mapZoom - 1); requestFullRedraw(); return true; }
  return false;
}
int pgMapMenu(const char** it) {
  it[0] = "SET HOME (GPS FIX)"; it[1] = "ADD WAYPOINT (GPS FIX)"; it[2] = "ADD WAYPOINT AT PRESS POINT";
  it[3] = "NEXT WAYPOINT"; it[4] = "DELETE SELECTED WAYPOINT"; it[5] = "CLEAR TRACK"; it[6] = "FOLLOW ME"; return 7;
}
void pgMapPick(int i, const TouchEv& at) {
  switch (i) {
    case 0: if (G.fix) { setHomeHere({G.lat, G.lon}); toast("HOME SET"); } else toast("NO GPS FIX", TH.warn); break;
    case 1: if (!G.fix) toast("NO GPS FIX", TH.warn); else if (addWaypoint({G.lat, G.lon})) toast("WAYPOINT ADDED"); else toast("WAYPOINT LIST FULL", TH.warn); break;
    case 2: { int z = S.mapZoom; double la, lo; mapCenter(la, lo); double cx = mx(lo, z), cy = my(la, z);
      GeoPt p{(float)mlat(cy + (at.y - BAR_H - (SCR_H - BAR_H) / 2), z), (float)mlon(cx + (at.x - SCR_W / 2), z)};
      if (addWaypoint(p)) toast("WAYPOINT ADDED"); break; }
    case 3: if (g_wpCount) { g_wpSel = (g_wpSel + 1) % g_wpCount; pointsSave(); } break;
    case 4: deleteWaypoint(g_wpSel); break;
    case 5: clearTrack(); break;
    case 6: g_follow = true; break;
  }
  requestFullRedraw();
}

// ------------------------------------------------------------------ GPS
// Buttons along the bottom (kept clear of the 22 px page-flip edges). CLEAR needs a second tap within 4 s.
static const Btn GPB[3] = {{24, 206, 88, 30}, {116, 206, 88, 30}, {208, 206, 88, 30}};
static uint32_t g_clearArmed = 0;
static bool clearArmed() { return g_clearArmed && millis() - g_clearArmed < 4000; }
static void gpsButtons() {
  drawBtn(GPB[0], "RESET HOME", false, TH.caution);
  drawBtn(GPB[1], "ADD WAYPT", false, TH.fg);
  if (clearArmed()) drawBtn(GPB[2], "TAP AGAIN", true, TH.warn);
  else drawBtn(GPB[2], g_wpCount ? "CLEAR WPTS" : "NO WPTS", false, g_wpCount ? TH.warn : TH.low);
}
bool pgGpsEv(const TouchEv& e) {
  if (e.type != EV_TAP) return false;
  if (hit(GPB[0], e.x, e.y)) {
    if (!G.fix) toast("NO GPS FIX", TH.warn);
    else { setHomeHere({G.lat, G.lon}); char m[40]; snprintf(m, sizeof(m), "HOME SET %.5f %.5f", G.lat, G.lon); toast(m); }
    g_clearArmed = 0; requestFullRedraw(); return true;
  }
  if (hit(GPB[1], e.x, e.y)) {
    if (!G.fix) toast("NO GPS FIX", TH.warn);
    else if (addWaypoint({G.lat, G.lon})) { char m[32]; snprintf(m, sizeof(m), "SAVED %s", g_wp[g_wpCount - 1].name); toast(m); }
    else toast("WAYPOINT LIST FULL (24)", TH.warn);
    g_clearArmed = 0; requestFullRedraw(); return true;
  }
  if (hit(GPB[2], e.x, e.y)) {
    if (!g_wpCount) { toast("NO WAYPOINTS"); return true; }
    if (clearArmed()) { int n = g_wpCount; clearWaypoints(); g_clearArmed = 0; char m[32]; snprintf(m, sizeof(m), "CLEARED %d WAYPOINTS", n); toast(m); }
    else { g_clearArmed = millis(); char m[40]; snprintf(m, sizeof(m), "TAP AGAIN TO CLEAR %d", g_wpCount); toast(m, TH.warn); }
    requestFullRedraw(); return true;
  }
  return false;
}
void pgGpsDraw(bool full) {
  if (full) clearContent();
  if (g_clearArmed && !clearArmed()) g_clearArmed = 0;     // confirm window ran out: button goes back to CLEAR
  tft.startWrite();
  tft.fillRect(0, BAR_H, 186, 204 - BAR_H, TH.bg);
  int y = 20;
  if (G.chars == 0 && millis() > 6000) { txt("NO NMEA DATA FROM GPS", 6, y, TH.warn, TH.body); txt("CHECK WIRING: GPS TX -> IO35/22", 6, y + 18, TH.dim, TH.small); y += 36; }
  else if (!G.fix) { txtf(6, y, TH.caution, TH.body, textdatum_t::top_left, "SEARCHING  %d SATS IN VIEW", G.satsView); y += 22; }
  if (G.fix) {
    txtf(6, y, TH.fg, TH.big, textdatum_t::top_left, "%.5f", G.lat); y += 28;
    txtf(6, y, TH.fg, TH.big, textdatum_t::top_left, "%.5f", G.lon); y += 30;
    auto dms = [](float v, char pos, char neg, char* out) { char h = v >= 0 ? pos : neg; v = fabsf(v); int d = v; float m = (v - d) * 60; int mi = m; float s = (m - mi) * 60; sprintf(out, "%d %02d' %04.1f\" %c", d, mi, s, h); };
    char a[24], b[24]; dms(G.lat, 'N', 'S', a); dms(G.lon, 'E', 'W', b);
    txtf(6, y, TH.dim, TH.small, textdatum_t::top_left, "%s   %s", a, b); y += 14;
  }
  const char* k[6] = {"ALTITUDE", "SPEED", "COURSE", "HDOP", "SATS USED/VIEW", "FIX AGE"};
  char v[6][20];
  snprintf(v[0], 20, S.metric ? "%.0f M" : "%.0f FT", S.metric ? G.altM : G.altM * 3.281f);
  snprintf(v[1], 20, "%s", fmtSpeed(G.kmh / 1.609f).c_str()); snprintf(v[2], 20, "%03.0f %s", G.course, compass16(G.course));
  snprintf(v[3], 20, "%.1f", G.hdop); snprintf(v[4], 20, "%d / %d", G.satsUsed, G.satsView);
  if (G.fixAgeMs == 0xFFFFFFFF) strcpy(v[5], "--"); else snprintf(v[5], 20, "%.1f S", G.fixAgeMs / 1000.f);
  for (int i = 0; i < 6; i++) label(6 + (i % 2) * 92, max(y, 100) + (i / 2) * 26, k[i], v[i], i == 3 && G.hdop > 5 ? TH.caution : 0);
  // compass with arrows to home and selected waypoint
  int cx = 252, cy = 110, r = 56;
  tft.fillRect(188, BAR_H, SCR_W - 188, 204 - BAR_H, TH.bg);
  tft.drawCircle(cx, cy, r, TH.line); tft.drawCircle(cx, cy, r - 1, TH.line);
  for (int d = 0; d < 360; d += 30) { float a = d * 0.0174533f; tft.drawLine(cx + (r - 5) * sinf(a), cy - (r - 5) * cosf(a), cx + r * sinf(a), cy - r * cosf(a), TH.dim); }
  txt("N", cx, cy - r - 1, TH.fg, TH.small, textdatum_t::bottom_center);
  auto arrow = [&](float brg, uint16_t c, int len) { float a = brg * 0.0174533f; int ex = cx + len * sinf(a), ey = cy - len * cosf(a);
    tft.drawLine(cx, cy, ex, ey, c); tft.drawLine(cx + 1, cy, ex + 1, ey, c); tft.fillCircle(ex, ey, 4, c); };
  int ly = cy + r + 8;
  if (G.fix && g_homeSet) { float b = bearingDeg(G.lat, G.lon, g_home.lat, g_home.lon); arrow(b, TH.caution, r - 8);
    txtf(cx, ly, TH.caution, TH.small, textdatum_t::top_center, "HOME %s %s", fmtDist(distMi(G.lat, G.lon, g_home.lat, g_home.lon)).c_str(), compass16(b)); ly += 12; }
  if (G.fix && g_wpSel >= 0) { float b = bearingDeg(G.lat, G.lon, g_wp[g_wpSel].lat, g_wp[g_wpSel].lon); arrow(b, TH.warn, r - 18);
    txtf(cx, ly, TH.warn, TH.small, textdatum_t::top_center, "%s %s %s", g_wp[g_wpSel].name, fmtDist(distMi(G.lat, G.lon, g_wp[g_wpSel].lat, g_wp[g_wpSel].lon)).c_str(), compass16(b)); ly += 12; }
  if (G.fix && G.kmh > 1.5f) arrow(G.course, TH.fg, r - 28);
  if (!g_homeSet && ly < 196) txt("NO HOME SET", cx, ly, TH.low, TH.small, textdatum_t::top_center);
  if (g_wpCount && ly + 12 < 204) txtf(cx, ly + (g_homeSet ? 0 : 12), TH.dim, TH.small, textdatum_t::top_center, "%d WAYPOINT%s", g_wpCount, g_wpCount > 1 ? "S" : "");
  gpsButtons();
  tft.endWrite();
}
int pgGpsMenu(const char** it) { it[0] = "SET HOME (GPS FIX)"; it[1] = "ADD WAYPOINT (GPS FIX)"; it[2] = "NEXT WAYPOINT"; it[3] = "CLEAR HOME"; it[4] = "CLEAR ALL WAYPOINTS"; return 5; }
void pgGpsPick(int i, const TouchEv&) {
  if (i == 0) { if (G.fix) { setHomeHere({G.lat, G.lon}); toast("HOME SET"); } else toast("NO GPS FIX", TH.warn); }
  if (i == 1) { if (G.fix && addWaypoint({G.lat, G.lon})) toast("WAYPOINT ADDED"); else toast(G.fix ? "WAYPOINT LIST FULL" : "NO GPS FIX", TH.warn); }
  if (i == 2 && g_wpCount) { g_wpSel = (g_wpSel + 1) % g_wpCount; pointsSave(); }
  if (i == 3) { g_homeSet = false; pointsSave(); }
  if (i == 4) { clearWaypoints(); toast("WAYPOINTS CLEARED"); }   // reached through a menu = already a deliberate second step
  requestFullRedraw();
}

// ------------------------------------------------------------------ QUAKES
void pgQuakeDraw(bool full) {
  clearContent();
  Loc L = currentLoc(); Quakes* q = new Quakes(); { DataLock l; *q = QK; }
  GeoView v;
  if (S.quakeConus) v.box(23.5f, -126, 50.5f, -65, 0, BAR_H, SCR_W, SCR_H - BAR_H - 30);
  else v.center(L.lat, L.lon, 440, 0, BAR_H, SCR_W, SCR_H - BAR_H - 30);
  tft.startWrite();
  geoLines(v, nullptr, 0, TH.line);
  if (!S.quakeConus) geoRings(v, L.lat, L.lon, 100, 2, TH.panel == TH.bg ? TH.line : TH.line, true);
  youMarker(v.sx(L.lon), v.sy(L.lat), TH.fg);
  int big = -1; time_t now = nowUtc();
  tft.setClipRect(v.x, v.y, v.w, v.h);
  for (int i = q->n - 1; i >= 0; i--) {   // oldest first so newest draw on top
    const Quake& e = q->q[i]; int x = v.sx(e.lon), y = v.sy(e.lat), r = 2 + (int)((e.mag - 2) * 3);
    uint16_t c = e.mag >= 5 ? TH.warn : e.mag >= 4 ? TH.caution : e.mag >= 3 ? TH.fg : TH.dim;
    if (now - e.t < 86400) tft.fillCircle(x, y, r, c); else tft.drawCircle(x, y, r, c);
    if (big < 0 || e.mag > q->q[big].mag) big = i;
  }
  tft.clearClipRect();
  hline(SCR_H - 30);
  txtf(4, BAR_H + 3, TH.dim, TH.small, textdatum_t::top_left, "%s  %d EVENTS  M%s+  %s", S.quakeConus ? "CONTINENTAL US" : "200 MI RADIUS", q->n, S.quakeConus ? "2.5" : "2", S.quakeConus ? "3 DAYS" : "14 DAYS");
  txt("FILLED = LAST 24H", SCR_W - 4, BAR_H + 3, TH.low, TH.small, textdatum_t::top_right);
  if (q->n) {
    const Quake& e = q->q[0]; char ago[16]; long s = now - e.t; if (s < 3600) snprintf(ago, sizeof(ago), "%ldM AGO", s / 60); else if (s < 172800) snprintf(ago, sizeof(ago), "%ldH AGO", s / 3600); else snprintf(ago, sizeof(ago), "%ldD AGO", s / 86400);
    txtf(4, SCR_H - 27, TH.fg, TH.body, textdatum_t::top_left, "LATEST M%.1f %s", e.mag, ago);
    txt(e.place, 4, SCR_H - 11, TH.dim, TH.small);
    if (big >= 0) txtf(SCR_W - 4, SCR_H - 27, q->q[big].mag >= 4 ? TH.caution : TH.fg, TH.body, textdatum_t::top_right, "MAX M%.1f", q->q[big].mag);
  } else txt(q->ok ? "NO QUAKES IN RANGE" : "WAITING FOR USGS", 4, SCR_H - 24, TH.low, TH.body);
  txt("TAP: LOCAL / CONUS", SCR_W - 4, SCR_H - 11, TH.low, TH.small, textdatum_t::top_right);
  tft.endWrite();
  delete q;
}
bool pgQuakeEv(const TouchEv& e) { if (e.type != EV_TAP) return false; S.quakeConus = !S.quakeConus; settingsSave(); { DataLock l; QK.n = 0; QK.ok = false; } netKick(J_QUAKES); requestFullRedraw(); return true; }
