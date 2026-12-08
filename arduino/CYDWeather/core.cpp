// Settings, waypoints/track, GPS, location, SD storage and small helpers.
#include "app.h"
#include <Preferences.h>
#include <SD.h>
#include <SPI.h>
#include <TinyGPSPlus.h>
#include <sys/time.h>
#include <new>
#include <exception>
#include <cxxabi.h>
#include <esp_heap_caps.h>
#include "esp32/rom/ets_sys.h"
#include <esp_timer.h>

Settings S;
bool g_homeSet = false; GeoPt g_home{0, 0};
Waypoint g_wp[MAX_WAYPOINTS]; int g_wpCount = 0, g_wpSel = -1;
GeoPt g_track[TRACK_POINTS]; int g_trackHead = 0, g_trackCount = 0;
GpsState G;
bool g_sdOk = false;
static SPIClass sdSpi(VSPI);

// ---------------------------------------------------------------- settings (NVS)
bool prefsOpen(Preferences& p, const char* ns) {
  // Read-write: a read-only begin() logs nvs_open failed: NOT_FOUND when the
  // namespace has never been created (first boot, no saved Wi-Fi yet).
  return p.begin(ns, false);
}
void settingsLoad() {
  Preferences p; if (!prefsOpen(p, "cfg")) return;
  if (p.isKey("s") && p.getBytesLength("s") == sizeof(Settings)) p.getBytes("s", &S, sizeof(Settings));
  p.end();
}
void settingsSave() { Preferences p; if (!prefsOpen(p, "cfg")) return; p.putBytes("s", &S, sizeof(Settings)); p.end(); }

