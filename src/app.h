// Shared state for the whole firmware. One header keeps the many small
// modules simple: data structs, settings, and the functions each module exports.
#pragma once
#include <Arduino.h>
#include <time.h>
#include <Preferences.h>
#include "config.h"
#include "display.h"

extern LGFX tft;

// ------------------------------------------------------------ settings
enum ThemeId : uint8_t { THEME_SPACE = 0, THEME_AMBER = 1 };
enum LocMode : uint8_t { LOC_AUTO = 0, LOC_CITY = 1, LOC_HOME = 2 };
enum Bright  : uint8_t { BR_AUTO = 0, BR_LOW, BR_MED, BR_HIGH };

struct Settings {
  uint8_t theme = THEME_SPACE;
  bool    metric = false;
  uint8_t locMode = LOC_AUTO;
  uint8_t cityIdx = 0;
  uint8_t bright = BR_AUTO;
  bool    sound = true;
  bool    quakeConus = false;
  uint8_t radarRange = 1;     // index into RADAR_RANGES_MI
  uint8_t radarMode = 0;      // 0 sat+radar, 1 radar, 2 satellite
  uint8_t vecRange = 1;
  uint8_t mapZoom = 16;
  uint8_t sunImg = 0;
  int16_t cal[4] = {495, 3398, 721, 3448};   // raw at left, right, top, bottom (Elegoo's own landscape values; may be decreasing)
  bool    calSwap = true;    // CYD landscape: screen X follows the raw "0x90" channel
  bool    calInvX = false;   // flip after map; USB-C boards sometimes need this
  bool    calInvY = false;
  bool    calibrated = false;
  uint8_t calVer = 2;        // bumping the struct size also discards old, wrong cal blobs
};
extern Settings S;
void settingsLoad();
void settingsSave();
// Open NVS read-write so a missing namespace is created quietly (read-only begin() spams NOT_FOUND).
bool prefsOpen(Preferences& p, const char* ns);

// ------------------------------------------------------------ geo points
struct GeoPt { float lat, lon; };
struct Waypoint { char name[12]; float lat, lon; };
extern bool g_homeSet; extern GeoPt g_home;
extern Waypoint g_wp[MAX_WAYPOINTS]; extern int g_wpCount; extern int g_wpSel;
extern GeoPt g_track[TRACK_POINTS]; extern int g_trackHead, g_trackCount;
void pointsLoad();
void pointsSave();
bool setHomeHere(const GeoPt& p);
bool addWaypoint(const GeoPt& p);
void deleteWaypoint(int i);
void clearWaypoints();
void clearTrack();
void trackAdd(const GeoPt& p);

// ------------------------------------------------------------ GPS
struct GpsState {
  bool fix = false; float lat = 0, lon = 0, altM = 0, kmh = 0, course = 0, hdop = 99;
  int satsUsed = 0, satsView = 0; uint32_t fixAgeMs = 0xFFFFFFFF; uint32_t chars = 0;
  bool timeSet = false;
};
extern GpsState G;
void gpsBegin();
void gpsLoop();

// ------------------------------------------------------------ location
struct City { const char* name; float lat, lon; };
extern const City CITIES[]; extern const int NUM_CITIES;
struct Loc { bool valid; float lat, lon; char name[28]; char src; };   // src: 'G' gps, 'H' home, 'C' city
Loc currentLoc();

// ------------------------------------------------------------ data model
struct Period { char name[18]; int16_t temp; bool day; uint8_t pop; char wind[16]; char text[44]; };
struct Forecast {
  bool ok = false; time_t updated = 0; char place[28] = ""; char radar[6] = ""; char office[4] = "";
  char fcUrl[100] = ""; float ptLat = 999, ptLon = 999;
  Period p[14]; uint8_t n = 0; char detail[260] = "";
};
struct Current {
  bool ok = false; time_t updated = 0;
  float t, feels, rh, dew, wspd, gust, pres, cape; int wdir, wcode;
  time_t h0; float hT[24]; uint8_t hPop[24]; float hCape[24]; uint8_t hn = 0;
};
struct Air { bool ok = false; time_t updated = 0; int aqi = -1; float pm25 = 0, o3 = 0; float pollen[4] = {-1,-1,-1,-1}; bool pollenOk = false; };

#define MAX_ALERTS 6
#define MAX_POLY 48
struct Alert {
  uint32_t hash; char event[36]; char headline[128]; char desc[700]; char area[80];
  uint8_t level;  // 0 low, 1 advisory/info, 2 watch/caution, 3 warning, 4 takeover
  time_t expires; int16_t motionDir = -1; int16_t motionKt = 0;   // motionDir = heading the storm moves TOWARD
  uint8_t npts; GeoPt poly[MAX_POLY];
};
struct Alerts { bool ok = false; time_t updated = 0; uint8_t n = 0; Alert a[MAX_ALERTS]; };

