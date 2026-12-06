// WiFi (multi-network, NVS), the single-fetch HTTPS helper, and the background
// scheduler that refreshes every dataset on its own interval (alerts first).
// Runs on core 0. It never touches the display; pages read the data structs.
#include "app.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <ArduinoJson.h>
#include <SD.h>
#include <Sgp4.h>

#include "cert_bundle.h"

Forecast FC; Current CUR; Air AIR; Alerts AL; SbwSet SBW; Cells CELLS; SpaceWx SW; CmeSet CME; Quakes QK; Sats SATS; Launches LL; Grok GROK;
SemaphoreHandle_t g_dataMutex;
volatile uint32_t g_dataGen = 0;
volatile bool g_uiWantsNet = false;
volatile int g_pageVisible = -1;      // set by main: lets the scheduler boost what you are looking at
extern const int PAGE_RADAR, PAGE_VECTOR, PAGE_SKY, PAGE_QUAKES;
static SemaphoreHandle_t g_netMutex;
time_t g_jobLast[J_COUNT]; int g_jobCode[J_COUNT];
static volatile bool g_kick[J_COUNT];
const char* JOB_NAMES[] = {"alerts", "sbw", "cells", "points", "forecast", "current", "air", "space", "hamqsl", "donki", "quakes", "tle", "passes", "launch", "ntfy"};
static char g_grokPending[600] = ""; static volatile bool g_grokHasPending = false;
static time_t g_grokSince = 0;

time_t nowUtc() { return time(nullptr); }
bool timeValid() { return time(nullptr) > 1700000000; }
bool wifiUp() { return WiFi.status() == WL_CONNECTED; }
int wifiRssi() { return WiFi.RSSI(); }
bool netLock(uint32_t ms) { return xSemaphoreTake(g_netMutex, pdMS_TO_TICKS(ms)) == pdTRUE; }
void netUnlock() { xSemaphoreGive(g_netMutex); }
void netKick(int j) { if (j >= 0 && j < J_COUNT) g_kick[j] = true; }
static void bump() { g_dataGen++; }

// ---------------------------------------------------------------- saved networks
// Stored in NVS (Preferences namespace "wifi"). NOT encrypted unless you enable
// ESP32 flash encryption + NVS encryption - see README.
int wifiSavedList(char out[][33], int max) {
  Preferences p; p.begin("wifi", true); int n = min((int)p.getUChar("n", 0), max);
  for (int i = 0; i < n; i++) { String k = "s" + String(i); strlcpy(out[i], p.getString(k.c_str(), "").c_str(), 33); }
  p.end(); return n;
}
static String savedPass(const char* ssid) {
  Preferences p; p.begin("wifi", true); int n = p.getUChar("n", 0); String r; bool found = false;
  for (int i = 0; i < n && !found; i++) if (p.getString(("s" + String(i)).c_str(), "") == ssid) { r = p.getString(("p" + String(i)).c_str(), ""); found = true; }
  p.end(); return found ? r : String("\x01");
}
void wifiSaveNetwork(const char* ssid, const char* pass) {
  char list[MAX_WIFI_SAVED][33]; int n = wifiSavedList(list, MAX_WIFI_SAVED);
  Preferences p; p.begin("wifi", false);
  String pw[MAX_WIFI_SAVED]; for (int i = 0; i < n; i++) pw[i] = p.getString(("p" + String(i)).c_str(), "");
  // put the new/updated network first, drop the oldest if full
  String ss[MAX_WIFI_SAVED], pp[MAX_WIFI_SAVED]; int m = 0; ss[m] = ssid; pp[m++] = pass;
  for (int i = 0; i < n && m < MAX_WIFI_SAVED; i++) if (strcmp(list[i], ssid)) { ss[m] = list[i]; pp[m++] = pw[i]; }
  for (int i = 0; i < m; i++) { p.putString(("s" + String(i)).c_str(), ss[i]); p.putString(("p" + String(i)).c_str(), pp[i]); }
  p.putUChar("n", m); p.end();
}
void wifiForget(const char* ssid) {
  char list[MAX_WIFI_SAVED][33]; int n = wifiSavedList(list, MAX_WIFI_SAVED);
  Preferences p; p.begin("wifi", false);
  String pw[MAX_WIFI_SAVED]; for (int i = 0; i < n; i++) pw[i] = p.getString(("p" + String(i)).c_str(), "");
  int m = 0; for (int i = 0; i < n; i++) if (strcmp(list[i], ssid)) { p.putString(("s" + String(m)).c_str(), list[i]); p.putString(("p" + String(m)).c_str(), pw[i]); m++; }
  p.putUChar("n", m); p.end(); WiFi.disconnect();
}
static volatile bool g_connectNow = false;
void wifiConnectNow() { g_connectNow = true; }

// Scan, pick the strongest network we know, connect. Called by the net task.
static void wifiTryConnect() {
  char list[MAX_WIFI_SAVED][33]; int n = wifiSavedList(list, MAX_WIFI_SAVED);
  if (!n) return;
  if (!netLock(50)) return;
  int found = WiFi.scanNetworks(false, false);
  int best = -1, bestRssi = -999;
  for (int i = 0; i < found; i++) for (int k = 0; k < n; k++)
    if (WiFi.SSID(i) == list[k] && WiFi.RSSI(i) > bestRssi) { best = k; bestRssi = WiFi.RSSI(i); }
  WiFi.scanDelete();
  if (best >= 0) {
    String pw = savedPass(list[best]);
    Serial.printf("[wifi] joining %s (%d dBm)\n", list[best], bestRssi);
    WiFi.begin(list[best], pw.c_str());
    for (int i = 0; i < 40 && WiFi.status() != WL_CONNECTED; i++) vTaskDelay(pdMS_TO_TICKS(250));
  }
  netUnlock();
}

// ---------------------------------------------------------------- HTTPS GET
bool httpGet(const char* url, const std::function<bool(Stream&, int)>& fn, int* codeOut, const char* accept) {
  WiFiClientSecure c; c.setCACertBundle(rootca_crt_bundle); c.setTimeout(15);
  HTTPClient h;
  h.useHTTP10(true);   // no chunked transfer-encoding: the body can be streamed straight into parsers/decoders
  h.setTimeout(15000); h.setConnectTimeout(10000);
  h.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  h.setUserAgent(USER_AGENT);
  if (!h.begin(c, url)) { if (codeOut) *codeOut = -1; return false; }
  if (accept) h.addHeader("Accept", accept);
  int code = h.GET();
  if (codeOut) *codeOut = code;
  if (code != 200) { Serial.printf("[http] %d %s\n", code, url); h.end(); return false; }
  bool ok = fn(*h.getStreamPtr(), h.getSize());
  h.end();
  return ok;
}