// ---------------------------------------------------------------- home + waypoints
// Stored in NVS always (works without a card) and mirrored to /cyd/waypoints.csv on SD
// so you can read/edit them on a PC. If the CSV exists at boot it wins.
static void pointsToSd() {
  if (!g_sdOk) return;
  File f = SD.open("/cyd/waypoints.csv", FILE_WRITE);
  if (!f) return;
  f.println("name,lat,lon");
  if (g_homeSet) f.printf("HOME,%.6f,%.6f\n", g_home.lat, g_home.lon);
  for (int i = 0; i < g_wpCount; i++) f.printf("%s,%.6f,%.6f\n", g_wp[i].name, g_wp[i].lat, g_wp[i].lon);
  f.close();
}
void pointsSave() {
  Preferences p; if (!prefsOpen(p, "pts")) return;
  p.putBool("hs", g_homeSet); p.putBytes("home", &g_home, sizeof(g_home));
  p.putInt("n", g_wpCount); p.putBytes("wp", g_wp, sizeof(Waypoint) * g_wpCount); p.putInt("sel", g_wpSel);
  p.end();
  pointsToSd();
}
void pointsLoad() {
  Preferences p; if (!prefsOpen(p, "pts")) return;
  g_homeSet = p.getBool("hs", false); p.getBytes("home", &g_home, sizeof(g_home));
  g_wpCount = constrain(p.getInt("n", 0), 0, MAX_WAYPOINTS);
  if (g_wpCount) p.getBytes("wp", g_wp, sizeof(Waypoint) * g_wpCount);
  g_wpSel = p.getInt("sel", -1); p.end();
  if (g_sdOk && SD.exists("/cyd/waypoints.csv")) {
    File f = SD.open("/cyd/waypoints.csv");
    if (f) {
      int n = 0; bool home = false; GeoPt h{};
      f.readStringUntil('\n');
      while (f.available() && n < MAX_WAYPOINTS) {
        String l = f.readStringUntil('\n'); l.trim(); if (!l.length()) continue;
        int a = l.indexOf(','), b = l.indexOf(',', a + 1); if (a < 1 || b < 0) continue;
        String nm = l.substring(0, a); float la = l.substring(a + 1, b).toFloat(), lo = l.substring(b + 1).toFloat();
        if (nm.equalsIgnoreCase("HOME")) { home = true; h = {la, lo}; continue; }
        strlcpy(g_wp[n].name, nm.c_str(), sizeof(g_wp[n].name)); g_wp[n].lat = la; g_wp[n].lon = lo; n++;
      }
      f.close();
      if (n || home) { g_wpCount = n; if (home) { g_homeSet = true; g_home = h; } }   // an empty template CSV doesn't wipe NVS
    }
  }
  if (g_wpSel >= g_wpCount) g_wpSel = g_wpCount - 1;
}
bool setHomeHere(const GeoPt& p) { g_home = p; g_homeSet = true; pointsSave(); return true; }
bool addWaypoint(const GeoPt& p) {
  if (g_wpCount >= MAX_WAYPOINTS) return false;
  // name WP01, WP02 ... (first unused number)
  for (int k = 1; k < 100; k++) {
    char nm[12]; snprintf(nm, sizeof(nm), "WP%02d", k); bool used = false;
    for (int i = 0; i < g_wpCount; i++) if (!strcmp(g_wp[i].name, nm)) used = true;
    if (!used) { strlcpy(g_wp[g_wpCount].name, nm, 12); break; }
  }
  g_wp[g_wpCount].lat = p.lat; g_wp[g_wpCount].lon = p.lon; g_wpSel = g_wpCount++; pointsSave(); return true;
}
void deleteWaypoint(int i) {
  if (i < 0 || i >= g_wpCount) return;
  for (int k = i; k < g_wpCount - 1; k++) g_wp[k] = g_wp[k + 1];
  g_wpCount--; if (g_wpSel >= g_wpCount) g_wpSel = g_wpCount - 1; pointsSave();
}
void clearWaypoints() { g_wpCount = 0; g_wpSel = -1; pointsSave(); }
void clearTrack() { g_trackCount = 0; g_trackHead = 0; }
void trackAdd(const GeoPt& p) {
  if (g_trackCount) {
    const GeoPt& l = g_track[(g_trackHead + TRACK_POINTS - 1) % TRACK_POINTS];
    if (distMi(l.lat, l.lon, p.lat, p.lon) * 1609.34f < TRACK_MIN_M) return;
  }
  g_track[g_trackHead] = p; g_trackHead = (g_trackHead + 1) % TRACK_POINTS;
  if (g_trackCount < TRACK_POINTS) g_trackCount++;
  if (g_sdOk && timeValid()) {   // breadcrumb log per day on the card
    char path[40]; fmtLocalTime(nowUtc(), path, sizeof(path), "/cyd/track/%Y%m%d.csv");
    File f = SD.open(path, FILE_APPEND);
    if (f) { f.printf("%ld,%.6f,%.6f,%.0f\n", (long)nowUtc(), p.lat, p.lon, G.altM); f.close(); }
  }
}

// ---------------------------------------------------------------- GPS
static TinyGPSPlus gps;
static TinyGPSCustom gsvInView(gps, "GPGSV", 3);
// Same as Aaron's original sketch: listen for GPS TX on both IO35 and IO22
// (receive only), so whichever pin the module is wired to works.
static HardwareSerial GpsSerialA(1);
static HardwareSerial GpsSerialB(2);
void gpsBegin() {
  GpsSerialA.begin(GPS_BAUD, SERIAL_8N1, PIN_GPS_RX, -1);
  if (PIN_GPS_RX2 >= 0) GpsSerialB.begin(GPS_BAUD, SERIAL_8N1, PIN_GPS_RX2, -1);
}
void gpsLoop() {
  while (GpsSerialA.available()) gps.encode(GpsSerialA.read());
  while (GpsSerialB.available()) gps.encode(GpsSerialB.read());
  static uint32_t last = 0;
  if (millis() - last < 250) return;
  last = millis();
  G.chars = gps.charsProcessed();
  G.fixAgeMs = gps.location.isValid() ? gps.location.age() : 0xFFFFFFFF;
  G.fix = gps.location.isValid() && G.fixAgeMs < 5000;
  if (G.fix) { G.lat = gps.location.lat(); G.lon = gps.location.lng(); }
  if (gps.altitude.isValid()) G.altM = gps.altitude.meters();
  if (gps.speed.isValid()) G.kmh = gps.speed.kmph();
  if (gps.course.isValid()) G.course = gps.course.deg();
  if (gps.hdop.isValid()) G.hdop = gps.hdop.hdop();
  G.satsUsed = gps.satellites.isValid() ? gps.satellites.value() : 0;
  if (gsvInView.isUpdated()) G.satsView = atoi(gsvInView.value());
  if (G.fix) trackAdd({G.lat, G.lon});
  // No WiFi/NTP? Take the clock from GPS.
  if (!timeValid() && gps.date.isValid() && gps.time.isValid() && gps.date.year() > 2023) {
    struct tm t{}; t.tm_year = gps.date.year() - 1900; t.tm_mon = gps.date.month() - 1; t.tm_mday = gps.date.day();
    t.tm_hour = gps.time.hour(); t.tm_min = gps.time.minute(); t.tm_sec = gps.time.second();
    char iso[24]; strftime(iso, sizeof(iso), "%Y-%m-%dT%H:%M:%SZ", &t);
    timeval tv{parseIso(iso), 0}; settimeofday(&tv, nullptr); G.timeSet = true;
  }
}