#define MAX_SBW 16
#define SBW_PTS 24
struct Sbw { uint32_t id; char ph[3]; char sig; bool emergency, pds; time_t expires; uint8_t npts; GeoPt poly[SBW_PTS]; float distMi; float brg; };
struct SbwSet { bool ok = false; time_t updated = 0; uint8_t n = 0; Sbw w[MAX_SBW]; };

#define MAX_CELLS 40
struct Cell { char id[4]; float lat, lon; int16_t drct, sknt, dbz; float top, maxSize; uint8_t poh, posh; bool tvs, meso; float distMi, brg; };
struct Cells { bool ok = false; time_t updated = 0; uint8_t n = 0; Cell c[MAX_CELLS]; };

struct SpaceWx {
  bool ok = false; time_t updated = 0;
  int g = 0, r = 0, s = 0; int rMinorProb = -1, rMajorProb = -1, sProb = -1, gTomorrow = 0;
  float windKms = -1, bt = -99, bz = -99; char xray[8] = "--"; char lastFlare[8] = "--"; time_t lastFlareT = 0;
  float kp[16]; bool kpObs[16]; time_t kp0 = 0; uint8_t kpn = 0;     // 3-hourly, last 24h observed + next 24h forecast
  // hamqsl
  bool hamOk = false; int sfi = -1, ssn = -1, aIdx = -1, kIdx = -1; float auroraLat = 0; char geomag[12] = ""; char noise[8] = ""; char muf[8] = "";
  char band[8][5];    // 80-40,30-20,17-15,12-10 day then night: "Good"/"Fair"/"Poor"
  char vhfAurora[12] = ""; char esNA[12] = "";
};
#define MAX_CME 8
struct Cme { char id[24]; time_t start, t21; float lon, lat, half, speed; time_t earth; bool glancing; float kp; };
struct CmeSet { bool ok = false; time_t updated = 0; uint8_t n = 0; Cme c[MAX_CME]; char err[24] = ""; };

#define MAX_QUAKES 60
struct Quake { float lat, lon, mag, depth; time_t t; char place[34]; };
struct Quakes { bool ok = false; bool conus = false; time_t updated = 0; uint8_t n = 0; Quake q[MAX_QUAKES]; };

#define MAX_SATS 10
struct Sat { char name[25]; char l1[70]; char l2[70]; char group; };   // group: 'I' ISS, 'A'..'C' Starlink train
struct Pass { char name[14]; time_t start, peak; float maxEl, azStart; bool visible; char group; };
#define MAX_PASSES 8
#define TRACK_N 48
struct SatState { float lat, lon; char group; GeoPt trk[TRACK_N]; };
struct Sats {
  bool ok = false; time_t updated = 0; uint8_t n = 0; Sat s[MAX_SATS]; char trainName[3][12];
  time_t posT = 0; uint8_t npos = 0; SatState pos[4];
  uint8_t npass = 0; Pass pass[MAX_PASSES]; time_t passT = 0;
};
#define MAX_LAUNCH 5
struct Launch { char name[52]; time_t net; char status[10]; };
struct Launches { bool ok = false; time_t updated = 0; uint8_t n = 0; Launch l[MAX_LAUNCH]; bool shipOk = false; Launch ship; bool shipChecked = false; int16_t shipErr = 0; };

struct Grok { uint8_t state = 0; /*0 idle 1 sending 2 waiting 3 reply 4 error*/ char asked[96] = ""; char reply[1200] = ""; time_t at = 0; };

extern Forecast FC; extern Current CUR; extern Air AIR; extern Alerts AL; extern SbwSet SBW; extern Cells CELLS;
extern SpaceWx SW; extern CmeSet CME; extern Quakes QK; extern Sats SATS; extern Launches LL; extern Grok GROK;
extern SemaphoreHandle_t g_dataMutex;   // guards all of the above while copying
struct DataLock { DataLock() { xSemaphoreTake(g_dataMutex, portMAX_DELAY); } ~DataLock() { xSemaphoreGive(g_dataMutex); } };
extern volatile uint32_t g_dataGen;      // bumps whenever any dataset changes (pages redraw)

