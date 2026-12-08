// WiFi (multi-network, NVS), the single-fetch HTTPS helper, and the background
// scheduler that refreshes every dataset on its own interval (alerts first).
// Runs on core 1 (see netBegin). It never touches the display; pages read the data structs.
#include "app.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <cxxabi.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>
#include "esp32/rom/ets_sys.h"
#include <typeinfo>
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
static SemaphoreHandle_t g_tlsMutex;     // exactly one TLS session may exist at a time (each one needs ~40-50 KB of heap)
struct TlsGuard {
  bool ok;
  TlsGuard() { ok = xSemaphoreTake(g_tlsMutex, pdMS_TO_TICKS(30000)) == pdTRUE; }
  ~TlsGuard() { if (ok) xSemaphoreGive(g_tlsMutex); }
};
// TLS needs lots of contiguous 8-bit DRAM: two 16 KB record buffers, the parsed chain and the key exchange (about 70 KB for
// api.weather.gov; mesonet's 5-certificate P-384 chain needs more). ESP.getFreeHeap() is NOT the number to gate on: it also
// counts ~47 KB of IRAM that malloc() cannot use. Wait for real DRAM instead of starting a handshake that dies halfway.
#define TLS_NEED_FREE   72000
#define TLS_NEED_FREE_BIG 90000      // mesonet.agron.iastate.edu (ECC P-384, 5 certs)
#define TLS_NEED_BLOCK  24000
// mesonet: 5-cert P-384 chain. ntfy.sh: Let's Encrypt YE1 -> Root YE -> ISRG Root X2 -> X1, also P-384 and 4 certs deep.
static uint32_t tlsNeedFree(const char* url) { return (strstr(url, "mesonet") || strstr(url, "ntfy")) ? TLS_NEED_FREE_BIG : TLS_NEED_FREE; }
static bool tlsHeapOk(uint32_t need) { return heapFree8() >= need && heapMax8() >= TLS_NEED_BLOCK; }
static bool tlsWaitHeap(uint32_t need, uint32_t ms) {
  for (uint32_t t0 = millis(); !tlsHeapOk(need); vTaskDelay(pdMS_TO_TICKS(100))) if (millis() - t0 > ms) return false;
  return true;
}

// ---- progress tracking: every stage of a fetch records where it is, so a stall can be named instead of guessed.
static volatile const char* g_stage = "idle";
static volatile uint32_t g_stageAt = 0, g_pulses = 0;
static const char* g_jobName = "-";
static TaskHandle_t g_netTask = nullptr;
// Only the net task moves the stall monitor. A UI-thread fetch (radar, map tiles) used to leave the stage at "closed",
// which the monitor could later read as a 120 s stall of an idle net task.
static inline void netPulse(const char* stage) {
  heapSample();
  if (g_netTask && xTaskGetCurrentTaskHandle() != g_netTask) return;
  g_stage = stage; g_stageAt = millis(); g_pulses = g_pulses + 1;
}
static volatile bool g_abortOnUi = false;   // set by long-lived reads (ntfy reply wait): give the radio up when the UI asks
static const char* whoAmI() { return strcmp(pcTaskGetName(nullptr), "net") ? "ui" : g_jobName; }
// Runs in the esp_timer task once a second. If the net task has not reported progress for >4 s it says where it is.
static void stallTick(void*) {
  if (!strcmp((const char*)g_stage, "idle")) return;
  uint32_t age = millis() - g_stageAt;
  if (age > 4000) ets_printf("[stall] net stuck %us in stage=%s job=%s pulses=%u dram=%u/%u\n", (unsigned)(age / 1000), (const char*)g_stage, g_jobName, (unsigned)g_pulses, (unsigned)heapFree8(), (unsigned)heapMax8());
  if (age > 120000) { ets_printf("[stall] giving up, restarting\n"); esp_restart(); }
}

// If the task watchdog does fire, this runs in its ISR (IDF weak hook) and records what the net task last reported, since the
// panic backtrace of a watchdog abort is useless. ets_printf only: nothing here may allocate or block.
extern "C" void esp_task_wdt_isr_user_handler(void) {
  ets_printf("\n[wdt] net stage=%s job=%s last-progress=%ums ago pulses=%u dram=%u/%u net-core=%d\n", (const char*)g_stage, g_jobName,
    (unsigned)(millis() - g_stageAt), (unsigned)g_pulses, (unsigned)heapFree8(), (unsigned)heapMax8(), 1);
}