// ---------------------------------------------------------------- cities (manual location)
const City CITIES[] = {
  {"Oklahoma City OK", 35.4676, -97.5164}, {"Norman OK", 35.2226, -97.4395}, {"Moore OK", 35.3395, -97.4867},
  {"Tulsa OK", 36.1540, -95.9928}, {"Lawton OK", 34.6036, -98.3959}, {"Wichita KS", 37.6872, -97.3301},
  {"Topeka KS", 39.0473, -95.6752}, {"Kansas City MO", 39.0997, -94.5786}, {"Joplin MO", 37.0842, -94.5133},
  {"Springfield MO", 37.2090, -93.2923}, {"St. Louis MO", 38.6270, -90.1994}, {"Omaha NE", 41.2565, -95.9345},
  {"Lincoln NE", 40.8136, -96.7026}, {"Des Moines IA", 41.5868, -93.6250}, {"Dallas TX", 32.7767, -96.7970},
  {"Fort Worth TX", 32.7555, -97.3308}, {"Wichita Falls TX", 33.9137, -98.4934}, {"Amarillo TX", 35.2220, -101.8313},
  {"Lubbock TX", 33.5779, -101.8552}, {"Austin TX", 30.2672, -97.7431}, {"Houston TX", 29.7604, -95.3698},
  {"Shreveport LA", 32.5252, -93.7502}, {"Little Rock AR", 34.7465, -92.2896}, {"Fort Smith AR", 35.3859, -94.3985},
  {"Memphis TN", 35.1495, -90.0490}, {"Nashville TN", 36.1627, -86.7816}, {"Jackson MS", 32.2988, -90.1848},
  {"Tupelo MS", 34.2576, -88.7034}, {"Birmingham AL", 33.5186, -86.8104}, {"Huntsville AL", 34.7304, -86.5861},
  {"Chicago IL", 41.8781, -87.6298}, {"Indianapolis IN", 39.7684, -86.1581}, {"Denver CO", 39.7392, -104.9903},
  {"Minneapolis MN", 44.9778, -93.2650},
};
const int NUM_CITIES = sizeof(CITIES) / sizeof(CITIES[0]);

Loc currentLoc() {
  Loc l{}; l.valid = true;
  if ((S.locMode == LOC_AUTO && G.fix)) { l.lat = G.lat; l.lon = G.lon; l.src = 'G'; strcpy(l.name, "GPS"); }
  else if ((S.locMode == LOC_HOME || S.locMode == LOC_AUTO) && g_homeSet) { l.lat = g_home.lat; l.lon = g_home.lon; l.src = 'H'; strcpy(l.name, "HOME"); }
  else { const City& c = CITIES[S.cityIdx % NUM_CITIES]; l.lat = c.lat; l.lon = c.lon; l.src = 'C'; strlcpy(l.name, c.name, sizeof(l.name)); }
  { DataLock k; if (FC.place[0] && l.src != 'C' && distMi(l.lat, l.lon, FC.ptLat, FC.ptLon) < 15) strlcpy(l.name, FC.place, sizeof(l.name)); }
  return l;
}