// Parse a JSON array element by element (keeps RAM flat for big feeds).
// key: e.g. "\"features\"" to skip to that array, or nullptr for a top-level array.
static bool streamArray(Stream& s, const char* key, JsonDocument& filter, const std::function<bool(JsonObject)>& fn) {
  if (key && !s.find((char*)key)) return false;
  if (!s.find((char*)"[")) return false;
  JsonDocument d;
  for (int i = 0;; i++) {
    DeserializationError e = deserializeJson(d, s, DeserializationOption::Filter(filter), DeserializationOption::NestingLimit(12));
    if (e) return i == 0 ? true : false;     // "[]" ends up here on the first element
    if (!fn(d.as<JsonObject>())) return true;
    if (!s.findUntil((char*)",", (char*)"]")) break;
  }
  return true;
}

static uint32_t fnv(const char* s) { uint32_t h = 2166136261u; while (*s) { h ^= (uint8_t)*s++; h *= 16777619u; } return h; }
static void copyRing(JsonVariant geom, GeoPt* out, uint8_t& n, int maxPts) {
  n = 0; if (geom.isNull()) return;
  const char* type = geom["type"] | "";
  JsonArray ring = !strcmp(type, "MultiPolygon") ? geom["coordinates"][0][0].as<JsonArray>() : geom["coordinates"][0].as<JsonArray>();
  int total = ring.size(); if (total < 3) return;
  int step = (total + maxPts - 1) / maxPts, i = 0;
  for (JsonVariant p : ring) { if (i++ % step) continue; if (n < maxPts) out[n++] = {p[1].as<float>(), p[0].as<float>()}; }
}

static Loc g_fetchLoc{};
static char g_ll[40];
static void setLL(const Loc& l) { snprintf(g_ll, sizeof(g_ll), "%.4f,%.4f", l.lat, l.lon); }

// ---------------------------------------------------------------- NWS
static uint8_t alertLevel(const char* ev, const char* sev) {
  if (strstr(ev, "Tornado Warning") || strstr(ev, "Tornado Emergency") || strstr(ev, "Extreme Wind Warning") ||
      strstr(ev, "Severe Thunderstorm Warning") || strstr(ev, "Tsunami Warning")) return 4;
  if (strstr(ev, "Warning") || strstr(ev, "Emergency")) return 3;
  if (strstr(ev, "Watch")) return 2;
  if (strstr(ev, "Advisory") || !strcmp(sev, "Moderate") || !strcmp(sev, "Severe")) return 1;
  return 0;
}
static bool jobAlerts() {
  char url[120]; snprintf(url, sizeof(url), "https://api.weather.gov/alerts/active?point=%s", g_ll);
  JsonDocument f;
  JsonObject p = f["properties"].to<JsonObject>();
  for (const char* k : {"id", "event", "severity", "headline", "description", "expires", "ends", "areaDesc"}) p[k] = true;
  p["parameters"]["eventMotionDescription"] = true;
  p["parameters"]["VTEC"] = true;
  f["geometry"] = true;
  Alerts* t = new Alerts(); t->n = 0;
  bool ok = httpGet(url, [&](Stream& s, int) {
    return streamArray(s, "\"features\"", f, [&](JsonObject o) {
      JsonObject pr = o["properties"];
      Alert a{}; const char* ev = pr["event"] | "Alert";
      // Identity = VTEC office.phenomena.significance.event-number, so routine updates (CON/EXT)
      // of the same warning don't re-trigger the takeover. Falls back to the CAP id.
      const char* vt = pr["parameters"]["VTEC"][0] | "";
      char key[32] = ""; { int dots = 0; const char* q = vt; while (*q && dots < 2) if (*q++ == '.') dots++;
        size_t k = 0; int d2 = 0; while (*q && k < sizeof(key) - 1) { if (*q == '.' && ++d2 == 4) break; key[k++] = *q++; } key[k] = 0; }
      a.hash = key[0] ? fnv(key) : fnv(pr["id"] | ev);
      strlcpy(a.event, ev, sizeof(a.event)); strlcpy(a.headline, pr["headline"] | "", sizeof(a.headline));
      strlcpy(a.desc, pr["description"] | "", sizeof(a.desc)); strlcpy(a.area, pr["areaDesc"] | "", sizeof(a.area));
      a.level = alertLevel(ev, pr["severity"] | "");
      a.expires = parseIso(pr["ends"] | (pr["expires"] | ""));
      // "...storm...242DEG...29KT..." : direction the storm comes FROM -> store heading TO
      const char* m = pr["parameters"]["eventMotionDescription"][0] | "";
      const char* d = strstr(m, "DEG"); const char* k = strstr(m, "KT");
      if (d && k) { const char* q = d; while (q > m && isdigit((unsigned char)q[-1])) q--; const char* r = k; while (r > m && isdigit((unsigned char)r[-1])) r--;
        a.motionDir = (atoi(q) + 180) % 360; a.motionKt = atoi(r); }
      copyRing(o["geometry"], a.poly, a.npts, MAX_POLY);
      // keep the most important alerts if more than MAX_ALERTS
      if (t->n < MAX_ALERTS) t->a[t->n++] = a;
      else { int lo = 0; for (int i = 1; i < t->n; i++) if (t->a[i].level < t->a[lo].level) lo = i; if (t->a[lo].level < a.level) t->a[lo] = a; }
      return true;
    });
  }, &g_jobCode[J_ALERTS], "application/geo+json");
  if (ok) {
    // sort by level, highest first
    for (int i = 0; i < t->n; i++) for (int j = i + 1; j < t->n; j++) if (t->a[j].level > t->a[i].level) { Alert x = t->a[i]; t->a[i] = t->a[j]; t->a[j] = x; }
    t->ok = true; t->updated = nowUtc();
    { DataLock l; AL = *t; } bump();
  }
  delete t; return ok;
}
static bool jobPoints() {
  char url[100]; snprintf(url, sizeof(url), "https://api.weather.gov/points/%s", g_ll);
  JsonDocument f; JsonObject p = f["properties"].to<JsonObject>();
  p["forecast"] = true; p["radarStation"] = true; p["gridId"] = true;
  p["relativeLocation"]["properties"]["city"] = true; p["relativeLocation"]["properties"]["state"] = true;
  JsonDocument d;
  bool ok = httpGet(url, [&](Stream& s, int) { return !deserializeJson(d, s, DeserializationOption::Filter(f)); }, &g_jobCode[J_POINTS], "application/geo+json");
  if (!ok) return false;
  JsonObject pr = d["properties"];
  DataLock l;
  strlcpy(FC.fcUrl, pr["forecast"] | "", sizeof(FC.fcUrl)); strlcpy(FC.radar, pr["radarStation"] | "", sizeof(FC.radar));
  strlcpy(FC.office, pr["gridId"] | "", sizeof(FC.office));
  snprintf(FC.place, sizeof(FC.place), "%s %s", (const char*)(pr["relativeLocation"]["properties"]["city"] | ""), (const char*)(pr["relativeLocation"]["properties"]["state"] | ""));
  FC.ptLat = g_fetchLoc.lat; FC.ptLon = g_fetchLoc.lon;
  g_kick[J_FORECAST] = true;
  return FC.fcUrl[0];
}
static bool jobForecast() {
  char url[110]; { DataLock l; strlcpy(url, FC.fcUrl, sizeof(url)); }
  if (!url[0]) return false;
  JsonDocument f; JsonObject p = f["properties"]["periods"][0].to<JsonObject>();
  for (const char* k : {"name", "temperature", "isDaytime", "windSpeed", "windDirection", "shortForecast", "detailedForecast"}) p[k] = true;
  p["probabilityOfPrecipitation"]["value"] = true;
  JsonDocument d;
  bool ok = httpGet(url, [&](Stream& s, int) { return !deserializeJson(d, s, DeserializationOption::Filter(f)); }, &g_jobCode[J_FORECAST], "application/geo+json");
  if (!ok) return false;
  JsonArray per = d["properties"]["periods"];
  DataLock l; FC.n = 0;
  for (JsonObject o : per) {
    if (FC.n >= 14) break;
    Period& P = FC.p[FC.n];
    strlcpy(P.name, o["name"] | "", sizeof(P.name)); P.temp = o["temperature"] | 0; P.day = o["isDaytime"] | true;
    P.pop = o["probabilityOfPrecipitation"]["value"] | 0;
    snprintf(P.wind, sizeof(P.wind), "%s %s", (const char*)(o["windDirection"] | ""), (const char*)(o["windSpeed"] | ""));
    strlcpy(P.text, o["shortForecast"] | "", sizeof(P.text));
    if (FC.n == 0) strlcpy(FC.detail, o["detailedForecast"] | "", sizeof(FC.detail));
    FC.n++;
  }
  FC.ok = FC.n > 0; FC.updated = nowUtc(); bump();
  return FC.ok;
}

