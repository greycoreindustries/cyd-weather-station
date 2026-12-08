// Streaming baseline-JPEG decoder using the TJpgDec copy in the ESP32 ROM.
// Decodes straight from an HTTPS stream or an SD file in 8/16-px MCU blocks,
// so even an 800x800 aurora image needs only ~4 KB of work RAM.
#include "app.h"
#include <SD.h>
extern "C" {
#include "esp32/rom/tjpgd.h"
}

struct JCtx { Stream* s; int left; JpegOpts o; int ox, oy; uint16_t line[16 * 16]; bool abort; uint32_t lastData; };

static UINT jin(JDEC* jd, BYTE* buf, UINT n) {
  JCtx* c = (JCtx*)jd->device;
  UINT got = 0;
  if (c->left >= 0 && (int)n > c->left) n = c->left;     // never wait for bytes past the end
  while (got < n) {
    int a = c->s->available();
    if (a <= 0) {
      if (c->s->peek() < 0) { if (millis() - c->lastData > (c->left >= 0 ? 8000u : 2500u)) break; delay(2); continue; }
      a = 1;
    }
    int want = min<int>(n - got, a);
    int r = buf ? c->s->readBytes(buf + got, want) : 0;
    if (!buf) { for (int i = 0; i < want; i++) if (c->s->read() < 0) break; r = want; }
    if (r <= 0) break;
    got += r; c->lastData = millis();
  }
  if (c->left >= 0) c->left -= got;
  return got;
}

static UINT jout(JDEC* jd, void* bmp, JRECT* r) {
  JCtx* c = (JCtx*)jd->device;
  int w = r->right - r->left + 1, h = r->bottom - r->top + 1;
  const JpegOpts& o = c->o;
  const int u = o.up > 1 ? o.up : 1;
  int x = c->ox + r->left * u, y = c->oy + (r->top - c->o.cropTop) * u;
  if (y >= o.clipY + o.clipH) return 0;              // below the box: stop decoding early
  if (y + h * u <= o.clipY || x >= o.clipX + o.clipW || x + w * u <= o.clipX) return 1;
  const uint8_t* p = (const uint8_t*)bmp;
  if (u > 1) {                                       // over-zoomed map tile: every pixel becomes a u x u square
    static uint16_t row[16 * 8];
    int cx0 = max(x, o.clipX), cx1 = min(x + w * u, o.clipX + o.clipW);
    for (int yy = 0; yy < h; yy++, p += 3 * w) {
      for (int xx = 0; xx < w; xx++) { uint16_t col = lgfx::color565(p[3 * xx], p[3 * xx + 1], p[3 * xx + 2]); for (int k = 0; k < u; k++) row[xx * u + k] = col; }
      for (int k = 0; k < u; k++) { int sy = y + yy * u + k; if (sy < o.clipY || sy >= o.clipY + o.clipH) continue;
        tft.pushImage(cx0, sy, cx1 - cx0, 1, (const lgfx::rgb565_t*)&row[cx0 - x]); }
    }
    return 1;
  }
  if (!o.keyBlack) {
    for (int i = 0; i < w * h; i++, p += 3) c->line[i] = lgfx::color565(p[0], p[1], p[2]);
    // clip
    int cx0 = max(x, o.clipX), cy0 = max(y, o.clipY), cx1 = min(x + w, o.clipX + o.clipW), cy1 = min(y + h, o.clipY + o.clipH);
    if (cx0 == x && cy0 == y && cx1 == x + w && cy1 == y + h) tft.pushImage(x, y, w, h, (const lgfx::rgb565_t*)c->line);
    else for (int yy = cy0; yy < cy1; yy++) tft.pushImage(cx0, yy, cx1 - cx0, 1, (const lgfx::rgb565_t*)&c->line[(yy - y) * w + (cx0 - x)]);
  } else {
    // radar overlay: draw only pixels that are not (near) black
    for (int yy = 0; yy < h; yy++) {
      int sy = y + yy; if (sy < o.clipY || sy >= o.clipY + o.clipH) { p += 3 * w; continue; }
      int run = -1;
      for (int xx = 0; xx <= w; xx++) {
        bool on = false; uint16_t col = 0;
        if (xx < w) { const uint8_t* q = p + 3 * xx; int sx = x + xx; on = sx >= o.clipX && sx < o.clipX + o.clipW && (q[0] > o.keyThresh || q[1] > o.keyThresh || q[2] > o.keyThresh); col = lgfx::color565(q[0], q[1], q[2]); }
        if (on) { if (run < 0) run = xx; c->line[xx] = col; }
        else if (run >= 0) { tft.pushImage(x + run, sy, xx - run, 1, (const lgfx::rgb565_t*)&c->line[run]); run = -1; }
      }
      p += 3 * w;
    }
  }
  return 1;
}

