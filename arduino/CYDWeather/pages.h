#pragma once
#include "ui.h"

struct Page {
  const char* name;
  void (*draw)(bool full);                 // full = clear + draw everything
  bool (*onEvent)(const TouchEv& e);       // taps inside the content area; true = handled
  int  (*menu)(const char** items);        // long-press items for this page (may be null)
  void (*menuPick)(int idx, const TouchEv& at);
  uint16_t tickMs;                         // call draw(false) this often (0 = never)
  bool redrawOnData;                       // full redraw when any dataset changes
};
extern Page PAGES[]; extern const int NUM_PAGES; extern int g_page;
void requestFullRedraw();

// ---- geographic view for map-like pages (equirectangular, matches EPSG:4326 WMS images)
struct GeoView {
  float lat0, lon0, pxLat, pxLon; int x, y, w, h;
  void center(float lat, float lon, float milesAcross, int x_, int y_, int w_, int h_);
  void box(float south, float west, float north, float east, int x_, int y_, int w_, int h_);
  inline int sx(float lon) const { return x + w / 2 + (int)lroundf((lon - lon0) * pxLon); }
  inline int sy(float lat) const { return y + h / 2 - (int)lroundf((lat - lat0) * pxLat); }
  GeoPt geo(int px, int py) const { return {lat0 - (py - y - h / 2) / pxLat, lon0 + (px - x - w / 2) / pxLon}; }
  float west() const { return lon0 - w / 2.f / pxLon; } float east() const { return lon0 + w / 2.f / pxLon; }
  float south() const { return lat0 - h / 2.f / pxLat; } float north() const { return lat0 + h / 2.f / pxLat; }
  float milesPerPx() const { return 69.05f / pxLat; }
};
void geoLines(const GeoView& v, const int16_t* data, size_t len, uint16_t col);
void geoPoly(const GeoView& v, const GeoPt* p, int n, uint16_t col, bool thick);
void geoRings(const GeoView& v, float lat, float lon, float stepMi, int n, uint16_t col, bool labels);
void youMarker(int x, int y, uint16_t col, float headingDeg = -1);
void houseIcon(int x, int y, uint16_t col);
void lockIcon(int x, int y, uint16_t col);
uint16_t sbwColor(const char* ph);
const char* sbwName(const char* ph);
const char* wmoText(int code);

// page implementations
void pgNowDraw(bool); bool pgNowEv(const TouchEv&);
void pgFcDraw(bool); bool pgFcEv(const TouchEv&);
void pgAlertsDraw(bool); bool pgAlertsEv(const TouchEv&);
void pgRadarDraw(bool); bool pgRadarEv(const TouchEv&); int pgRadarMenu(const char**); void pgRadarPick(int, const TouchEv&);
void pgVecDraw(bool); bool pgVecEv(const TouchEv&);
void pgMapDraw(bool); bool pgMapEv(const TouchEv&); int pgMapMenu(const char**); void pgMapPick(int, const TouchEv&);
void pgGpsDraw(bool); bool pgGpsEv(const TouchEv&); int pgGpsMenu(const char**); void pgGpsPick(int, const TouchEv&);
void pgQuakeDraw(bool); bool pgQuakeEv(const TouchEv&);
void pgSpaceDraw(bool);
void pgCmeDraw(bool);
void pgSunDraw(bool); bool pgSunEv(const TouchEv&);
void pgSkyDraw(bool);
void pgLaunchDraw(bool);
void pgGrokDraw(bool); bool pgGrokEv(const TouchEv&); void pgGrokLeave();
void pgSysDraw(bool); bool pgSysEv(const TouchEv&);

// system screens
void settingsMenu();
void wifiScreen();
void locationMenu();
void takeoverCheck();          // full-screen tornado/severe warning
void alertIndicators();        // LED + backlight
void testTakeover();