// ---------------------------------------------------------------- IEM: nearby warnings + storm cells
static bool jobSbw() {
  JsonDocument f; JsonObject p = f["properties"].to<JsonObject>();
  for (const char* k : {"phenomena", "significance", "expire_utc", "is_emergency", "is_pds", "wfo", "eventid"}) p[k] = true;
  f["geometry"] = true;
  SbwSet* t = new SbwSet(); Loc L = g_fetchLoc;
  bool ok = httpGet("https://mesonet.agron.iastate.edu/geojson/sbw.geojson", [&](Stream& s, int) {
    return streamArray(s, "\"features\"", f, [&](JsonObject o) {
      const char* ph = o["properties"]["phenomena"] | "";
      const char* sg = o["properties"]["significance"] | "";
      if (sg[0] != 'W') return true;
      if (strcmp(ph, "TO") && strcmp(ph, "SV") && strcmp(ph, "FF") && strcmp(ph, "EW") && strcmp(ph, "SQ") && strcmp(ph, "MA")) return true;
      Sbw w{}; strlcpy(w.ph, ph, 3); w.sig = sg[0];
      { char k[24]; snprintf(k, sizeof(k), "%s.%s.%d", (const char*)(o["properties"]["wfo"] | ""), ph, (int)(o["properties"]["eventid"] | 0)); w.id = fnv(k); }
      w.emergency = o["properties"]["is_emergency"] | false; w.pds = o["properties"]["is_pds"] | false;
      w.expires = parseIso(o["properties"]["expire_utc"] | "");
      copyRing(o["geometry"], w.poly, w.npts, SBW_PTS);
      if (w.npts < 3) return true;
      w.distMi = distToPolyMi(w.poly, w.npts, L.lat, L.lon, &w.brg);
      if (w.distMi > 200) return true;
      if (t->n < MAX_SBW) t->w[t->n++] = w;
      else { int far = 0; for (int i = 1; i < t->n; i++) if (t->w[i].distMi > t->w[far].distMi) far = i; if (t->w[far].distMi > w.distMi) t->w[far] = w; }
      return true;
    });
  }, &g_jobCode[J_SBW]);
  if (ok) { t->ok = true; t->updated = nowUtc(); { DataLock l; SBW = *t; } bump(); }
  delete t; return ok;
}
static bool jobCells() {
  JsonDocument f; JsonObject p = f["properties"].to<JsonObject>();
  for (const char* k : {"storm_id", "tvs", "meso", "posh", "poh", "max_size", "max_dbz", "top", "drct", "sknt"}) p[k] = true;
  f["geometry"]["coordinates"] = true;
  Cells* t = new Cells(); Loc L = g_fetchLoc;
  bool ok = httpGet("https://mesonet.agron.iastate.edu/geojson/nexrad_attr.geojson", [&](Stream& s, int) {
    return streamArray(s, "\"features\"", f, [&](JsonObject o) {
      if (g_uiWantsNet) return false;
      float lon = o["geometry"]["coordinates"][0] | 0.f, lat = o["geometry"]["coordinates"][1] | 0.f;
      float d = distMi(L.lat, L.lon, lat, lon);
      if (d > CELL_RANGE_MI) return true;
      JsonObject pr = o["properties"]; Cell c{};
      strlcpy(c.id, pr["storm_id"] | "", sizeof(c.id)); c.lat = lat; c.lon = lon;
      c.drct = pr["drct"] | 0; c.sknt = pr["sknt"] | 0; c.dbz = pr["max_dbz"] | 0; c.top = pr["top"] | 0.f; c.maxSize = pr["max_size"] | 0.f;
      c.poh = pr["poh"] | 0; c.posh = pr["posh"] | 0;
      const char* tv = pr["tvs"] | "NONE"; const char* me = pr["meso"] | "NONE";
      c.tvs = strcmp(tv, "NONE") && tv[0]; c.meso = strcmp(me, "NONE") && me[0];
      c.distMi = d; c.brg = bearingDeg(L.lat, L.lon, lat, lon);
      if (t->n < MAX_CELLS) t->c[t->n++] = c;
      else { int far = 0; for (int i = 1; i < t->n; i++) if (t->c[i].distMi > t->c[far].distMi) far = i; if (t->c[far].distMi > d) t->c[far] = c; }
      return true;
    });
  }, &g_jobCode[J_CELLS]);
  if (ok && !g_uiWantsNet) { t->ok = true; t->updated = nowUtc(); { DataLock l; CELLS = *t; } bump(); }
  else ok = false;
  delete t; return ok;
}