bool jpegDrawStream(Stream& s, int len, const JpegOpts& o) {
  const size_t POOL = 3900;
  void* pool = malloc(POOL); if (!pool) return false;
  JCtx* c = new JCtx(); c->s = &s; c->left = len; c->o = o; c->lastData = millis();
  JDEC jd; bool ok = false;
  JRESULT r = jd_prepare(&jd, jin, pool, POOL, c);
  if (r == JDR_OK) {
    int maxW = o.maxW, scale = 0;
    while (scale < 3 && (int)(jd.width >> scale) > maxW) scale++;
    int w = jd.width >> scale, h = jd.height >> scale;
    int bw = o.boxW ? o.boxW : o.clipW, bh = o.boxH ? o.boxH : o.clipH;
    c->ox = o.center ? o.x + (bw - w) / 2 : o.x;
    c->oy = o.center ? o.y + max(0, (bh - (h - 2 * o.cropTop)) / 2) : o.y;
    tft.startWrite();
    r = jd_decomp(&jd, jout, scale);
    tft.endWrite();
    ok = r == JDR_OK || r == JDR_INTR;
  } else Serial.printf("[jpeg] prepare failed %d\n", r);
  delete c; free(pool);
  return ok;
}

bool jpegDrawFile(const char* path, const JpegOpts& o) {
  if (!g_sdOk) return false;
  File f = SD.open(path); if (!f) return false;
  bool ok = jpegDrawStream(f, f.size(), o); f.close(); return ok;
}

// Download (to SD when present, so re-visits are instant) and draw.
bool imageShow(const char* url, const char* cacheName, const JpegOpts& o, bool force, int maxAge) {
  char path[64]; snprintf(path, sizeof(path), "/cyd/cache/%s.jpg", cacheName ? cacheName : "img");
  if (g_sdOk && cacheName && !force) { time_t age = sdFileAge(path); if (age >= 0 && age < maxAge && jpegDrawFile(path, o)) return true; }
  if (!wifiUp()) return g_sdOk && cacheName && jpegDrawFile(path, o);   // stale is better than nothing
  g_uiWantsNet = true;
  bool locked = netLock(25000);
  g_uiWantsNet = false;
  if (!locked) return false;
  bool ok;
  if (g_sdOk && cacheName) {
    ok = httpGet(url, [&](Stream& s, int len) {
      return sdWriteFile(path, [&](Stream& f, int) {
        uint8_t buf[1024]; int total = 0; uint32_t last = millis();
        while (len < 0 || total < len) {
          int a = s.available();
          if (a <= 0) { if (s.peek() < 0 && millis() - last > 5000) break; if (len < 0 && !s.available() && s.peek() < 0 && total > 0 && millis() - last > 1500) break; delay(2); continue; }
          int r = s.readBytes(buf, min(a, (int)sizeof(buf))); if (r <= 0) break;
          f.write(buf, r); total += r; last = millis();
        }
        return total > 200 && (len < 0 || total == len);
      });
    });
    netUnlock();
    if (ok) ok = jpegDrawFile(path, o);
  } else {
    ok = httpGet(url, [&](Stream& s, int len) { return jpegDrawStream(s, len, o); });
    netUnlock();
  }
  return ok;
}