// Buffered, yielding wrapper around the TLS client with hard limits. Stream::timedRead() spins without blocking and an
// unbounded read can wait on a keep-alive socket forever, so: 512-byte chunks (one mbedTLS call instead of one per byte),
// a tick of sleep whenever it waits (and every 8 chunks otherwise), EOF at Content-Length, and a byte cap + deadline.
class NetStream : public Stream {
 public:
  NetStream(WiFiClient& c, int contentLen, uint32_t maxBytes, uint32_t maxMs) : _c(c), _limit(contentLen > 0 ? (uint32_t)contentLen : 0xFFFFFFFFu),
    _cap(maxBytes), _t0(millis()), _deadline(_t0 + maxMs) { setTimeout(15000); }
  int available() override { int a = _len - _pos; return a > 0 ? a : (_total >= _limit ? 0 : _c.available()); }
  int read() override { if (!fill(true)) return -1; return (uint8_t)_buf[_pos++]; }
  int peek() override { if (!fill(false)) return -1; return (uint8_t)_buf[_pos]; }   // peek() never waits: callers poll it
  size_t readBytes(char* d, size_t n) override {
    size_t got = 0;
    while (got < n && fill(true)) { size_t k = min((size_t)(_len - _pos), n - got); memcpy(d + got, _buf + _pos, k); _pos += k; got += k; }
    return got;
  }
  size_t write(uint8_t) override { return 0; }
  void flush() override {}
  uint32_t total() const { return _total; }
  const char* endReason() const { return _why; }
  uint32_t ms() const { return millis() - _t0; }
 private:
  bool stop(const char* why) { if (!_why) { _why = why; Serial.printf("[net] %s: %s after %u bytes %lums\n", whoAmI(), why, (unsigned)_total, ms()); } return false; }
  bool fill(bool wait) {
    if (_pos < _len) return true;
    if (_total >= _limit) return stop("content-length reached");
    if (_total >= _cap) return stop("BYTE CAP hit");
    for (uint32_t t0 = millis();;) {
      if ((int32_t)(millis() - _deadline) > 0) return stop("DEADLINE hit");
      if (g_abortOnUi && g_uiWantsNet) return stop("UI needs the radio");
      int a = _c.available();
      if (a > 0) {
        uint32_t want = min((uint32_t)min(a, (int)sizeof(_buf)), min(_limit - _total, _cap - _total));
        int r = _c.read((uint8_t*)_buf, want);
        if (r > 0) {
          _pos = 0; _len = r; _total += r; netPulse("read");
          if (millis() - _lastLog > 1000) { _lastLog = millis(); Serial.printf("[net] %s read %u bytes %lums dram=%u/%u\n", whoAmI(), (unsigned)_total, ms(), heapFree8(), heapMax8()); }
          if ((++_fills & 7) == 0) vTaskDelay(1);
          return true;
        }
      }
      if (!_c.connected() && _c.available() <= 0) return stop("peer closed");
      netPulse("wait-data");
      vTaskDelay(1);
      if (!wait) return false;
      if (millis() - t0 > getTimeout()) return stop("read timeout");
    }
  }
  WiFiClient& _c; char _buf[512]; int _pos = 0, _len = 0; uint32_t _fills = 0, _total = 0, _limit, _cap, _t0, _deadline, _lastLog = 0; const char* _why = nullptr;
};
time_t g_jobLast[J_COUNT]; int g_jobCode[J_COUNT];
static time_t g_srcNext[J_COUNT];      // set by a job when its source says when the next update is due (0 = unknown)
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
  Preferences p; if (!prefsOpen(p, "wifi")) return 0;
  int n = min((int)p.getUChar("n", 0), max);
  for (int i = 0; i < n; i++) { String k = "s" + String(i); strlcpy(out[i], p.getString(k.c_str(), "").c_str(), 33); }
  p.end(); return n;
}
static String savedPass(const char* ssid) {
  Preferences p; if (!prefsOpen(p, "wifi")) return String("\x01");
  int n = p.getUChar("n", 0); String r; bool found = false;
  for (int i = 0; i < n && !found; i++) if (p.getString(("s" + String(i)).c_str(), "") == ssid) { r = p.getString(("p" + String(i)).c_str(), ""); found = true; }
  p.end(); return found ? r : String("\x01");
}
void wifiSaveNetwork(const char* ssid, const char* pass) {
  char list[MAX_WIFI_SAVED][33]; int n = wifiSavedList(list, MAX_WIFI_SAVED);
  Preferences p; if (!prefsOpen(p, "wifi")) return;
  String pw[MAX_WIFI_SAVED]; for (int i = 0; i < n; i++) pw[i] = p.getString(("p" + String(i)).c_str(), "");
  // put the new/updated network first, drop the oldest if full
  String ss[MAX_WIFI_SAVED], pp[MAX_WIFI_SAVED]; int m = 0; ss[m] = ssid; pp[m++] = pass;
  for (int i = 0; i < n && m < MAX_WIFI_SAVED; i++) if (strcmp(list[i], ssid)) { ss[m] = list[i]; pp[m++] = pw[i]; }
  for (int i = 0; i < m; i++) { p.putString(("s" + String(i)).c_str(), ss[i]); p.putString(("p" + String(i)).c_str(), pp[i]); }
  p.putUChar("n", m); p.end();
}
bool wifiGetPass(const char* ssid, char* out, size_t cap) {
  if (out && cap) out[0] = 0;
  if (!ssid || !ssid[0]) return false;
  String p = savedPass(ssid);
  if (p == String("\x01")) return false;
  if (out && cap) strlcpy(out, p.c_str(), cap);
  return true;
}
void wifiForget(const char* ssid) {
  bool drop = wifiUp() && ssid && WiFi.SSID() == ssid;
  char list[MAX_WIFI_SAVED][33]; int n = wifiSavedList(list, MAX_WIFI_SAVED);
  Preferences p; if (!prefsOpen(p, "wifi")) return;
  String pw[MAX_WIFI_SAVED]; for (int i = 0; i < n; i++) pw[i] = p.getString(("p" + String(i)).c_str(), "");
  int m = 0; for (int i = 0; i < n; i++) if (strcmp(list[i], ssid)) { p.putString(("s" + String(m)).c_str(), list[i]); p.putString(("p" + String(m)).c_str(), pw[i]); m++; }
  p.putUChar("n", m); p.end();
  if (drop) WiFi.disconnect();
}
static volatile bool g_connectNow = false;
void wifiConnectNow() { g_connectNow = true; }

static const char* wifiStatusName(int st) {
  switch (st) {
    case WL_IDLE_STATUS: return "IDLE"; case WL_NO_SSID_AVAIL: return "NO_SSID";
    case WL_SCAN_COMPLETED: return "SCAN_DONE"; case WL_CONNECTED: return "CONNECTED";
    case WL_CONNECT_FAILED: return "CONNECT_FAIL"; case WL_CONNECTION_LOST: return "LOST";
    case WL_DISCONNECTED: return "DISCONNECTED"; default: return "OTHER";
  }
}
static const char* wifiModeName(int m) {
  switch (m) {
    case WIFI_OFF: return "OFF"; case WIFI_STA: return "STA";
    case WIFI_AP: return "AP"; case WIFI_AP_STA: return "AP_STA"; default: return "OTHER";
  }
}

// Caller holds netLock. Retries a failed/running scan up to 3 times. If we are not
// already connected, abort any in-progress begin() and pause auto-reconnect first
// so the scan is not rejected with WIFI_SCAN_FAILED (-2).
int wifiScanLocked() {
  bool stay = (WiFi.status() == WL_CONNECTED);
  Serial.printf("[wifi] scan start status=%d (%s) mode=%d (%s) stay=%d\n",
                WiFi.status(), wifiStatusName(WiFi.status()),
                (int)WiFi.getMode(), wifiModeName((int)WiFi.getMode()), stay ? 1 : 0);
  if (WiFi.getMode() != WIFI_STA && WiFi.getMode() != WIFI_AP_STA) WiFi.mode(WIFI_STA);

  bool paused = false;
  if (!stay) {
    WiFi.setAutoReconnect(false);
    paused = true;
    WiFi.disconnect(false, false);   // stop a mid-connect / auto-reconnect attempt
    delay(200);
    WiFi.mode(WIFI_STA);
  }

  int found = WIFI_SCAN_FAILED;
  for (int attempt = 1; attempt <= 3; attempt++) {
    found = WiFi.scanNetworks(false, false);
    Serial.printf("[wifi] scan attempt %d -> %d  status=%d (%s) mode=%d (%s)\n",
                  attempt, found, WiFi.status(), wifiStatusName(WiFi.status()),
                  (int)WiFi.getMode(), wifiModeName((int)WiFi.getMode()));
    if (found >= 0) break;
    if (found == WIFI_SCAN_RUNNING) {
      uint32_t t0 = millis();
      do { delay(150); found = WiFi.scanComplete(); }
      while (found == WIFI_SCAN_RUNNING && millis() - t0 < 8000);
      Serial.printf("[wifi] scan wait -> %d\n", found);
      if (found >= 0) break;
    }
    WiFi.scanDelete();
    delay(300);
  }
  if (paused) WiFi.setAutoReconnect(true);
  return found;
}