// ---------------------------------------------------------------- Open-Meteo
static bool jobCurrent() {
  char url[400];
  snprintf(url, sizeof(url), "https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
    "&current=temperature_2m,apparent_temperature,relative_humidity_2m,dew_point_2m,wind_speed_10m,wind_gusts_10m,wind_direction_10m,pressure_msl,cape,weather_code"
    "&hourly=temperature_2m,precipitation_probability,cape&forecast_hours=24&temperature_unit=fahrenheit&wind_speed_unit=mph&timezone=UTC&timeformat=unixtime",
    g_fetchLoc.lat, g_fetchLoc.lon);
  JsonDocument d;
  bool ok = httpGet(url, [&](Stream& s, int) { return !deserializeJson(d, s); }, &g_jobCode[J_CURRENT]);
  if (!ok) return false;
  JsonObject c = d["current"], h = d["hourly"];
  DataLock l;
  CUR.t = c["temperature_2m"] | 0.f; CUR.feels = c["apparent_temperature"] | 0.f; CUR.rh = c["relative_humidity_2m"] | 0.f;
  CUR.dew = c["dew_point_2m"] | 0.f; CUR.wspd = c["wind_speed_10m"] | 0.f; CUR.gust = c["wind_gusts_10m"] | 0.f;
  CUR.wdir = c["wind_direction_10m"] | 0; CUR.pres = c["pressure_msl"] | 0.f; CUR.cape = c["cape"] | 0.f; CUR.wcode = c["weather_code"] | 0;
  CUR.h0 = h["time"][0] | 0; CUR.hn = 0;
  for (int i = 0; i < 24 && i < (int)h["time"].size(); i++) { CUR.hT[i] = h["temperature_2m"][i] | 0.f; CUR.hPop[i] = h["precipitation_probability"][i] | 0; CUR.hCape[i] = h["cape"][i] | 0.f; CUR.hn++; }
  CUR.ok = true; CUR.updated = nowUtc(); bump();
  return true;
}
// Pollen from Open-Meteo is CAMS Europe only; in the US it returns null, so AQI is the fallback.
static bool jobAir() {
  char url[300];
  snprintf(url, sizeof(url), "https://air-quality-api.open-meteo.com/v1/air-quality?latitude=%.4f&longitude=%.4f"
    "&current=us_aqi,pm2_5,ozone,grass_pollen,ragweed_pollen,birch_pollen,alder_pollen&timezone=UTC", g_fetchLoc.lat, g_fetchLoc.lon);
  JsonDocument d;
  bool ok = httpGet(url, [&](Stream& s, int) { return !deserializeJson(d, s); }, &g_jobCode[J_AIR]);
  if (!ok) return false;
  JsonObject c = d["current"]; DataLock l;
  AIR.aqi = c["us_aqi"] | -1; AIR.pm25 = c["pm2_5"] | 0.f; AIR.o3 = c["ozone"] | 0.f;
  const char* pk[4] = {"grass_pollen", "ragweed_pollen", "birch_pollen", "alder_pollen"}; AIR.pollenOk = false;
  for (int i = 0; i < 4; i++) { AIR.pollen[i] = c[pk[i]].isNull() ? -1 : c[pk[i]].as<float>(); if (AIR.pollen[i] >= 0) AIR.pollenOk = true; }
  AIR.ok = true; AIR.updated = nowUtc(); bump(); return true;
}

// ---------------------------------------------------------------- SWPC space weather
static bool getJson(const char* url, JsonDocument& d, int job, JsonDocument* filter = nullptr) {
  return httpGet(url, [&](Stream& s, int) {
    return filter ? !deserializeJson(d, s, DeserializationOption::Filter(*filter)) : !deserializeJson(d, s);
  }, &g_jobCode[job]);
}
static bool jobSpace() {
  bool any = false;
  { JsonDocument d; if (getJson("https://services.swpc.noaa.gov/products/noaa-scales.json", d, J_SPACE)) {
      DataLock l; SW.g = atoi(d["0"]["G"]["Scale"] | "0"); SW.r = atoi(d["0"]["R"]["Scale"] | "0"); SW.s = atoi(d["0"]["S"]["Scale"] | "0");
      SW.rMinorProb = atoi(d["1"]["R"]["MinorProb"] | "-1"); SW.rMajorProb = atoi(d["1"]["R"]["MajorProb"] | "-1");
      SW.sProb = atoi(d["1"]["S"]["Prob"] | "-1"); SW.gTomorrow = atoi(d["1"]["G"]["Scale"] | "0"); any = true; } }
  { JsonDocument d; if (getJson("https://services.swpc.noaa.gov/products/summary/solar-wind-speed.json", d, J_SPACE)) { DataLock l; SW.windKms = d[0]["proton_speed"] | -1.f; any = true; } }
  { JsonDocument d; if (getJson("https://services.swpc.noaa.gov/products/summary/solar-wind-mag-field.json", d, J_SPACE)) { DataLock l; SW.bt = d[0]["bt"] | -99.f; SW.bz = d[0]["bz_gsm"] | -99.f; any = true; } }
  { JsonDocument d; if (getJson("https://services.swpc.noaa.gov/json/goes/primary/xray-flares-latest.json", d, J_SPACE)) {
      DataLock l; strlcpy(SW.xray, d[0]["current_class"] | "--", sizeof(SW.xray)); strlcpy(SW.lastFlare, d[0]["max_class"] | "--", sizeof(SW.lastFlare));
      SW.lastFlareT = parseIso(d[0]["max_time"] | ""); any = true; } }
  { JsonDocument f; f[0]["time_tag"] = true; f[0]["kp"] = true; f[0]["observed"] = true;
    JsonDocument d; if (getJson("https://services.swpc.noaa.gov/products/noaa-planetary-k-index-forecast.json", d, J_SPACE, &f)) {
      JsonArray a = d.as<JsonArray>(); time_t now = nowUtc(); int start = -1, i = 0;
      for (JsonObject o : a) { if (parseIso(o["time_tag"] | "") >= now - 24 * 3600) { start = i; break; } i++; }
      DataLock l; SW.kpn = 0;
      if (start >= 0) for (int k = start; k < (int)a.size() && SW.kpn < 16; k++) {
        if (SW.kpn == 0) SW.kp0 = parseIso(a[k]["time_tag"] | "");
        SW.kp[SW.kpn] = a[k]["kp"] | 0.f; SW.kpObs[SW.kpn] = !strcmp(a[k]["observed"] | "", "observed"); SW.kpn++;
      }
      any = true; } }
  if (any) { DataLock l; SW.ok = true; SW.updated = nowUtc(); bump(); }
  return any;
}
static String xmlTag(const String& x, const char* tag) {
  String o = String("<") + tag + ">", c = String("</") + tag + ">";
  int a = x.indexOf(o); if (a < 0) return ""; a += o.length(); int b = x.indexOf(c, a); if (b < 0) return "";
  String v = x.substring(a, b); v.trim(); return v;
}
static bool jobHamqsl() {
  String x;
  bool ok = httpGet("https://www.hamqsl.com/solarxml.php", [&](Stream& s, int len) {
    s.setTimeout(1500); x.reserve(2200); char buf[256];
    while (len < 0 || (int)x.length() < len) { size_t r = s.readBytes(buf, sizeof(buf)); if (!r) break; x.concat(buf, r); if (x.length() > 4000) break; }
    return x.indexOf("</solar>") > 0; }, &g_jobCode[J_HAMQSL]);
  if (!ok) return false;
  DataLock l;
  SW.sfi = xmlTag(x, "solarflux").toInt(); SW.ssn = xmlTag(x, "sunspots").toInt(); SW.aIdx = xmlTag(x, "aindex").toInt();
  SW.kIdx = xmlTag(x, "kindex").toInt(); SW.auroraLat = xmlTag(x, "latdegree").toFloat();
  strlcpy(SW.geomag, xmlTag(x, "geomagfield").c_str(), sizeof(SW.geomag)); strlcpy(SW.noise, xmlTag(x, "signalnoise").c_str(), sizeof(SW.noise));
  strlcpy(SW.muf, xmlTag(x, "muf").c_str(), sizeof(SW.muf));
  const char* names[4] = {"80m-40m", "30m-20m", "17m-15m", "12m-10m"};
  for (int t = 0; t < 2; t++) for (int b = 0; b < 4; b++) {
    String key = String("<band name=\"") + names[b] + "\" time=\"" + (t ? "night" : "day") + "\">";
    int a = x.indexOf(key); String v = "--"; if (a >= 0) { a += key.length(); v = x.substring(a, x.indexOf('<', a)); }
    strlcpy(SW.band[t * 4 + b], v.c_str(), 5);
  }
  auto phen = [&](const char* name, const char* loc) { String k = String("name=\"") + name + "\" location=\"" + loc + "\">"; int a = x.indexOf(k); if (a < 0) return String("--"); a += k.length(); return x.substring(a, x.indexOf('<', a)); };
  strlcpy(SW.vhfAurora, phen("vhf-aurora", "northern_hemi").c_str(), sizeof(SW.vhfAurora));
  strlcpy(SW.esNA, phen("E-Skip", "north_america").c_str(), sizeof(SW.esNA));
  SW.hamOk = true; bump(); return true;
}