// ---------------------------------------------------------------- SD storage
void storageBegin() {
  sdSpi.begin(PIN_SD_SCK, PIN_SD_MISO, PIN_SD_MOSI, PIN_SD_CS);
  g_sdOk = SD.begin(PIN_SD_CS, sdSpi, 20000000);
  if (g_sdOk && SD.cardType() == CARD_NONE) { g_sdOk = false; SD.end(); }
  if (g_sdOk) { sdMkdirs("/cyd/cache"); sdMkdirs("/cyd/track"); sdMkdirs("/tiles"); }
  Serial.printf("[sd] %s\n", g_sdOk ? "mounted" : "no card (running without SD features)");
}
void sdMkdirs(const char* path) {
  char b[64]; strlcpy(b, path, sizeof(b));
  for (char* p = b + 1; *p; p++) if (*p == '/') { *p = 0; if (!SD.exists(b)) SD.mkdir(b); *p = '/'; }
  if (!SD.exists(b)) SD.mkdir(b);
}
// Write to a temp file then rename, so a failed download never leaves a half file.
bool sdWriteFile(const char* path, const std::function<bool(Stream&, int)>& src) {
  if (!g_sdOk) return false;
  char tmp[72]; snprintf(tmp, sizeof(tmp), "%s.part", path);
  File f = SD.open(tmp, FILE_WRITE); if (!f) return false;
  bool ok = src(f, 0); f.close();
  if (!ok) { SD.remove(tmp); return false; }
  SD.remove(path); bool r = SD.rename(tmp, path);
  // remember when we wrote it (FAT timestamps need an RTC hook; keep a sidecar instead)
  if (r && timeValid()) { char ts[76]; snprintf(ts, sizeof(ts), "%s.t", path); File t = SD.open(ts, FILE_WRITE); if (t) { t.print((long)nowUtc()); t.close(); } }
  return r;
}
time_t sdFileAge(const char* path) {
  if (!g_sdOk || !SD.exists(path)) return -1;
  char ts[76]; snprintf(ts, sizeof(ts), "%s.t", path);
  File t = SD.open(ts); if (!t) return 1 << 30;
  long w = t.parseInt(); t.close();
  if (!timeValid() || !w) return 1 << 30;
  return nowUtc() - w;
}