// Scan, pick the strongest network we know, connect. Called by the net task.
static void wifiTryConnect() {
  char list[MAX_WIFI_SAVED][33]; int n = wifiSavedList(list, MAX_WIFI_SAVED);
  if (!n) return;
  if (!netLock(2000)) { Serial.println("[wifi] tryConnect: net lock busy, skip"); return; }
  int found = wifiScanLocked();
  int best = -1, bestRssi = -999;
  if (found < 0) Serial.printf("[wifi] tryConnect: scan failed (%d)\n", found);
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
// ---- server freshness hints. Each job starts with g_jobFresh = -1; every 200 response folds in how long the server
// says the body stays fresh (Cache-Control max-age minus Age, else Expires minus Date). The scheduler never polls a
// source again before that, so e.g. the NWS forecast (CDN max-age up to 1 h) is not re-fetched while it cannot change.
static volatile int g_jobFresh = -1;
static time_t httpDate(const String& v) {      // "Mon, 07 Dec 2026 06:35:46 GMT"
  int d, y, H, M, S; char mon[4] = "";
  if (sscanf(v.c_str(), "%*3s, %d %3s %d %d:%d:%d", &d, mon, &y, &H, &M, &S) != 6) return 0;
  static const char MS[] = "JanFebMarAprMayJunJulAugSepOctNovDec"; const char* q = strstr(MS, mon); if (!q || !mon[0]) return 0;
  char iso[24]; snprintf(iso, sizeof(iso), "%04d-%02d-%02dT%02d:%02d:%02dZ", y, (int)(q - MS) / 3 + 1, d, H, M, S);
  return parseIso(iso);
}
static void noteFreshness(const String& cc, const String& age, const String& exp, const String& date) {
  if (g_netTask && xTaskGetCurrentTaskHandle() != g_netTask) return;
  long fresh = -1; int k = cc.indexOf("max-age=");
  if (k >= 0 && (k == 0 || cc[k - 1] != '-')) fresh = cc.substring(k + 8).toInt() - age.toInt();
  else { time_t e = httpDate(exp), d = httpDate(date); if (e && d) fresh = (long)(e - d); }
  if (fresh < 0) return;
  if (g_jobFresh < 0 || fresh < g_jobFresh) g_jobFresh = (int)min<long>(fresh, 7 * 86400L);
}

bool httpGet(const char* url, const std::function<bool(Stream&, int)>& fn, int* codeOut, const char* accept, uint32_t maxBytes, uint32_t maxMs) {
  netPulse("tls-gate");
  TlsGuard tg; if (!tg.ok) { if (codeOut) *codeOut = -4; return false; }
  if (!tlsWaitHeap(tlsNeedFree(url), 4000)) { Serial.printf("[http] low heap dram=%u/%u need=%u, skipping %s\n", heapFree8(), heapMax8(), tlsNeedFree(url), url); if (codeOut) *codeOut = -3; return false; }
  uint32_t th0 = millis(), dramBefore = heapFree8();
  netPulse("connect");
  WiFiClientSecure c; c.setCACertBundle(rootca_crt_bundle); c.setTimeout(15);
  HTTPClient h;
  h.useHTTP10(true); h.setReuse(false);   // no chunked transfer-encoding: the body can be streamed straight into parsers/decoders
  h.setTimeout(15000); h.setConnectTimeout(10000);
  h.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  h.setUserAgent(USER_AGENT);
  if (!h.begin(c, url)) { if (codeOut) *codeOut = -1; return false; }
  if (accept) h.addHeader("Accept", accept);
  h.addHeader("Connection", "close");           // the server ends the body by closing; never wait on a keep-alive socket
  static const char* HK[] = {"Date", "Expires", "Cache-Control", "Age", "Last-Modified"};
  h.collectHeaders(HK, 5);
  netPulse("http-get");
  int code = h.GET();
  netPulse("headers-done");
  if (codeOut) *codeOut = code;
  if (code == 200) noteFreshness(h.header("Cache-Control"), h.header("Age"), h.header("Expires"), h.header("Date"));
  { const char* host = url + (strncmp(url, "https://", 8) ? 0 : 8); int hl = strcspn(host, "/?");
    Serial.printf("[tls] %.*s code=%d hs=%lums dram %u -> %u/%u jobmin=%u\n", hl, host, code, millis() - th0, dramBefore, heapFree8(), heapMax8(), heapJobMin()); }
  if (code != 200) { Serial.printf("[http] %d %s\n", code, url); h.end(); return false; }
  NetStream ns(*h.getStreamPtr(), h.getSize(), maxBytes, maxMs);
  Serial.printf("[net] %s body start len=%d cap=%u\n", whoAmI(), h.getSize(), (unsigned)maxBytes);
  netPulse("body");
  bool ok = fn(ns, h.getSize());
  Serial.printf("[net] %s body end ok=%d bytes=%u %lums (%s)\n", whoAmI(), (int)ok, (unsigned)ns.total(), ns.ms(), ns.endReason() ? ns.endReason() : "parser finished");
  netPulse("close");
  h.end(); c.stop();
  netPulse("closed");
  return ok;
}

// Several GETs to one host over ONE TLS session (HTTP/1.1 keep-alive): map tiles. One handshake (~3 s, ~45 KB) instead of
// one per tile. Bodies must carry Content-Length; anything else ends the session after that response.
static int readHdrLine(WiFiClient& c, char* b, int cap, uint32_t deadline) {
  int n = 0;
  for (;;) {
    if ((int32_t)(millis() - deadline) > 0) return -1;
    int ch = c.available() > 0 ? c.read() : -1;
    if (ch < 0) { if (!c.connected()) return -1; vTaskDelay(1); continue; }
    if (ch == '\n') { if (n && b[n - 1] == '\r') n--; b[n] = 0; return n; }
    if (n < cap - 1) b[n++] = (char)ch;
  }
}
int httpGetMany(const char* host, const char* const* paths, int n, const std::function<bool(int, int, Stream&, int)>& fn, uint32_t maxMs) {
  TlsGuard tg; if (!tg.ok) return -1;
  if (!tlsWaitHeap(TLS_NEED_FREE, 4000)) { Serial.printf("[tiles] low heap dram=%u/%u, skipping\n", heapFree8(), heapMax8()); return -1; }
  uint32_t t0 = millis(), deadline = t0 + maxMs; int done = 0;
  WiFiClientSecure c; c.setCACertBundle(rootca_crt_bundle); c.setTimeout(15);
  bool open = false; char line[160];
  for (int i = 0; i < n; i++) {
    if ((int32_t)(millis() - deadline) > 0) break;
    if (!open || !c.connected()) {
      c.stop(); uint32_t th = millis();
      if (!c.connect(host, 443)) { Serial.printf("[tiles] connect %s failed (dram=%u/%u)\n", host, heapFree8(), heapMax8()); break; }
      open = true; Serial.printf("[tiles] %s connected hs=%lums dram=%u/%u\n", host, millis() - th, heapFree8(), heapMax8());
    }
    c.printf("GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: %s\r\nAccept: image/jpeg\r\nConnection: %s\r\n\r\n", paths[i], host, USER_AGENT, i == n - 1 ? "close" : "keep-alive");
    int code = -1, len = -1; bool keep = true, chunked = false;
    if (readHdrLine(c, line, sizeof(line), millis() + 15000) < 0) { open = false; Serial.printf("[tiles] no status line\n"); break; }
    sscanf(line, "HTTP/%*s %d", &code);
    for (;;) {
      int r = readHdrLine(c, line, sizeof(line), millis() + 15000); if (r < 0) { keep = false; code = -1; break; } if (r == 0) break;
      if (!strncasecmp(line, "content-length:", 15)) len = atoi(line + 15);
      else if (!strncasecmp(line, "transfer-encoding:", 18) && strcasestr(line, "chunked")) chunked = true;
      else if (!strncasecmp(line, "connection:", 11) && strcasestr(line, "close")) keep = false;
    }
    if (code < 0) { open = false; break; }
    if (chunked || len < 0) keep = false;
    if (len == 0) { if (!keep) { c.stop(); open = false; } continue; }       // empty body (e.g. 404 with no text)
    NetStream ns(c, len, 300000, 20000);
    bool ok = fn(i, code, ns, len);
    if (ok && code == 200) done++;
    if (len >= 0) { char junk[256]; while (ns.total() < (uint32_t)len) { if (!ns.readBytes(junk, min<uint32_t>(sizeof(junk), len - ns.total()))) { keep = false; break; } } }
    else keep = false;
    if (!keep) { c.stop(); open = false; }
    vTaskDelay(1);
  }
  c.stop();
  Serial.printf("[tiles] %d/%d tiles in %lums dram=%u/%u\n", done, n, millis() - t0, heapFree8(), heapMax8());
  return done;
}

// Parse a JSON array element by element (keeps RAM flat for big feeds).
// key: e.g. "\"features\"" to skip to that array, or nullptr for a top-level array.
static bool streamArray(Stream& s, const char* key, JsonDocument& filter, const std::function<bool(JsonObject)>& fn) {
  uint32_t t0 = millis(); netPulse("parse-find");
  Serial.printf("[parse] %s start\n", whoAmI());
  if (key && !s.find((char*)key)) { Serial.printf("[parse] %s: key %s not found\n", whoAmI(), key); return false; }
  if (!s.find((char*)"[")) { Serial.printf("[parse] %s: no array\n", whoAmI()); return false; }
  JsonDocument d; int i = 0;
  struct End { const char* w; uint32_t t0; int* n; ~End() { Serial.printf("[parse] %s end features=%d %lums\n", w, *n, millis() - t0); } } endLog{whoAmI(), t0, &i};
  for (i = 0;; i++) {
    netPulse("parse-feature");
    DeserializationError e = deserializeJson(d, s, DeserializationOption::Filter(filter), DeserializationOption::NestingLimit(12));
    if (e) { if (i || e != DeserializationError::InvalidInput) Serial.printf("[parse] %s stopped at feature %d: %s\n", whoAmI(), i, e.c_str()); return i == 0 ? true : false; }     // "[]" ends up here on the first element
    if (!fn(d.as<JsonObject>())) return true;
    if ((i & 3) == 3) vTaskDelay(1);      // never hold the CPU for a whole feed: IDLE0 has to run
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
// Identity of a warning = VTEC "office.phenomena.significance.event-number" (CON/EXT updates of the same warning keep it).
static void vtecKey(const char* vt, char* key, size_t cap) {
  key[0] = 0; int dots = 0; const char* q = vt; while (*q && dots < 2) if (*q++ == '.') dots++;
  size_t k = 0; int d2 = 0; while (*q && k < cap - 1) { if (*q == '.' && ++d2 == 4) break; key[k++] = *q++; } key[k] = 0;
}
static bool jobAlerts() {
  char url[120]; snprintf(url, sizeof(url), "https://api.weather.gov/alerts/active?point=%s", g_ll);
  JsonDocument f;
  JsonObject p = f["properties"].to<JsonObject>();
  for (const char* k : {"id", "event", "severity", "headline", "description", "expires", "ends", "areaDesc"}) p[k] = true;
  p["parameters"]["eventMotionDescription"] = true;
  p["parameters"]["VTEC"] = true;
  f["geometry"] = true;
  Alerts* t = nullptr;          // allocated only once the handshake is over, so it never competes with it
  bool ok = httpGet(url, [&](Stream& s, int) {
    t = new Alerts(); t->n = 0;
    return streamArray(s, "\"features\"", f, [&](JsonObject o) {
      JsonObject pr = o["properties"];
      Alert a{}; const char* ev = pr["event"] | "Alert";
      // Identity = VTEC office.phenomena.significance.event-number, so routine updates (CON/EXT)
      // of the same warning don't re-trigger the takeover. Falls back to the CAP id.
      const char* vt = pr["parameters"]["VTEC"][0] | "";
      char key[32]; vtecKey(vt, key, sizeof(key));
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
  if (ok && t) {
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

// ---------------------------------------------------------------- nearby warnings (NWS) + storm cells (IEM)
// Warnings near you come from api.weather.gov (same host and light RSA chain as the alerts job), limited server-side to
// the few states within SBW_RANGE_MI of you and to the warning types we draw. The old national IEM file is not used any more.
#define SBW_RANGE_MI 200
struct StBox { char ab[3]; int16_t la0, lo0, la1, lo1; };    // bounding boxes in whole degrees, rounded outward
static const StBox ST_BOX[] = {
  {"AL",30,-89,35,-85},{"AK",51,-180,72,-130},{"AZ",31,-115,37,-109},{"AR",33,-95,37,-89},{"CA",32,-125,42,-114},
  {"CO",37,-110,41,-102},{"CT",41,-74,43,-71},{"DE",38,-76,40,-75},{"DC",38,-78,40,-76},{"FL",24,-88,31,-80},
  {"GA",30,-86,35,-80},{"HI",18,-161,23,-154},{"ID",42,-118,49,-111},{"IL",37,-92,43,-87},{"IN",37,-89,42,-84},
  {"IA",40,-97,44,-90},{"KS",37,-103,40,-94},{"KY",36,-90,40,-81},{"LA",28,-94,33,-89},{"ME",43,-72,48,-66},
  {"MD",37,-80,40,-75},{"MA",41,-74,43,-69},{"MI",41,-91,49,-82},{"MN",43,-98,50,-89},{"MS",30,-92,35,-88},
  {"MO",36,-96,41,-89},{"MT",44,-117,49,-104},{"NE",40,-105,43,-95},{"NV",35,-120,42,-114},{"NH",42,-73,46,-70},
  {"NJ",38,-76,42,-73},{"NM",31,-110,37,-103},{"NY",40,-80,45,-71},{"NC",33,-85,37,-75},{"ND",45,-105,49,-96},
  {"OH",38,-85,42,-80},{"OK",33,-103,37,-94},{"OR",42,-125,47,-116},{"PA",39,-81,43,-74},{"RI",41,-72,42,-71},
  {"SC",32,-84,36,-78},{"SD",42,-105,46,-96},{"TN",35,-91,37,-81},{"TX",25,-107,37,-93},{"UT",37,-115,42,-109},
  {"VT",42,-74,45,-71},{"VA",36,-84,40,-75},{"WA",45,-125,49,-116},{"WV",37,-83,41,-77},{"WI",42,-93,47,-86},
  {"WY",41,-112,45,-104},{"PR",17,-68,19,-65},
};
// "OK,TX,KS": the (at most 6) states closest to lat/lon that come within SBW_RANGE_MI.
static int nearStates(float lat, float lon, char* out, size_t cap) {
  const int N = sizeof(ST_BOX) / sizeof(ST_BOX[0]);
  struct { float d; int i; } best[6]; int nb = 0;
  for (int i = 0; i < N; i++) {
    const StBox& b = ST_BOX[i];
    float dla = max(max(b.la0 - lat, lat - b.la1), 0.f) * 69.f, dlo = max(max(b.lo0 - lon, lon - b.lo1), 0.f) * 69.f * cosf(lat * 0.0174533f);
    float d = sqrtf(dla * dla + dlo * dlo); if (d > SBW_RANGE_MI) continue;
    int k; if (nb == 6) { if (d >= best[5].d) continue; k = 5; } else k = nb++;
    best[k] = {d, i};
    for (int j = k; j > 0 && best[j].d < best[j - 1].d; j--) { auto t = best[j]; best[j] = best[j - 1]; best[j - 1] = t; }
  }
  out[0] = 0; for (int i = 0; i < nb; i++) { if (i) strlcat(out, ",", cap); strlcat(out, ST_BOX[best[i].i].ab, cap); }
  return nb;
}
static const char* sbwPhen(const char* ev) {
  if (!strcmp(ev, "Tornado Warning")) return "TO";           if (!strcmp(ev, "Severe Thunderstorm Warning")) return "SV";
  if (!strcmp(ev, "Flash Flood Warning")) return "FF";       if (!strcmp(ev, "Extreme Wind Warning")) return "EW";
  if (!strcmp(ev, "Snow Squall Warning")) return "SQ";       if (!strcmp(ev, "Special Marine Warning")) return "MA";
  return nullptr;
}
static bool jobSbw() {
  Loc L = g_fetchLoc; char st[24];
  if (!nearStates(L.lat, L.lon, st, sizeof(st))) {                       // outside the US: nothing to fetch
    SbwSet* e = new SbwSet(); e->ok = true; e->updated = nowUtc(); { DataLock l; SBW = *e; } delete e; bump(); return true;
  }
  char url[400]; snprintf(url, sizeof(url), "https://api.weather.gov/alerts/active?area=%s&event=Tornado%%20Warning,Severe%%20Thunderstorm%%20Warning,"
    "Flash%%20Flood%%20Warning,Extreme%%20Wind%%20Warning,Snow%%20Squall%%20Warning,Special%%20Marine%%20Warning", st);
  JsonDocument f; JsonObject p = f["properties"].to<JsonObject>();
  for (const char* k : {"id", "event", "expires", "ends"}) p[k] = true;
  p["parameters"]["VTEC"] = true; p["parameters"]["tornadoDamageThreat"] = true; p["parameters"]["flashFloodDamageThreat"] = true;
  f["geometry"] = true;
  SbwSet* t = nullptr;
  bool ok = httpGet(url, [&](Stream& s, int) {
    t = new SbwSet();
    return streamArray(s, "\"features\"", f, [&](JsonObject o) {
      JsonObject pr = o["properties"];
      const char* ph = sbwPhen(pr["event"] | ""); if (!ph) return true;
      if (o["geometry"].isNull()) return true;                           // zone-based, no polygon to draw
      Sbw w{}; strlcpy(w.ph, ph, 3); w.sig = 'W';
      char key[32]; vtecKey(pr["parameters"]["VTEC"][0] | "", key, sizeof(key));
      w.id = key[0] ? fnv(key) : fnv(pr["id"] | ph);                     // same identity as the alerts job: one acknowledge covers both
      const char* td = pr["parameters"]["tornadoDamageThreat"][0] | ""; const char* fd = pr["parameters"]["flashFloodDamageThreat"][0] | "";
      w.emergency = !strcmp(td, "CATASTROPHIC") || !strcmp(fd, "CATASTROPHIC"); w.pds = !strcmp(td, "CONSIDERABLE");
      w.expires = parseIso(pr["ends"] | (pr["expires"] | ""));
      copyRing(o["geometry"], w.poly, w.npts, SBW_PTS);
      if (w.npts < 3) return true;
      w.distMi = distToPolyMi(w.poly, w.npts, L.lat, L.lon, &w.brg);
      if (w.distMi > SBW_RANGE_MI) return true;
      if (t->n < MAX_SBW) t->w[t->n++] = w;
      else { int far = 0; for (int i = 1; i < t->n; i++) if (t->w[i].distMi > t->w[far].distMi) far = i; if (t->w[far].distMi > w.distMi) t->w[far] = w; }
      return true;
    });
  }, &g_jobCode[J_SBW], "application/geo+json");
  if (ok && t) { t->ok = true; t->updated = nowUtc(); { DataLock l; SBW = *t; } bump(); }
  ok = ok && t; delete t; return ok;
}
static bool jobCells() {
  JsonDocument f; JsonObject p = f["properties"].to<JsonObject>();
  for (const char* k : {"storm_id", "tvs", "meso", "posh", "poh", "max_size", "max_dbz", "top", "drct", "sknt"}) p[k] = true;
  f["geometry"]["coordinates"] = true;
  Cells* t = nullptr; Loc L = g_fetchLoc;
  bool ok = httpGet("https://mesonet.agron.iastate.edu/geojson/nexrad_attr.geojson", [&](Stream& s, int) {
    t = new Cells();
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
  }, &g_jobCode[J_CELLS], nullptr, 700000, 60000);
  if (ok && t && !g_uiWantsNet) { t->ok = true; t->updated = nowUtc(); { DataLock l; CELLS = *t; } bump(); }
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
  // Open-Meteo "current" is a 15-minute analysis: current.time = start of the slot, interval = 900 s. Ask again
  // ~75 s after the next slot starts instead of on a fixed timer.
  { long ct = c["time"] | 0L; long ci = c["interval"] | 900L; if (ct > 1700000000L) g_srcNext[J_CURRENT] = (time_t)(ct + ci + 75); }
  CUR.h0 = h["time"][0] | 0; CUR.hn = 0;
  for (int i = 0; i < 24 && i < (int)h["time"].size(); i++) { CUR.hT[i] = h["temperature_2m"][i] | 0.f; CUR.hPop[i] = h["precipitation_probability"][i] | 0; CUR.hCape[i] = h["cape"][i] | 0.f; CUR.hn++; }
  CUR.ok = true; CUR.updated = nowUtc(); bump();
  return true;
}
// Pollen from Open-Meteo is CAMS Europe only; in the US it returns null, so AQI is the fallback.
static bool jobAir() {
  char url[300];
  snprintf(url, sizeof(url), "https://air-quality-api.open-meteo.com/v1/air-quality?latitude=%.4f&longitude=%.4f"
    "&current=us_aqi,pm2_5,ozone,grass_pollen,ragweed_pollen,birch_pollen,alder_pollen&timezone=UTC&timeformat=unixtime", g_fetchLoc.lat, g_fetchLoc.lon);
  JsonDocument d;
  bool ok = httpGet(url, [&](Stream& s, int) { return !deserializeJson(d, s); }, &g_jobCode[J_AIR]);
  if (!ok) return false;
  JsonObject c = d["current"];
  { long ct = c["time"] | 0L; long ci = c["interval"] | 3600L; if (ct > 1700000000L) g_srcNext[J_AIR] = (time_t)(ct + ci + 120); }   // hourly values
  DataLock l;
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
    s.setTimeout(1500); x.reserve(4100); char buf[256];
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
    }, &g_jobCode[J_TLE], nullptr, 3000000, 150000) && !g_uiWantsNet && nc > 0;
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
// One request normally covers both cards: the next 10 SpaceX launches, scanned for a Starship. Only if none is in
// those 10 is a second, Starship-only request made. A failed Starship request is shown as an error, never as
// "no Starship on the manifest" (update 7 said "none" whenever the second request failed, e.g. LL2's 15/hour limit).
static bool jobLaunch() {
  JsonDocument f; f["results"][0]["name"] = true; f["results"][0]["net"] = true; f["results"][0]["status"]["abbrev"] = true;
  auto fill = [](Launch& x, JsonObject o) { strlcpy(x.name, o["name"] | "", sizeof(x.name)); x.net = parseIso(o["net"] | ""); strlcpy(x.status, o["status"]["abbrev"] | "", sizeof(x.status)); };
  auto isShip = [](JsonObject o) { const char* n = o["name"] | ""; return !strncmp(n, "Starship", 8) || strstr(n, "Starship Flight"); };
  Launches* t = new Launches(); { DataLock l; *t = LL; }
  bool ok, shipDone = false;
  {
    JsonDocument d;
    ok = getJson("https://ll.thespacedevs.com/2.3.0/launches/upcoming/?limit=10&lsp__name=SpaceX&mode=list&hide_recent_previous=true", d, J_LAUNCH, &f);
    if (ok) {
      t->n = 0;
      for (JsonObject o : d["results"].as<JsonArray>()) {
        if (t->n < MAX_LAUNCH) fill(t->l[t->n++], o);
        if (!shipDone && isShip(o)) { fill(t->ship, o); t->shipOk = true; shipDone = true; }
      }
      t->ok = true; t->updated = nowUtc();
    }
  }
  if (ok && !shipDone) {
    vTaskDelay(pdMS_TO_TICKS(500));
    JsonDocument d2; int code = 0;
    bool ok2 = httpGet("https://ll.thespacedevs.com/2.3.0/launches/upcoming/?limit=3&search=Starship&mode=list&hide_recent_previous=true", [&](Stream& s, int) {
      return !deserializeJson(d2, s, DeserializationOption::Filter(f)); }, &code);
    if (ok2) {
      t->shipOk = false;
      for (JsonObject o : d2["results"].as<JsonArray>()) if (isShip(o)) { fill(t->ship, o); t->shipOk = true; break; }
      t->shipErr = 0; shipDone = true;
    } else { t->shipErr = code ? code : -1; g_jobCode[J_LAUNCH] = code; }
  }
  if (shipDone) t->shipErr = 0;
  t->shipChecked = shipDone || t->shipChecked;
  Serial.printf("[launch] spacex=%d ship=%s err=%d\n", t->n, t->shipOk ? t->ship.name : (shipDone ? "none listed" : "?"), t->shipErr);
  { DataLock l; LL = *t; } delete t;
  bump(); return ok && shipDone;
}

// ---------------------------------------------------------------- Grok Bot ask + ntfy reply
// The reply goes through a small ASCII fold first: the display fonts only have ASCII, and a UTF-8 sequence
// cut in half by the word wrapper used to draw garbage. Quotes/dashes/ellipsis become ASCII, everything
// else non-ASCII (emoji, degree sign) is dropped; markdown ** and # are removed; CR is ignored.
static void grokClean(const char* in, char* out, size_t cap) {
  size_t o = 0; int nl = 0;
  auto put = [&](char c) { if (o + 1 < cap) out[o++] = c; };
  for (const unsigned char* p = (const unsigned char*)in; *p && o + 1 < cap;) {
    unsigned char c = *p;
    if (c < 0x80) {
      p++;
      if (c == '\r') continue;
      if (c == '\t') c = ' ';
      if (c == '*' || c == '#' || c == '`') continue;
      if (c == '\n') { if (++nl > 2) continue; put('\n'); continue; }
      if (c < 0x20) continue;
      nl = 0; put((char)c); continue;
    }
    int len = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
    for (int k = 1; k < len; k++) if (!p[k]) { len = k; break; }
    if (len == 3 && c == 0xE2 && p[1] == 0x80) {
      unsigned char d = p[2];
      if (d == 0x98 || d == 0x99) put('\''); else if (d == 0x9C || d == 0x9D) put('"');
      else if (d == 0x93 || d == 0x94) put('-'); else if (d == 0xA6) { put('.'); put('.'); put('.'); } else if (d == 0xA2) put('*');
    } else if (len == 2 && c == 0xC2 && p[1] == 0xA0) put(' ');
    p += len; nl = 0;
  }
  out[o] = 0;
}
bool grokAsk(const char* text) {
  if (!strncmp(GROKBOT_SENDER_KEY, "PASTE_", 6)) { DataLock l; GROK.state = 4; strlcpy(GROK.reply, "Add GROKBOT_SENDER_KEY to include/secrets.h and re-flash.", sizeof(GROK.reply)); bump(); return false; }
  { DataLock l; strlcpy(g_grokPending, text, sizeof(g_grokPending)); GROK.state = 1; GROK.reply[0] = 0; strlcpy(GROK.asked, text, sizeof(GROK.asked)); }
  g_grokHasPending = true; bump(); return true;
}
static void grokSend() {
  static char text[600]; { DataLock l; strlcpy(text, g_grokPending, sizeof(text)); } g_grokHasPending = false;
  netPulse("grok-post");
  TlsGuard tg; if (!tg.ok || !tlsWaitHeap(TLS_NEED_FREE, 4000)) { DataLock l; GROK.state = 4; strlcpy(GROK.reply, "Low memory, try again in a moment.", sizeof(GROK.reply)); bump(); return; }
  int code = -1; uint32_t t0 = millis(), d0 = heapFree8();
  {
    WiFiClientSecure c; c.setCACertBundle(rootca_crt_bundle); c.setTimeout(20);
    HTTPClient h; h.setUserAgent(USER_AGENT); h.useHTTP10(true); h.setReuse(false); h.setTimeout(20000); h.setConnectTimeout(10000);
    if (h.begin(c, GROK_WEBHOOK)) {
      h.addHeader("Content-Type", "application/json");
      h.addHeader("Authorization", String("Bearer ") + GROKBOT_SENDER_KEY);
      h.addHeader("Connection", "close");
      String body; { JsonDocument d; d["bot"] = GROK_BOT_ID; d["text"] = text; d["device"] = DEVICE_NAME; serializeJson(d, body); }
      netPulse("grok-send");
      code = h.POST(body);
      netPulse("grok-resp");
      // Read (and throw away) at most 1 KB of the webhook's answer, with a deadline, before closing.
      if (code > 0) { WiFiClient* st = h.getStreamPtr(); if (st) { NetStream ns(*st, h.getSize(), 1024, 5000); char junk[128]; while (ns.readBytes(junk, sizeof(junk))) {} } }
      h.end();
    }
    c.stop();
  }
  Serial.printf("[grok] webhook code=%d %lums dram %u -> %u/%u\n", code, millis() - t0, d0, heapFree8(), heapMax8());
  DataLock l;
  if (code >= 200 && code < 300) { GROK.state = 2; GROK.at = nowUtc(); g_grokSince = nowUtc() - 5; }
  else { GROK.state = 4; snprintf(GROK.reply, sizeof(GROK.reply), "Webhook error %d. Check the sender key and WiFi.", code); }
  bump();
}
// Waiting for the reply: ONE streaming ntfy subscription (a ~50 s window, then other jobs get a turn) instead of a
// fresh TLS handshake every 3 s. Update 7 polled ntfy.sh every 3 s with no end; each poll is a 4-certificate P-384
// handshake, ~60 a minute, which is what most likely exhausted/fragmented the heap after a send.
static bool jobNtfy() {
  if (!strncmp(NTFY_TOPIC, "PASTE_", 6)) return false;
  { DataLock l; if (GROK.state == 2 && GROK.at && nowUtc() - GROK.at > GROK_REPLY_WAIT_S) {
      GROK.state = 4; snprintf(GROK.reply, sizeof(GROK.reply), "No reply after %d minutes. The question was delivered; ask again or check the Grok Bot routine.", GROK_REPLY_WAIT_S / 60); bump(); return true; } }
  char url[160]; snprintf(url, sizeof(url), "%s/%s/json?since=%ld", NTFY_SERVER, NTFY_TOPIC, (long)g_grokSince);
  JsonDocument f; f["time"] = true; f["event"] = true; f["title"] = true; f["message"] = true;
  static char clean[sizeof(GROK.reply)];
  bool got = false;
  g_abortOnUi = true;
  bool ok = httpGet(url, [&](Stream& s, int) {
    s.setTimeout(50000);          // ntfy sends a keepalive event every 45 s
    for (;;) {
      JsonDocument d; DeserializationError e = deserializeJson(d, s, DeserializationOption::Filter(f));
      if (e) break;
      netPulse("ntfy-event");
      const char* ev = d["event"] | "";
      if (strcmp(ev, "message")) continue;                       // open / keepalive
      long t = d["time"] | 0L; if (t >= g_grokSince) g_grokSince = t + 1;
      if (strcmp(d["title"] | "", GROK_BOT_ID)) continue;
      const char* m = d["message"] | "";
      grokClean(m, clean, sizeof(clean));
      if (!clean[0]) strlcpy(clean, "(empty reply)", sizeof(clean));
      Serial.printf("[grok] reply %u bytes (%u after cleanup)\n", (unsigned)strlen(m), (unsigned)strlen(clean));
      { DataLock l; strlcpy(GROK.reply, clean, sizeof(GROK.reply)); GROK.state = 3; GROK.at = nowUtc(); }
      bump(); got = true; return true;
    }
    return true;
  }, &g_jobCode[J_NTFY], nullptr, 60000, 52000);
  g_abortOnUi = false;
  return ok || got;
}

// ---------------------------------------------------------------- scheduler
// Poll each source on its own update cycle (see config.h IV_* for the measured cadences). interval() is the normal gap;
// after a success nextDue() moves it to "just after the source's next update" when the source says when that is
// (Open-Meteo current.time + interval) and never earlier than the server's own Cache-Control/Expires freshness.
static bool stormNear() {
  DataLock l; for (int i = 0; i < AL.n; i++) if (AL.a[i].level >= 2) return true;
  for (int i = 0; i < SBW.n; i++) if (SBW.w[i].distMi < 100) return true;
  return false;
}
static int interval(int j) {
  switch (j) {
    case J_ALERTS: return stormNear() ? IV_ALERTS_ACTIVE : IV_ALERTS;
    case J_SBW: return stormNear() ? IV_SBW_ACTIVE : IV_SBW;
    case J_CELLS: return (stormNear() || g_pageVisible == PAGE_RADAR || g_pageVisible == PAGE_VECTOR) ? IV_CELLS : IV_CELLS_IDLE;
    case J_POINTS: { DataLock l; return (FC.fcUrl[0] && distMi(g_fetchLoc.lat, g_fetchLoc.lon, FC.ptLat, FC.ptLon) < 5) ? 1 << 30 : 0; }
    case J_FORECAST: return IV_FORECAST;
    case J_CURRENT: return IV_CURRENT;
    case J_AIR: return IV_AIR;
    case J_SPACE: return IV_SPACE;
    case J_HAMQSL: return IV_HAMQSL;
    case J_DONKI: return IV_DONKI;
    case J_QUAKES: return g_pageVisible == PAGE_QUAKES ? IV_QUAKES_PAGE : IV_QUAKES;
    case J_TLE: return IV_TLE;
    case J_PASSES: return g_pageVisible == PAGE_SKY ? 60 : IV_PASSES;
    case J_LAUNCH: { DataLock l; long dt = LL.n ? (long)(LL.l[0].net - nowUtc()) : 1L << 30; return dt > -1800 && dt < 3 * 3600 ? IV_LAUNCH_SOON : IV_LAUNCH; }
    case J_NTFY: { DataLock l; return GROK.state == 2 ? IV_NTFY_WAIT : 1 << 30; }
  }
  return 3600;
}
static time_t nextDue(int j, bool ok, time_t now) {
  int iv = interval(j);
  if (iv >= (1 << 30)) return now + 86400;           // on-demand jobs (points, idle ntfy): never overflow a 32-bit time_t
  if (!ok) {
    if (g_jobCode[j] == 429) return now + 3600;                       // rate limited (LL2: 15/hour): back off an hour
    int retry = (j == J_DONKI || j == J_TLE || j == J_LAUNCH) ? 900 : 120;
    return now + constrain(iv, 30, retry);
  }
  time_t due = now + iv;
  if (g_srcNext[j]) {                       // the source told us when it next updates
    time_t s = g_srcNext[j]; g_srcNext[j] = 0;
    due = s > now + 30 ? s : now + 180;     // already past = the source is running late: look again in 3 min
    if (due > now + 2 * iv) due = now + 2 * iv;
  }
  if (g_jobFresh > 0 && j != J_NTFY && j != J_ALERTS && j != J_SBW) {   // never ask again while the server says it can't have changed
    time_t f = now + min(g_jobFresh + 60, 4 * iv); if (f > due) due = f;
  }
  return due;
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
      g_stage = "idle";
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
    if (pick < 0 || g_uiWantsNet) { g_stage = "idle"; vTaskDelay(pdMS_TO_TICKS(250)); continue; }
    if (!tlsHeapOk((pick == J_CELLS || pick == J_NTFY) ? TLS_NEED_FREE_BIG : TLS_NEED_FREE)) {
      // Not enough real DRAM to survive a handshake right now. Do not block the other jobs behind this one:
      // push it back 30 s and let the heap settle.
      Serial.printf("[job] %-8s deferred, dram=%u/%u need=%u\n", JOB_NAMES[pick], heapFree8(), heapMax8(), (pick == J_CELLS || pick == J_NTFY) ? TLS_NEED_FREE_BIG : TLS_NEED_FREE);
      g_kick[pick] = false; g_jobLast[pick] = now; g_jobDue[pick] = now + 30;
      vTaskDelay(pdMS_TO_TICKS(500)); continue;
    }
    if (!netLock(100)) { vTaskDelay(pdMS_TO_TICKS(100)); continue; }
    g_kick[pick] = false;
    uint32_t t0 = millis();
    Serial.printf("[job] %-8s start  dram=%u/%u int=%u/%u\n", JOB_NAMES[pick], heapFree8(), heapMax8(), ESP.getFreeHeap(), ESP.getMaxAllocHeap());
    heapJobBegin(); g_jobFresh = -1; g_srcNext[pick] = 0;
    bool ok = false; g_jobName = JOB_NAMES[pick]; netPulse("job-start");
    try { ok = runJob(pick); }
    catch (...) {            // e.g. std::bad_alloc: drop this fetch, keep the firmware running (RAII releases locks)
      const std::type_info* ti = abi::__cxa_current_exception_type();
      Serial.printf("[job] %s threw %s\n", JOB_NAMES[pick], ti ? ti->name() : "?");
    }
    netUnlock(); netPulse("idle");
    now = timeValid() ? nowUtc() : millis() / 1000;
    g_jobLast[pick] = now;
    g_jobDue[pick] = nextDue(pick, ok, now);
    Serial.printf("[job] %-8s %s %lums next=+%lds fresh=%d dram=%u/%u jobmin=%u bootmin=%u intmin=%u stack=%u\n", JOB_NAMES[pick], ok ? "ok  " : "FAIL", millis() - t0, (long)(g_jobDue[pick] - now), (int)g_jobFresh, heapFree8(), heapMax8(), heapJobMin(),
      (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT), ESP.getMinFreeHeap(), (unsigned)uxTaskGetStackHighWaterMark(nullptr));
    vTaskDelay(pdMS_TO_TICKS(400));      // let lwIP/mbedTLS hand the previous session's buffers back before the next handshake
  }
}

void dataInit() { if (!g_dataMutex) { g_dataMutex = xSemaphoreCreateMutex(); g_netMutex = xSemaphoreCreateMutex(); g_tlsMutex = xSemaphoreCreateMutex(); } }
void netBegin() {
  dataInit();
  WiFi.mode(WIFI_STA); WiFi.setHostname("cyd-weather"); WiFi.setAutoReconnect(true);
  configTzTime(TZ_POSIX, "pool.ntp.org", "time.nist.gov");
  // Core 1 (with the UI loop), priority 1. On core 0 a CPU-bound net task starves IDLE0: FreeRTOS' idle task yields to any
  // other ready priority-0 task BEFORE it runs the idle hook that feeds the task watchdog, and at priority 1 it never runs at
  // all. Core 0 is left to WiFi/lwIP, so a long TLS handshake or parse can no longer trip the watchdog. A stall is reported
  // by the [stall] monitor below instead. 12 KB stack: measured peak ~7 KB.
  static esp_timer_handle_t stall = nullptr; esp_timer_create_args_t sa = {}; sa.callback = stallTick; sa.name = "netstall";
  if (!stall && esp_timer_create(&sa, &stall) == ESP_OK) esp_timer_start_periodic(stall, 1000000);
  xTaskCreatePinnedToCore(netTask, "net", 12288, nullptr, 1, &g_netTask, 1);
}