// ---------------------------------------------------------------- NASA DONKI (CMEs)
static bool jobDonki() {
  if (!timeValid()) return false;
  char start[12]; time_t t0 = nowUtc() - 7 * 86400; struct tm g; gmtime_r(&t0, &g); strftime(start, sizeof(start), "%Y-%m-%d", &g);
  CmeSet* t = new CmeSet();
  auto findOrAdd = [&](const char* id) -> Cme* {
    for (int i = 0; i < t->n; i++) if (!strcmp(t->c[i].id, id)) return &t->c[i];
    if (t->n < MAX_CME) { Cme* c = &t->c[t->n++]; memset(c, 0, sizeof(Cme)); strlcpy(c->id, id, sizeof(c->id)); return c; }
    // full: replace the oldest
    int o = 0; for (int i = 1; i < t->n; i++) if (t->c[i].t21 < t->c[o].t21) o = i;
    memset(&t->c[o], 0, sizeof(Cme)); strlcpy(t->c[o].id, id, sizeof(t->c[o].id)); return &t->c[o];
  };
  char url[200];
  // 1) CME analyses (speed/direction of every CME)
  snprintf(url, sizeof(url), "https://api.nasa.gov/DONKI/CMEAnalysis?startDate=%s&mostAccurateOnly=true&api_key=%s", start, NASA_API_KEY);
  JsonDocument fa; for (const char* k : {"time21_5", "latitude", "longitude", "halfAngle", "speed", "associatedCMEID"}) fa[k] = true;
  bool ok1 = httpGet(url, [&](Stream& s, int) {
    return streamArray(s, nullptr, fa, [&](JsonObject o) {
      if ((o["speed"] | 0.f) < 250) return true;
      Cme* c = findOrAdd(o["associatedCMEID"] | "?");
      c->t21 = parseIso(o["time21_5"] | ""); c->lat = o["latitude"] | 0.f; c->lon = o["longitude"] | 0.f;
      c->half = o["halfAngle"] | 20.f; c->speed = o["speed"] | 0.f; return true;
    });
  }, &g_jobCode[J_DONKI]);
  // 2) WSA-Enlil runs: predicted Earth arrival
  snprintf(url, sizeof(url), "https://api.nasa.gov/DONKI/WSAEnlilSimulations?startDate=%s&api_key=%s", start, NASA_API_KEY);
  JsonDocument fe; fe["estimatedShockArrivalTime"] = true; fe["isEarthGB"] = true; fe["kp_90"] = true; fe["kp_135"] = true; fe["kp_180"] = true;
  for (const char* k : {"CMEID", "time21_5", "latitude", "longitude", "halfAngle", "speed", "cmeStartTime"}) fe["cmeInputs"][0][k] = true;
  bool ok2 = httpGet(url, [&](Stream& s, int) {
    return streamArray(s, nullptr, fe, [&](JsonObject o) {
      JsonObject in = o["cmeInputs"][0]; if (in.isNull()) return true;
      Cme* c = findOrAdd(in["CMEID"] | "?");
      c->start = parseIso(in["cmeStartTime"] | ""); c->t21 = parseIso(in["time21_5"] | "");
      c->lat = in["latitude"] | c->lat; c->lon = in["longitude"] | c->lon; c->half = in["halfAngle"] | c->half; c->speed = in["speed"] | c->speed;
      const char* arr = o["estimatedShockArrivalTime"] | "";
      c->earth = *arr ? parseIso(arr) : 0; c->glancing = o["isEarthGB"] | false;
      c->kp = max(o["kp_90"] | 0.f, max(o["kp_135"] | 0.f, o["kp_180"] | 0.f));
      return true;
    });
  }, nullptr);
  if (ok1 || ok2) { t->ok = true; t->updated = nowUtc(); if (!ok2) strcpy(t->err, "ENLIL N/A"); { DataLock l; CME = *t; } bump(); }
  else { DataLock l; snprintf(CME.err, sizeof(CME.err), "DONKI %d", g_jobCode[J_DONKI]); }
  delete t; return ok1 || ok2;
}