// ---------------------------------------------------------------- helpers
static const float DEG = 0.0174532925f;
float distMi(float a1, float o1, float a2, float o2) {
  float dl = (a2 - a1) * DEG, dn = (o2 - o1) * DEG;
  float h = sinf(dl / 2) * sinf(dl / 2) + cosf(a1 * DEG) * cosf(a2 * DEG) * sinf(dn / 2) * sinf(dn / 2);
  return 3958.8f * 2 * atan2f(sqrtf(h), sqrtf(1 - h));
}
float bearingDeg(float a1, float o1, float a2, float o2) {
  float y = sinf((o2 - o1) * DEG) * cosf(a2 * DEG);
  float x = cosf(a1 * DEG) * sinf(a2 * DEG) - sinf(a1 * DEG) * cosf(a2 * DEG) * cosf((o2 - o1) * DEG);
  float b = atan2f(y, x) / DEG; return b < 0 ? b + 360 : b;
}
const char* compass16(float d) {
  static const char* n[] = {"N","NNE","NE","ENE","E","ESE","SE","SSE","S","SSW","SW","WSW","W","WNW","NW","NNW"};
  return n[(int)((fmodf(d + 360, 360) + 11.25f) / 22.5f) & 15];
}
bool pointInPoly(const GeoPt* p, int n, float lat, float lon) {
  bool in = false;
  for (int i = 0, j = n - 1; i < n; j = i++)
    if (((p[i].lat > lat) != (p[j].lat > lat)) && (lon < (p[j].lon - p[i].lon) * (lat - p[i].lat) / (p[j].lat - p[i].lat) + p[i].lon)) in = !in;
  return in;
}
// Distance to the nearest edge of a polygon (0 if inside), flat-earth approximation (fine < 300 mi).
float distToPolyMi(const GeoPt* p, int n, float lat, float lon, float* brgOut) {
  if (n < 3) return 9999;
  if (pointInPoly(p, n, lat, lon)) { if (brgOut) *brgOut = -1; return 0; }
  float kx = cosf(lat * DEG) * 69.17f, ky = 69.05f, best = 1e9, bx = 0, by = 0;
  for (int i = 0, j = n - 1; i < n; j = i++) {
    float ax = (p[j].lon - lon) * kx, ay = (p[j].lat - lat) * ky, cx = (p[i].lon - lon) * kx, cy = (p[i].lat - lat) * ky;
    float dx = cx - ax, dy = cy - ay, L = dx * dx + dy * dy, t = L > 0 ? -(ax * dx + ay * dy) / L : 0;
    t = constrain(t, 0.f, 1.f); float qx = ax + t * dx, qy = ay + t * dy, d = qx * qx + qy * qy;
    if (d < best) { best = d; bx = qx; by = qy; }
  }
  if (brgOut) { float b = atan2f(bx, by) / DEG; *brgOut = b < 0 ? b + 360 : b; }
  return sqrtf(best);
}
static long daysFromCivil(int y, unsigned m, unsigned d) {
  y -= m <= 2; const long era = (y >= 0 ? y : y - 399) / 400; const unsigned yoe = (unsigned)(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1; const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + (long)doe - 719468;
}
// "2026-12-05T23:30:00-06:00", "2026-12-09T07:00Z", "2026-12-06T04:12:09Z", "2026-11-29T00:00:00" (UTC assumed)
time_t parseIso(const char* s) {
  if (!s || strlen(s) < 16) return 0;
  int Y, M, D, h, m, sec = 0; if (sscanf(s, "%d-%d-%dT%d:%d", &Y, &M, &D, &h, &m) != 5) return 0;
  const char* p = s + 16; if (*p == ':') { sec = atoi(p + 1); p += 3; }
  if (*p == '.') { p++; while (isdigit((unsigned char)*p)) p++; }
  long off = 0; if (*p == '+' || *p == '-') { int oh = 0, om = 0; sscanf(p + 1, "%d:%d", &oh, &om); off = (oh * 3600 + om * 60) * (*p == '-' ? -1 : 1); }
  return (time_t)(daysFromCivil(Y, M, D) * 86400L + h * 3600L + m * 60L + sec - off);
}
void fmtLocalTime(time_t t, char* out, size_t n, const char* fmt) { struct tm lt; localtime_r(&t, &lt); strftime(out, n, fmt, &lt); }
void fmtCountdown(long s, char* out, size_t n) {
  const char* sign = s < 0 ? "T+" : "T-"; s = labs(s);
  if (s >= 86400) snprintf(out, n, "%s%ldD %02ldH", sign, s / 86400, (s % 86400) / 3600);
  else snprintf(out, n, "%s%02ld:%02ld:%02ld", sign, s / 3600, (s % 3600) / 60, s % 60);
}
String fmtDist(float mi) {
  char b[16];
  if (S.metric) { float km = mi * 1.60934f; if (km < 1) snprintf(b, sizeof(b), "%dM", (int)(km * 1000)); else snprintf(b, sizeof(b), km < 10 ? "%.1fKM" : "%.0fKM", km); }
  else { if (mi < 0.2f) snprintf(b, sizeof(b), "%dFT", (int)(mi * 5280)); else snprintf(b, sizeof(b), mi < 10 ? "%.2fMI" : "%.0fMI", mi); }
  return b;
}
String fmtTemp(float f) { char b[12]; snprintf(b, sizeof(b), "%d", (int)lroundf(S.metric ? (f - 32) / 1.8f : f)); return b; }
String fmtSpeed(float mph) { char b[12]; if (S.metric) snprintf(b, sizeof(b), "%dKM/H", (int)lroundf(mph * 1.609f)); else snprintf(b, sizeof(b), "%dMPH", (int)lroundf(mph)); return b; }
void ledSet(bool r, bool g, bool b) { digitalWrite(PIN_LED_R, !r); digitalWrite(PIN_LED_G, !g); digitalWrite(PIN_LED_B, !b); }
void beep(int hz, int ms) {
  if (!S.sound) return;
  if (PIN_AMP_EN >= 0) digitalWrite(PIN_AMP_EN, LOW);     // Elegoo board: amp enable is active LOW
  ledcSetup(2, hz, 8); ledcAttachPin(PIN_SPEAKER, 2); ledcWrite(2, 128); delay(ms); ledcWrite(2, 0); ledcDetachPin(PIN_SPEAKER);
  if (PIN_AMP_EN >= 0) digitalWrite(PIN_AMP_EN, HIGH);
}

// ------------------------------------------------------------------ crash diagnostics + allocation safety
// An uncaught C++ exception (std::bad_alloc from `new`, or anything else) used to end in a bare
// "abort() was called" from inside the unwinder. Now: operator new never throws (it waits for the
// network task to give memory back, then logs and restarts cleanly), failed heap allocations are
// logged with size + task, and any other uncaught exception prints its type before restarting.
static volatile uint32_t g_jobMin8 = 0xFFFFFFFF;
uint32_t heapFree8() { return heap_caps_get_free_size(MALLOC_CAP_8BIT); }
uint32_t heapMax8() { return heap_caps_get_largest_free_block(MALLOC_CAP_8BIT); }
void heapJobBegin() { g_jobMin8 = heap_caps_get_free_size(MALLOC_CAP_8BIT); }
uint32_t heapJobMin() { return g_jobMin8; }
void heapSample() { uint32_t f = heap_caps_get_free_size(MALLOC_CAP_8BIT); if (f < g_jobMin8) g_jobMin8 = f; }
static void fatalRestart(const char* why, size_t n) {
  ets_printf("\n[fatal] %s size=%u task=%s core=%d dram=%u/%u min=%u stackFree=%u\n", why, (unsigned)n,
    pcTaskGetName(nullptr), (int)xPortGetCoreID(), (unsigned)heapFree8(), (unsigned)heapMax8(),
    (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT), (unsigned)uxTaskGetStackHighWaterMark(nullptr));
  delay(80); esp_restart();
}
static void onTerminate() {
  const std::type_info* t = abi::__cxa_current_exception_type();
  fatalRestart(t ? t->name() : "terminate() without exception", 0);
}
static void onAllocFail(size_t size, uint32_t caps, const char* fn) {
  uint32_t f = heapFree8(); if (f < g_jobMin8) g_jobMin8 = f;
  ets_printf("[oom] %s size=%u caps=0x%x task=%s dram=%u/%u\n", fn ? fn : "?", (unsigned)size, (unsigned)caps,
    pcTaskGetName(nullptr), (unsigned)f, (unsigned)heapMax8());
}
void diagBegin() {
  std::set_terminate(onTerminate);
  heap_caps_register_failed_alloc_callback(onAllocFail);
}
void heapLog(const char* tag) {
  Serial.printf("[heap] %-10s dram=%u/%u min=%u int=%u/%u\n", tag, heapFree8(), heapMax8(),
    (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT), ESP.getFreeHeap(), ESP.getMaxAllocHeap());
}
static void* newOrWait(size_t n) {
  if (!n) n = 1;
  for (int i = 0;; i++) {
    void* p = malloc(n); if (p) return p;
    if (i >= 60 || xPortInIsrContext() || xTaskGetSchedulerState() != taskSCHEDULER_RUNNING) fatalRestart("out of memory in new", n);
    vTaskDelay(pdMS_TO_TICKS(50));      // a TLS handshake or JSON parse on the other core is usually just borrowing it
  }
}
void* operator new(size_t n) { return newOrWait(n); }
void* operator new[](size_t n) { return newOrWait(n); }