// ------------------------------------------------------------ net
void dataInit();
void diagBegin();                    // terminate handler, failed-alloc log, non-throwing operator new
void heapLog(const char* tag);       // "[heap] tag dram=free/max min= int=free/max"
// "Internal" heap (ESP.getFreeHeap) also counts ~47 KB of IRAM that plain malloc() can never use, so it overstates
// what TLS and the UI can get by about 2x. These two measure the 8-bit DRAM heap that malloc/new really draw from.
uint32_t heapFree8();
uint32_t heapMax8();
void heapJobBegin();                 // start a per-job low-water mark (sampled every 5 ms from an esp_timer)
void heapSample();                   // fold the current 8-bit free heap into the per-job low-water mark
uint32_t heapJobMin();               // lowest 8-bit free heap seen since heapJobBegin() (sampled at every progress pulse + every failed allocation)
void netBegin();
extern volatile int g_pageVisible;
bool wifiUp();
int  wifiRssi();
void wifiSaveNetwork(const char* ssid, const char* pass);
void wifiForget(const char* ssid);
int  wifiSavedList(char out[][33], int max);
bool wifiGetPass(const char* ssid, char* out, size_t cap);  // false if unknown
void wifiConnectNow();
// Blocking scan. Caller must hold netLock. Returns AP count (>= 0) or a negative
// scanNetworks code (-1 running, -2 failed). -4 means the caller failed to take the lock
// (used by UI/Serial helpers; wifiScanLocked itself is only called with the lock held).
int  wifiScanLocked();
bool netLock(uint32_t waitMs);      // one HTTPS fetch at a time
void netUnlock();
extern volatile bool g_uiWantsNet;  // long background downloads abort when the UI needs the radio
struct HttpResult { int code; int len; };
// GET url, hand the body stream to fn. Caller must hold netLock.
// maxBytes / maxMs are hard limits on the body read: the stream reports EOF when either is hit.
bool httpGet(const char* url, const std::function<bool(Stream&, int)>& fn, int* codeOut = nullptr, const char* accept = nullptr, uint32_t maxBytes = 400000, uint32_t maxMs = 40000);
// Several GETs to one HTTPS host over one TLS session (map tiles). fn(i, httpCode, body, len) per path; returns the
// number of 200 responses fn accepted, or -1 if no session could be opened. Caller must hold netLock.
int httpGetMany(const char* host, const char* const* paths, int n, const std::function<bool(int, int, Stream&, int)>& fn, uint32_t maxMs = 45000);
void netKick(int job);              // ask for an immediate refresh of a job
bool grokAsk(const char* text);
time_t nowUtc();
bool timeValid();
enum Job { J_ALERTS, J_SBW, J_CELLS, J_POINTS, J_FORECAST, J_CURRENT, J_AIR, J_SPACE, J_HAMQSL, J_DONKI, J_QUAKES, J_TLE, J_PASSES, J_LAUNCH, J_NTFY, J_COUNT };
extern const char* JOB_NAMES[];
extern time_t g_jobLast[J_COUNT]; extern int g_jobCode[J_COUNT];

// ------------------------------------------------------------ storage
extern bool g_sdOk;
void storageBegin();
bool sdWriteFile(const char* path, const std::function<bool(Stream&, int)>& src);
time_t sdFileAge(const char* path);   // seconds since written, or -1
void sdMkdirs(const char* path);

// ------------------------------------------------------------ jpeg
struct JpegOpts { int x = 0, y = 0; int clipX = 0, clipY = BAR_H, clipW = SCR_W, clipH = SCR_H - BAR_H; int maxW = SCR_W; bool keyBlack = false; uint8_t keyThresh = 48; int cropTop = 0; bool center = true; int boxW = 0, boxH = 0; uint8_t up = 1; /* pixel-repeat 1/2/4/8 (over-zoomed map tiles) */ };
bool jpegDrawStream(Stream& s, int len, const JpegOpts& o);
bool jpegDrawFile(const char* path, const JpegOpts& o);
// Fetch url (via SD cache if a card is present) and draw it. Takes the net lock itself.
bool imageShow(const char* url, const char* cacheName, const JpegOpts& o, bool forceRefresh = false, int maxAge = IMG_MAX_AGE);

// ------------------------------------------------------------ helpers
float distMi(float lat1, float lon1, float lat2, float lon2);
float bearingDeg(float lat1, float lon1, float lat2, float lon2);
const char* compass16(float deg);
bool pointInPoly(const GeoPt* p, int n, float lat, float lon);
float distToPolyMi(const GeoPt* p, int n, float lat, float lon, float* brgOut);
time_t parseIso(const char* s);
void fmtLocalTime(time_t t, char* out, size_t n, const char* fmt);
void fmtCountdown(long secs, char* out, size_t n);
String fmtDist(float mi);
String fmtTemp(float f);
String fmtSpeed(float mph);
void ledSet(bool r, bool g, bool b);
void beep(int hz, int ms);