// ---------------------------------------------------------------- USGS earthquakes
static bool jobQuakes() {
  if (!timeValid()) return false;
  bool conus = S.quakeConus;
  char start[12]; time_t t0 = nowUtc() - (conus ? 3 : 14) * 86400; struct tm g; gmtime_r(&t0, &g); strftime(start, sizeof(start), "%Y-%m-%d", &g);
  char url[260];
  if (conus) snprintf(url, sizeof(url), "https://earthquake.usgs.gov/fdsnws/event/1/query?format=geojson&minlatitude=24&maxlatitude=50&minlongitude=-125&maxlongitude=-66&minmagnitude=2.5&starttime=%s&orderby=time&limit=%d", start, MAX_QUAKES);
  else snprintf(url, sizeof(url), "https://earthquake.usgs.gov/fdsnws/event/1/query?format=geojson&latitude=%.3f&longitude=%.3f&maxradiuskm=322&minmagnitude=2&starttime=%s&orderby=time&limit=%d", g_fetchLoc.lat, g_fetchLoc.lon, start, MAX_QUAKES);
  JsonDocument f; f["properties"]["mag"] = true; f["properties"]["place"] = true; f["properties"]["time"] = true; f["geometry"]["coordinates"] = true;
  Quakes* t = new Quakes(); t->conus = conus;
  bool ok = httpGet(url, [&](Stream& s, int) {
    return streamArray(s, "\"features\"", f, [&](JsonObject o) {
      if (t->n >= MAX_QUAKES) return false;
      Quake& q = t->q[t->n++];
      q.mag = o["properties"]["mag"] | 0.f; q.t = (time_t)((o["properties"]["time"] | 0.0) / 1000.0);
      strlcpy(q.place, o["properties"]["place"] | "", sizeof(q.place));
      q.lon = o["geometry"]["coordinates"][0] | 0.f; q.lat = o["geometry"]["coordinates"][1] | 0.f; q.depth = o["geometry"]["coordinates"][2] | 0.f;
      return true;
    });
  }, &g_jobCode[J_QUAKES]);
  if (ok) { t->ok = true; t->updated = nowUtc(); { DataLock l; QK = *t; } bump(); }
  delete t; return ok;
}

// ---------------------------------------------------------------- Celestrak TLEs
// Starlink group (~1.7 MB) is streamed line by line; we keep only the newest
// satellites (highest catalog numbers = the latest launches, i.e. the "trains").
static void satsFromCandidates(Sat* cand, int nc, Sat& iss, bool issOk, Sats& out) {
  // sort candidates by catalog number desc
  for (int i = 0; i < nc; i++) for (int j = i + 1; j < nc; j++) if (atol(cand[j].l1 + 2) > atol(cand[i].l1 + 2)) { Sat x = cand[i]; cand[i] = cand[j]; cand[j] = x; }
  out.n = 0;
  if (issOk) { iss.group = 'I'; out.s[out.n++] = iss; }
  char launches[3][6]; int nl = 0;
  for (int i = 0; i < nc && out.n < MAX_SATS; i++) {
    char lid[6]; memcpy(lid, cand[i].l1 + 9, 5); lid[5] = 0;      // intl designator "26159" = year + launch number
    int k = 0; for (; k < nl; k++) if (!strcmp(launches[k], lid)) break;
    if (k == nl) { if (nl == 3) continue; strcpy(launches[nl++], lid); snprintf(out.trainName[k], 12, "20%.2s-%.3s", lid, lid + 2); }
    int inGroup = 0; for (int s = 0; s < out.n; s++) if (out.s[s].group == 'A' + k) inGroup++;
    if (inGroup >= 3) continue;
    cand[i].group = 'A' + k; out.s[out.n++] = cand[i];
  }
}
static bool readTleStream(Stream& s, const std::function<bool(const char*, const char*, const char*)>& fn) {
  char n[26], a[72], b[72];
  s.setTimeout(3000);
  for (;;) {
    if (g_uiWantsNet) return false;
    int r = s.readBytesUntil('\n', n, sizeof(n) - 1); if (r <= 0) break; n[r] = 0;
    r = s.readBytesUntil('\n', a, sizeof(a) - 1); if (r <= 0) break; a[r] = 0;
    r = s.readBytesUntil('\n', b, sizeof(b) - 1); if (r <= 0) break; b[r] = 0;
    for (char* p : {n, a, b}) { size_t L = strlen(p); while (L && (p[L - 1] == '\r' || p[L - 1] == ' ')) p[--L] = 0; }
    if (a[0] != '1' || b[0] != '2') continue;
    if (!fn(n, a, b)) break;
  }
  return true;
}
static bool jobTle() {
  const int K = 20;
  Sat* cand = new Sat[K]; int nc = 0; Sat iss{}; bool issOk = false;
  // try the SD cache first (written below)
  bool fromCache = false;
  if (g_sdOk && sdFileAge("/cyd/cache/tle.txt") >= 0 && sdFileAge("/cyd/cache/tle.txt") < IV_TLE) {
    File f = SD.open("/cyd/cache/tle.txt");
    if (f) { readTleStream(f, [&](const char* n, const char* a, const char* b) {
        if (atol(a + 2) == 25544) { strlcpy(iss.name, "ISS", 25); strlcpy(iss.l1, a, 70); strlcpy(iss.l2, b, 70); issOk = true; }
        else if (nc < K) { strlcpy(cand[nc].name, n, 25); strlcpy(cand[nc].l1, a, 70); strlcpy(cand[nc].l2, b, 70); nc++; }
        return true; }); f.close(); fromCache = nc > 0; }
  }
  bool ok = fromCache;
  if (!fromCache) {
    httpGet("https://celestrak.org/NORAD/elements/gp.php?CATNR=25544&FORMAT=tle", [&](Stream& s, int) {
      return readTleStream(s, [&](const char* n, const char* a, const char* b) { strlcpy(iss.name, "ISS", 25); strlcpy(iss.l1, a, 70); strlcpy(iss.l2, b, 70); issOk = true; return false; });
    }, &g_jobCode[J_TLE]);
    ok = httpGet("https://celestrak.org/NORAD/elements/gp.php?GROUP=starlink&FORMAT=tle", [&](Stream& s, int) {
      return readTleStream(s, [&](const char* n, const char* a, const char* b) {
        long cat = atol(a + 2);
        if (nc < K) { strlcpy(cand[nc].name, n, 25); strlcpy(cand[nc].l1, a, 70); strlcpy(cand[nc].l2, b, 70); nc++; return true; }
        int lo = 0; for (int i = 1; i < K; i++) if (atol(cand[i].l1 + 2) < atol(cand[lo].l1 + 2)) lo = i;
        if (cat > atol(cand[lo].l1 + 2)) { strlcpy(cand[lo].name, n, 25); strlcpy(cand[lo].l1, a, 70); strlcpy(cand[lo].l2, b, 70); }
        return true;
      });
    }, &g_jobCode[J_TLE]) && !g_uiWantsNet && nc > 0;
    if (ok && g_sdOk) sdWriteFile("/cyd/cache/tle.txt", [&](Stream& f, int) {
      if (issOk) f.printf("ISS\n%s\n%s\n", iss.l1, iss.l2);
      for (int i = 0; i < nc; i++) f.printf("%s\n%s\n%s\n", cand[i].name, cand[i].l1, cand[i].l2);
      return true; });
  }
  if (ok) {
    Sats* t = new Sats(); satsFromCandidates(cand, nc, iss, issOk, *t);
    t->ok = true; t->updated = nowUtc();
    { DataLock l; memcpy(SATS.s, t->s, sizeof(t->s)); SATS.n = t->n; memcpy(SATS.trainName, t->trainName, sizeof(t->trainName)); SATS.ok = true; SATS.updated = t->updated; SATS.passT = 0; }
    delete t; g_kick[J_PASSES] = true; bump();
  }
  delete[] cand; return ok;
}

// Positions + ground tracks (every minute while the SKY page is open) and pass predictions (every 30 min).
static bool jobPasses() {
  if (!timeValid()) return false;
  Sats* t = new Sats(); { DataLock l; *t = SATS; }
  if (!t->ok || !t->n) { delete t; return false; }
  Loc L = g_fetchLoc; time_t now = nowUtc();
  Sgp4 sat; sat.site(L.lat, L.lon, G.fix ? G.altM : 300);
  // one representative per group
  int reps[4]; int nr = 0; char seen[8] = "";
  for (int i = 0; i < t->n && nr < 4; i++) if (!strchr(seen, t->s[i].group)) { size_t q = strlen(seen); seen[q] = t->s[i].group; seen[q + 1] = 0; reps[nr++] = i; }
  t->npos = 0;
  for (int r = 0; r < nr; r++) {
    Sat& s = t->s[reps[r]]; char l1[130], l2[130]; strlcpy(l1, s.l1, 130); strlcpy(l2, s.l2, 130);
    if (!sat.init(s.name, l1, l2)) continue;
    SatState& st = t->pos[t->npos++]; st.group = s.group;
    sat.findsat((unsigned long)now); st.lat = sat.satLat; st.lon = sat.satLon;
    float period = 86400.f / max(1.0, sat.revpday);           // seconds per orbit
    for (int k = 0; k < TRACK_N; k++) { sat.findsat((unsigned long)(now + (k - TRACK_N / 3) * period / (TRACK_N * 0.66f))); st.trk[k] = {(float)sat.satLat, (float)sat.satLon}; }
  }
  bool doPasses = !t->passT || now - t->passT > IV_PASSES;
  if (doPasses) {
    t->npass = 0;
    for (int r = 0; r < nr; r++) {
      Sat& s = t->s[reps[r]]; char l1[130], l2[130]; strlcpy(l1, s.l1, 130); strlcpy(l2, s.l2, 130);
      if (!sat.init(s.name, l1, l2)) continue;
      sat.initpredpoint((unsigned long)now, 10.0);
      for (int k = 0; k < (s.group == 'I' ? 3 : 2); k++) {
        passinfo pinfo; if (!sat.nextpass(&pinfo, 20)) break;
        if (t->npass >= MAX_PASSES) break;
        Pass& p = t->pass[t->npass++];
        if (s.group == 'I') strcpy(p.name, "ISS"); else snprintf(p.name, sizeof(p.name), "SL %s", t->trainName[s.group - 'A']);
        p.group = s.group; p.start = (time_t)((pinfo.jdstart - 2440587.5) * 86400.0); p.peak = (time_t)((pinfo.jdmax - 2440587.5) * 86400.0);
        p.maxEl = pinfo.maxelevation; p.azStart = pinfo.azstart; p.visible = pinfo.vismax == lighted;
        if (p.start - now > 24 * 3600) { t->npass--; break; }
      }
    }
    for (int i = 0; i < t->npass; i++) for (int j = i + 1; j < t->npass; j++) if (t->pass[j].start < t->pass[i].start) { Pass x = t->pass[i]; t->pass[i] = t->pass[j]; t->pass[j] = x; }
    t->passT = now;
  }
  t->posT = now;
  { DataLock l; SATS.npos = t->npos; memcpy(SATS.pos, t->pos, sizeof(t->pos)); SATS.posT = now;
    if (doPasses) { SATS.npass = t->npass; memcpy(SATS.pass, t->pass, sizeof(t->pass)); SATS.passT = t->passT; } }
  delete t; bump(); return true;
}

// ---------------------------------------------------------------- Launch Library 2
static bool jobLaunch() {
  JsonDocument f; f["results"][0]["name"] = true; f["results"][0]["net"] = true; f["results"][0]["status"]["abbrev"] = true;
  JsonDocument d;
  bool ok = getJson("https://ll.thespacedevs.com/2.3.0/launches/upcoming/?limit=5&lsp__name=SpaceX&mode=list&hide_recent_previous=true", d, J_LAUNCH, &f);
  if (ok) {
    DataLock l; LL.n = 0;
    for (JsonObject o : d["results"].as<JsonArray>()) { if (LL.n >= MAX_LAUNCH) break; Launch& x = LL.l[LL.n++];
      strlcpy(x.name, o["name"] | "", sizeof(x.name)); x.net = parseIso(o["net"] | ""); strlcpy(x.status, o["status"]["abbrev"] | "", sizeof(x.status)); }
    LL.ok = true; LL.updated = nowUtc();
  }
  JsonDocument d2;
  if (getJson("https://ll.thespacedevs.com/2.3.0/launches/upcoming/?limit=1&search=Starship&mode=list&hide_recent_previous=true", d2, J_LAUNCH, &f)) {
    JsonObject o = d2["results"][0];
    DataLock l; if (!o.isNull()) { strlcpy(LL.ship.name, o["name"] | "", sizeof(LL.ship.name)); LL.ship.net = parseIso(o["net"] | ""); strlcpy(LL.ship.status, o["status"]["abbrev"] | "", sizeof(LL.ship.status)); LL.shipOk = true; }
  }
  bump(); return ok;
}

// ---------------------------------------------------------------- Grok Bot ask + ntfy reply
bool grokAsk(const char* text) {
  if (!strncmp(GROKBOT_SENDER_KEY, "PASTE_", 6)) { DataLock l; GROK.state = 4; strlcpy(GROK.reply, "Add GROKBOT_SENDER_KEY to include/secrets.h and re-flash.", sizeof(GROK.reply)); bump(); return false; }
  { DataLock l; strlcpy(g_grokPending, text, sizeof(g_grokPending)); GROK.state = 1; GROK.reply[0] = 0; strlcpy(GROK.asked, text, sizeof(GROK.asked)); }
  g_grokHasPending = true; bump(); return true;
}
static void grokSend() {
  char text[600]; { DataLock l; strlcpy(text, g_grokPending, sizeof(text)); } g_grokHasPending = false;
  WiFiClientSecure c; c.setCACertBundle(rootca_crt_bundle); c.setTimeout(20);
  HTTPClient h; h.setUserAgent(USER_AGENT);
  int code = -1;
  if (h.begin(c, GROK_WEBHOOK)) {
    h.addHeader("Content-Type", "application/json");
    h.addHeader("Authorization", String("Bearer ") + GROKBOT_SENDER_KEY);
    JsonDocument d; d["bot"] = GROK_BOT_ID; d["text"] = text; d["device"] = DEVICE_NAME;
    String body; serializeJson(d, body);
    code = h.POST(body); h.end();
  }
  DataLock l;
  if (code >= 200 && code < 300) { GROK.state = 2; GROK.at = nowUtc(); g_grokSince = nowUtc() - 5; }
  else { GROK.state = 4; snprintf(GROK.reply, sizeof(GROK.reply), "Webhook error %d. Check the sender key and WiFi.", code); }
  bump();
}
static bool jobNtfy() {
  if (!strncmp(NTFY_TOPIC, "PASTE_", 6)) return false;
  char url[160]; snprintf(url, sizeof(url), "%s/%s/json?poll=1&since=%ld", NTFY_SERVER, NTFY_TOPIC, (long)g_grokSince);
  JsonDocument f; f["id"] = true; f["time"] = true; f["event"] = true; f["title"] = true; f["message"] = true;
  return httpGet(url, [&](Stream& s, int) {
    s.setTimeout(1500);   // ntfy closes the poll response; don't sit in the 15 s read timeout
    for (;;) {
      JsonDocument d; DeserializationError e = deserializeJson(d, s, DeserializationOption::Filter(f));
      if (e) break;
      if (strcmp(d["event"] | "", "message")) continue;
      long t = d["time"] | 0L; if (t >= g_grokSince) g_grokSince = t + 1;
      if (strcmp(d["title"] | "", GROK_BOT_ID)) continue;
      DataLock l; strlcpy(GROK.reply, d["message"] | "", sizeof(GROK.reply)); GROK.state = 3; GROK.at = nowUtc(); bump();
    }
    return true;
  }, &g_jobCode[J_NTFY]);
}

// ---------------------------------------------------------------- scheduler
static int interval(int j) {
  bool storm = false; { DataLock l; for (int i = 0; i < AL.n; i++) if (AL.a[i].level >= 2) storm = true; for (int i = 0; i < SBW.n; i++) if (SBW.w[i].distMi < 100) storm = true; }
  switch (j) {
    case J_ALERTS: return IV_ALERTS;
    case J_SBW: return IV_SBW;
    case J_CELLS: return (storm || g_pageVisible == PAGE_RADAR || g_pageVisible == PAGE_VECTOR) ? IV_CELLS : IV_CELLS_IDLE;
    case J_POINTS: { DataLock l; return (FC.fcUrl[0] && distMi(g_fetchLoc.lat, g_fetchLoc.lon, FC.ptLat, FC.ptLon) < 5) ? 1 << 30 : 0; }
    case J_FORECAST: return IV_FORECAST;
    case J_CURRENT: return IV_CURRENT;
    case J_AIR: return IV_AIR;
    case J_SPACE: return IV_SPACE;
    case J_HAMQSL: return IV_HAMQSL;
    case J_DONKI: return IV_DONKI;
    case J_QUAKES: return IV_QUAKES;
    case J_TLE: return IV_TLE;
    case J_PASSES: return g_pageVisible == PAGE_SKY ? 60 : IV_PASSES;
    case J_LAUNCH: return IV_LAUNCH;
    case J_NTFY: { DataLock l; return GROK.state == 2 ? IV_NTFY_FAST : 1 << 30; }
  }
  return 3600;
}
static bool runJob(int j) {
  switch (j) {
    case J_ALERTS: return jobAlerts();   case J_SBW: return jobSbw();         case J_CELLS: return jobCells();
    case J_POINTS: return jobPoints();   case J_FORECAST: return jobForecast(); case J_CURRENT: return jobCurrent();
    case J_AIR: return jobAir();         case J_SPACE: return jobSpace();     case J_HAMQSL: return jobHamqsl();
    case J_DONKI: return jobDonki();     case J_QUAKES: return jobQuakes();   case J_TLE: return jobTle();
    case J_PASSES: return jobPasses();   case J_LAUNCH: return jobLaunch();   case J_NTFY: return jobNtfy();
  }
  return false;
}
static time_t g_jobDue[J_COUNT];
static void netTask(void*) {
  uint32_t lastTry = 0;
  for (;;) {
    if (!wifiUp()) {
      if (g_connectNow || millis() - lastTry > 30000 || !lastTry) { g_connectNow = false; wifiTryConnect(); lastTry = millis(); }
      vTaskDelay(pdMS_TO_TICKS(300)); continue;
    }
    if (g_connectNow) { g_connectNow = false; }
    // location moved? refresh location-based jobs
    Loc L = currentLoc();
    if (!g_fetchLoc.valid || distMi(L.lat, L.lon, g_fetchLoc.lat, g_fetchLoc.lon) > 5) {
      g_fetchLoc = L; setLL(L);
      for (int j : {J_ALERTS, J_SBW, J_CELLS, J_POINTS, J_CURRENT, J_AIR, J_QUAKES, J_PASSES}) g_kick[j] = true;
    }
    if (g_grokHasPending) { if (netLock(2000)) { grokSend(); netUnlock(); } continue; }
    time_t now = timeValid() ? nowUtc() : millis() / 1000;
    int pick = -1;
    for (int j = 0; j < J_COUNT && pick < 0; j++) {
      if (g_kick[j]) { pick = j; break; }
      int iv = interval(j); if (iv >= (1 << 30)) continue;
      if (!g_jobLast[j] || now >= g_jobDue[j]) pick = j;
    }
    if (pick < 0 || g_uiWantsNet) { vTaskDelay(pdMS_TO_TICKS(250)); continue; }
    if (!netLock(100)) { vTaskDelay(pdMS_TO_TICKS(100)); continue; }
    g_kick[pick] = false;
    uint32_t t0 = millis();
    bool ok = runJob(pick);
    netUnlock();
    now = timeValid() ? nowUtc() : millis() / 1000;
    g_jobLast[pick] = now;
    int iv = interval(pick);
    int retry = (pick == J_DONKI || pick == J_TLE || pick == J_LAUNCH) ? 900 : 120;
    g_jobDue[pick] = now + (ok ? iv : constrain(iv, 30, retry));
    Serial.printf("[job] %-8s %s %lums heap=%u max=%u\n", JOB_NAMES[pick], ok ? "ok" : "FAIL", millis() - t0, ESP.getFreeHeap(), ESP.getMaxAllocHeap());
    vTaskDelay(pdMS_TO_TICKS(30));
  }
}

void dataInit() { if (!g_dataMutex) { g_dataMutex = xSemaphoreCreateMutex(); g_netMutex = xSemaphoreCreateMutex(); } }
void netBegin() {
  dataInit();
  WiFi.mode(WIFI_STA); WiFi.setHostname("cyd-weather"); WiFi.setAutoReconnect(true);
  configTzTime(TZ_POSIX, "pool.ntp.org", "time.nist.gov");
  xTaskCreatePinnedToCore(netTask, "net", 16384, nullptr, 1, nullptr, 0);
}
