// Small animated Grok Bot face widget (Grok page + keyboard header).
//
// Credit: the motion style (spring-driven morphs, squash & stretch, loading dots, comet trail, notification dot)
// is inspired by Benji Taylor's animation work, see anim.h:
//   https://github.com/benjitaylor
//   https://x.com/benjitaylor/status/2093784094060736634
//   https://benji.org
// No code from him is used; this is our own implementation of the style (port of the Desk Buddy's face.cpp renderer).
//
// Rendering: the face is rasterised by hand (coverage anti-aliasing, like the Desk Buddy) into a small RGB565 strip
// buffer, size x ceil(size/4) pixels (2.6 KB for the 72 px Grok-page face), and each of the 4 strips is pushed to the
// panel in turn. A frame is therefore always complete when it reaches the glass (no flicker, no full-screen redraw)
// and no big sprite is ever allocated. Everything is allocated in gfBegin() and freed in gfEnd().
// All geometry is computed in the Desk Buddy's 240 px space and scaled by K = size / 256.
#include "grokface.h"
#include "ui.h"
#include "anim.h"
#include <esp_system.h>

static inline float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }
static inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }
static uint32_t colScale(uint32_t c, float k) {
  k = clampf(k, 0, 1);
  uint8_t r = ((c >> 16) & 0xFF) * k, g = ((c >> 8) & 0xFF) * k, b = (c & 0xFF) * k;
  return ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
}
static uint32_t colLerp(uint32_t a, uint32_t b, float t) {
  t = clampf(t, 0, 1);
  auto ch = [&](int sh) { return (uint32_t)lerpf((a >> sh) & 0xFF, (b >> sh) & 0xFF, t) & 0xFF; };
  return (ch(16) << 16) | (ch(8) << 8) | ch(0);
}
static uint32_t colDesat(uint32_t c, float t) {
  t = clampf(t, 0, 1);
  uint8_t r = (c >> 16) & 0xFF, g = (c >> 8) & 0xFF, b = c & 0xFF;
  uint8_t m = (uint8_t)((r * 77 + g * 150 + b * 29) >> 8);
  return colLerp(c, ((uint32_t)m << 16) | ((uint32_t)m << 8) | m, t);
}
static inline uint16_t c565(uint32_t c) { return lgfx::color565((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF); }

// ------------------------------------------------------------------ rasteriser
struct Rz { uint16_t* b; int W, H, y0; };       // strip buffer W x H holding widget rows y0 .. y0+H-1

static inline uint16_t mix565(uint16_t d, uint16_t s, int a) {      // a = 0..255 weight of s
  int dr = (d >> 11) & 31, dg = (d >> 5) & 63, db = d & 31, sr = (s >> 11) & 31, sg = (s >> 5) & 63, sb = s & 31, ia = 255 - a;
  return (uint16_t)((((dr * ia + sr * a) / 255) << 11) | (((dg * ia + sg * a) / 255) << 5) | ((db * ia + sb * a) / 255));
}
// Fill every pixel of the bounding box whose coverage cov(px, py) (0..1, sampled at the pixel centre) is > 0.
template <class F> static inline void shape(const Rz& z, float x0, float y0, float x1, float y1, uint16_t col, F cov) {
  int xa = (int)floorf(x0), xb = (int)ceilf(x1), ya = (int)floorf(y0), yb = (int)ceilf(y1);
  if (xa < 0) xa = 0;
  if (xb > z.W - 1) xb = z.W - 1;
  if (ya < z.y0) ya = z.y0;
  if (yb > z.y0 + z.H - 1) yb = z.y0 + z.H - 1;
  for (int y = ya; y <= yb; y++) {
    uint16_t* row = z.b + (y - z.y0) * z.W; const float py = y + 0.5f;
    for (int x = xa; x <= xb; x++) {
      float c = cov(x + 0.5f, py);
      if (c < 0.004f) continue;
      if (c >= 0.997f) row[x] = col; else row[x] = mix565(row[x], col, (int)(c * 255.0f + 0.5f));
    }
  }
}
static void circle(const Rz& z, float cx, float cy, float R, uint32_t rgb) {
  if (R <= 0.2f) return;
  const float inn = R > 0.5f ? (R - 0.5f) * (R - 0.5f) : -1.0f, out = (R + 0.5f) * (R + 0.5f);
  shape(z, cx - R - 1, cy - R - 1, cx + R + 1, cy + R + 1, c565(rgb), [&](float px, float py) {
    float dx = px - cx, dy = py - cy, d2 = dx * dx + dy * dy;
    if (d2 <= inn) return 1.0f;
    if (d2 >= out) return 0.0f;
    return clampf(R + 0.5f - sqrtf(d2), 0, 1);
  });
}
static void ring(const Rz& z, float cx, float cy, float r0, float r1, uint32_t rgb) {
  shape(z, cx - r1 - 1, cy - r1 - 1, cx + r1 + 1, cy + r1 + 1, c565(rgb), [&](float px, float py) {
    float d = sqrtf((px - cx) * (px - cx) + (py - cy) * (py - cy));
    return clampf(fminf(d - r0, r1 - d) + 0.5f, 0, 1);
  });
}
// Rotated ellipse (long axis a along ang, short axis b); coverage from the first-order distance estimate.
static void ellipse(const Rz& z, float cx, float cy, float a, float b, float ang, uint32_t rgb) {
  if (a <= 0.2f || b <= 0.2f) return;
  const float c = cosf(ang), s = sinf(ang), ia = 1.0f / (a * a), ib = 1.0f / (b * b);
  const float hx = sqrtf(a * a * c * c + b * b * s * s) + 1.5f, hy = sqrtf(a * a * s * s + b * b * c * c) + 1.5f;
  shape(z, cx - hx, cy - hy, cx + hx, cy + hy, c565(rgb), [&](float px, float py) {
    float dx = px - cx, dy = py - cy, u = dx * c + dy * s, v = -dx * s + dy * c;
    float g2 = u * u * ia + v * v * ib; if (g2 < 1e-6f) return 1.0f;
    float g = sqrtf(g2), gu = u * ia, gv = v * ib, grad = sqrtf(gu * gu + gv * gv) / g;
    return clampf(0.5f - (g - 1.0f) / grad, 0, 1);
  });
}
// Rounded pill (capsule), len = tip to tip.
static void capsule(const Rz& z, float cx, float cy, float len, float wid, float ang, uint32_t rgb) {
  const float rad = wid * 0.5f;
  if (rad < 0.3f || len < 0.3f) return;
  const float ext = fmaxf(0.0f, len * 0.5f - rad), ca = cosf(ang), sa = sinf(ang), ax = ca * ext, ay = sa * ext;
  const float x1 = cx - ax, y1 = cy - ay, vx = 2 * ax, vy = 2 * ay; float v2 = vx * vx + vy * vy; if (v2 < 1e-6f) v2 = 1e-6f;
  const float hw = fabsf(ax) + rad + 1.5f, hh = fabsf(ay) + rad + 1.5f;
  shape(z, cx - hw, cy - hh, cx + hw, cy + hh, c565(rgb), [&](float px, float py) {
    float t = clampf(((px - x1) * vx + (py - y1) * vy) / v2, 0, 1);
    float dx = px - (x1 + t * vx), dy = py - (y1 + t * vy);
    return clampf(rad + 0.5f - sqrtf(dx * dx + dy * dy), 0, 1);
  });
}
// Pill bent into an arc (happy ^ ^ / sad eyes): same wedge-distance test as the Desk Buddy.
static void bentCapsule(const Rz& z, float cx, float cy, float len, float wid, float ang, float bend, uint32_t rgb) {
  const float h = fabsf(bend), rad = wid * 0.5f, arcLen = len - wid;
  if (h < 0.04f || arcLen < 0.5f) { capsule(z, cx, cy, len, wid, ang, rgb); return; }
  const float Ra = arcLen / (2.0f * h), sg = bend > 0 ? 1.0f : -1.0f;
  const float nx = -sinf(ang) * sg, ny = cosf(ang) * sg, Cx = cx + nx * Ra, Cy = cy + ny * Ra, ux = -nx, uy = -ny;
  const float ch = cosf(h), sh = sinf(h);
  const float pxu = ux * ch - uy * sh, pyu = ux * sh + uy * ch, mxu = ux * ch + uy * sh, myu = -ux * sh + uy * ch;
  float minx = 1e9f, maxx = -1e9f, miny = 1e9f, maxy = -1e9f;
  for (int i = -2; i <= 2; i++) {
    float a = h * i * 0.5f, ca = cosf(a), sa = sinf(a), qx = Cx + Ra * (ux * ca - uy * sa), qy = Cy + Ra * (ux * sa + uy * ca);
    minx = fminf(minx, qx); maxx = fmaxf(maxx, qx); miny = fminf(miny, qy); maxy = fmaxf(maxy, qy);
  }
  const float pad = rad + 1.5f;
  const float ex1 = Cx + Ra * pxu, ey1 = Cy + Ra * pyu, ex2 = Cx + Ra * mxu, ey2 = Cy + Ra * myu;
  const float rin = Ra - rad - 1.0f, rout = Ra + rad + 1.0f, rin2 = rin > 0 ? rin * rin : -1.0f, rout2 = rout * rout, tip2 = (rad + 1.0f) * (rad + 1.0f);
  shape(z, minx - pad, miny - pad, maxx + pad, maxy + pad, c565(rgb), [&](float px, float py) {
    float qx = px - Cx, qy = py - Cy, d;
    if ((mxu * qy - myu * qx >= 0) && (qx * pyu - qy * pxu >= 0)) {
      float r2 = qx * qx + qy * qy; if (r2 > rout2 || r2 < rin2) return 0.0f;
      d = fabsf(sqrtf(r2) - Ra);
    } else {
      float d1 = (px - ex1) * (px - ex1) + (py - ey1) * (py - ey1), d2 = (px - ex2) * (px - ex2) + (py - ey2) * (py - ey2), m = d1 < d2 ? d1 : d2;
      if (m > tip2) return 0.0f;
      d = sqrtf(m);
    }
    return clampf(rad + 0.5f - d, 0, 1);
  });
}

// ------------------------------------------------------------------ one frame
struct Fr { float t, eyeOpen, widen, lookX, lookY, listen, level, sleep, bounce; Pose pose; };
static const uint32_t GROK_BLUE = 0x2B91FF, GROK_ACCENT = 0xB3DEFF;
static const float DK = 1.6f;          // loading dots / halo / notification are drawn this much bigger than a pure scale
                                       // (at 72 px a scaled 7 px dot would be 2 px wide)

static void drawFace(const Rz& z, const Fr& f, float K, float c0, uint16_t bg565, uint32_t bgRgb) {
  const Pose& pz = f.pose;
  const float breath = 2.4f * sinf(f.t * 1.55f) * pz.scale, pulse = f.listen * (3.0f + 7.0f * f.level);
  const float R240 = ANIM_BALL_R * pz.scale + breath + pulse, R = R240 * K;
  const float bx = c0 + pz.ox * K, by = c0 + pz.oy * K;
  const uint32_t ballC = colScale(colDesat(GROK_BLUE, 0.78f * f.sleep), 1.0f - 0.42f * f.sleep);
  // comet trail, oldest first
  for (int i = (int)pz.trailN - 1; i >= 0; i--) {
    float u = pz.trailN > 1 ? (float)i / (pz.trailN - 1) : 0.0f;
    uint32_t tc = u < 0.5f ? colLerp(0x39E6FF, 0x2B91FF, u * 2.0f) : colLerp(0x2B91FF, 0xD23CFF, (u - 0.5f) * 2.0f);
    float a = pz.trail[i].a;
    circle(z, c0 + pz.trail[i].x * K, c0 + pz.trail[i].y * K, fmaxf(1.6f, R240 * (0.40f + 0.50f * a) * K), colScale(tc, 0.20f + 0.65f * a));
  }
  if (pz.dotsOn && pz.dotMode == 1) {                                   // swirl-in
    for (int i = 0; i < 3; i++) { float a = pz.swirlA + i * 2.0943951f;
      circle(z, bx + cosf(a) * pz.swirlR * K, by + sinf(a) * pz.swirlR * K, (ANIM_DOT_RS + 1.5f) * K * DK, ballC); }
  } else if (pz.dotsOn) {                                               // loading dots
    for (int i = 0; i < 3; i++) {
      float bump = animDotBump(pz.dotsT, i);
      float r = ((i == 1 ? ANIM_DOT_RC : ANIM_DOT_RS) + 3.0f * bump) * K * DK;
      float bright = (i == 1 ? 0.78f : 0.45f) + (i == 1 ? 0.22f : 0.40f) * bump;
      circle(z, bx + (i - 1) * ANIM_DOT_GAP * K * DK * pz.dotSpread, by - 5.0f * bump * K * DK, r, colScale(ballC, bright));
    }
  } else {
    const float sa = pz.stretchAng, cs = cosf(sa), sn = sinf(sa);
    const bool sq = fabsf(pz.stretch - 1.0f) >= 0.004f;
    if (!sq) circle(z, bx, by, R, ballC); else ellipse(z, bx, by, R * pz.stretch, R / pz.stretch, sa, ballC);
    if (R240 > 18.0f) {                                                 // soft top-left highlight, fixed in screen space
      float hx = -0.40f * R, hy = -0.45f * R, hr = 0.16f * R;
      if (sq) { float u = hx * cs + hy * sn, v = -hx * sn + hy * cs; u *= pz.stretch; v /= pz.stretch; hx = u * cs - v * sn; hy = u * sn + v * cs; }
      circle(z, bx + hx, by + hy, hr, colLerp(ballC, 0xD8EEFF, 0.10f));
    }
    if (f.listen > 0.01f) {                                             // attentive halo
      float th = (2.5f + f.level * 7.0f + 1.2f * sinf(f.t * 6)) * K * DK;
      ring(z, bx, by, R + 1.0f, R + 1.0f + th, colScale(GROK_ACCENT, f.listen * (0.45f + 0.50f * f.level)));
    }
    const float open = clampf(f.eyeOpen * (1.0f - 0.88f * f.sleep), 0, 1);
    if (R240 > 14.0f) {
      for (int i = 0; i < 2; i++) {
        const EyePose& e = pz.eye[i];
        float nx = ANIM_EYE_RX[i] + e.dx + f.lookX * 0.090f;
        float ny = ANIM_EYE_RY[i] + e.dy + f.lookY * 0.074f + (R240 > 1.0f ? f.bounce / R240 : 0);
        EyeProj pr = animProjectEye(nx, ny, pz.yaw, pz.pitch, e.ang);
        if (!pr.vis) continue;
        float ux = pr.x, uy = pr.y;
        float ulen = e.len * pr.sLen * (1.0f + 0.08f * f.widen), uwid = e.wid * pr.sWid * (1.0f + 0.20f * f.widen);
        animFitEyeInBall(ux, uy, ulen, uwid, pr.ang, ANIM_EYE_LIMIT);
        float ex = ux * R, ey = uy * R, len = ulen * R;
        float wid = fmaxf(uwid * R * open, 1.1f);                        // blink squashes the pill; never thinner than ~1 px
        float ang = pr.ang;
        if (sq) {
          float u = ex * cs + ey * sn, v = -ex * sn + ey * cs; u *= pz.stretch; v /= pz.stretch; ex = u * cs - v * sn; ey = u * sn + v * cs;
          float dxa = cosf(ang), dya = sinf(ang), du = (dxa * cs + dya * sn) * pz.stretch, dv = (-dxa * sn + dya * cs) / pz.stretch, lf = sqrtf(du * du + dv * dv);
          ang = atan2f(dv, du) + sa; len *= lf; wid /= lf;
        }
        bentCapsule(z, bx + ex, by + ey, len, wid, ang, e.bend, bgRgb);   // eyes are cut-outs: background colour
      }
    }
  }
  if (pz.notif > 0.02f) {                                               // reply notification dot (cyan, dark ring)
    float d = fmaxf(0.97f * R240, 20.0f) * 0.7071f * K, nr = 11.0f * pz.notif * K * 1.3f;
    circle(z, bx + d, by - d, nr + 1.6f, bgRgb);
    circle(z, bx + d, by - d, nr, 0x00E5FF);
  }
  (void)bg565;
}

// ------------------------------------------------------------------ widget state
static uint16_t* g_buf = nullptr; static Anim* g_anim = nullptr;
static int g_size = 0, g_x = 0, g_y = 0, g_stripH = 0; static float g_K = 1;
static bool g_follow = false; static GfMode g_mode = GF_IDLE;
static uint32_t g_last = 0, g_rs = 2463534242u, g_nextBlink = 2000, g_nextGlance = 3000, g_blinkStart = 0, g_typedUntil = 0, g_talkStart = 0, g_talkUntil = 0, g_kickAt = 0;
static float g_t = 0, g_lookX = 0, g_lookY = 0, g_lookTX = 0, g_lookTY = 0, g_aWiden = 0, g_aListen = 0, g_aSleep = 0;
static uint8_t g_lastSt = 0;

static uint32_t rs() { g_rs ^= g_rs << 13; g_rs ^= g_rs >> 17; g_rs ^= g_rs << 5; return g_rs; }
static inline float approach(float cur, float target, float rate, float dt) { float k = rate * dt; return cur + (target - cur) * (k > 1 ? 1 : k); }

static GfMode modeForState(uint8_t st) {
  switch (st) {
    case 1: return GF_LISTEN;
    case 2: return GF_THINK;
    case 4: return !strncmp(GROK.reply, "No reply", 8) ? GF_CONFUSED : GF_ERROR;
    default: return GF_IDLE;
  }
}
bool gfBegin(int size, int x, int y, bool follow) {
  if (g_buf && g_size == size) { g_x = x; g_y = y; g_follow = follow; return true; }
  gfEnd();
  g_size = size; g_x = x; g_y = y; g_stripH = (size + 3) / 4; g_K = size / 256.0f; g_follow = follow;
  g_buf = (uint16_t*)malloc((size_t)g_size * g_stripH * 2);
  g_anim = g_buf ? new Anim() : nullptr;
  if (!g_buf || !g_anim) { Serial.printf("[face] no memory for %dx%d\n", size, size); gfEnd(); return false; }
  g_anim->begin(esp_random());
  g_rs ^= esp_random() | 1;
  g_last = 0; g_t = 0; g_lookX = g_lookY = g_lookTX = g_lookTY = 0; g_aWiden = g_aListen = g_aSleep = 0;
  g_nextBlink = millis() + 1500; g_nextGlance = millis() + 2500; g_typedUntil = g_talkUntil = 0;
  { uint8_t st = GROK.state; g_lastSt = st; g_mode = follow ? modeForState(st) : GF_TYPE; }
  Serial.printf("[face] on %dpx buf=%uB state=%uB dram=%u/%u\n", size, (unsigned)((size_t)size * g_stripH * 2), (unsigned)sizeof(Anim), heapFree8(), heapMax8());
  return true;
}
void gfEnd() {
  if (g_anim) { delete g_anim; g_anim = nullptr; }
  if (g_buf) { free(g_buf); g_buf = nullptr; Serial.printf("[face] off dram=%u/%u\n", heapFree8(), heapMax8()); }
  g_size = 0;
}
bool gfActive() { return g_buf != nullptr; }
size_t gfBytes() { return g_buf ? (size_t)g_size * g_stripH * 2 + sizeof(Anim) : 0; }
void gfSetMode(GfMode m) { g_mode = m; }
void gfTyped() {
  if (!g_anim) return;
  uint32_t now = millis();
  g_typedUntil = now + 550; g_anim->sc.v += 0.16f;                       // little hop per key
  if (rs() % 5 == 0) g_blinkStart = now;                                // and an occasional blink
}
void gfPoke() {
  if (!g_anim || g_mode != GF_IDLE) return;
  static const uint8_t pokes[] = {B_SURPRISE, B_HAPPY, B_COMET, B_LOOK, B_SHRINKPOP, B_SUSPECT};
  g_anim->abortBehavior(); g_anim->trigger(pokes[rs() % sizeof(pokes)]);
}

static void render() {
  const int W = g_size, H = g_stripH;
  Fr f; f.t = g_t;
  uint32_t now = millis();
  float open = 1; uint32_t bt = now - g_blinkStart; if (bt < 160) open = fabsf((float)bt - 80.0f) / 80.0f;
  if (g_mode == GF_THINK) open *= 0.85f;
  f.eyeOpen = open; f.widen = g_aWiden; f.lookX = g_lookX; f.lookY = g_lookY; f.listen = g_aListen; f.sleep = g_aSleep;
  f.level = g_mode == GF_LISTEN ? 0.35f + 0.30f * sinf(g_t * 7.0f) : 0.0f;
  f.bounce = (g_mode == GF_REPLY && now > g_talkStart + 1000 && now < g_talkUntil) ? 2.4f * sinf(g_t * 10.0f) : 0.0f;
  f.pose = g_anim->pose;
  const uint16_t bg = TH.bg; const uint32_t bgRgb = 0;                    // theme background is black in both themes
  Rz z{g_buf, W, H, 0};
  tft.startWrite();
  for (int s = 0; s < 4; s++) {
    z.y0 = s * H;
    int rows = min(H, W - z.y0); if (rows <= 0) break;
    z.H = rows;
    for (int i = 0; i < W * rows; i++) g_buf[i] = bg;
    drawFace(z, f, g_K, W * 0.5f, bg, bgRgb);
    tft.pushImage(g_x, g_y + z.y0, W, rows, (const lgfx::rgb565_t*)g_buf);
  }
  tft.endWrite();
}

void gfRedraw() { if (g_buf) render(); }

void gfTick() {
  if (!g_buf) return;
  uint32_t now = millis();
  if (g_last && now - g_last < 38) return;                                // 25 fps ceiling
  float dt = g_last ? (now - g_last) / 1000.0f : 0.04f; if (dt > 0.1f) dt = 0.1f;
  g_last = now; g_t += dt;
  Anim& a = *g_anim;
  if (g_follow) {                                                         // mode follows the Grok request
    uint8_t st = GROK.state;
    if (st != g_lastSt) {
      g_lastSt = st; g_mode = modeForState(st);
      if (st == 3) { g_mode = GF_REPLY; g_talkStart = now; g_talkUntil = now + 3200; a.onReply(); g_kickAt = 0; }
    }
    if (g_mode == GF_REPLY && now > g_talkUntil) g_mode = GF_IDLE;
  }
  const bool calm = g_mode == GF_IDLE, think = g_mode == GF_THINK, full = !(g_mode == GF_IDLE);
  // expression holds for the modes that need one
  if (g_mode == GF_ERROR) a.setExpr(EX_SAD, 0.3f);
  else if (g_mode == GF_CONFUSED) a.setExpr(EX_CONFUSED, 0.3f);
  else if (g_mode == GF_REPLY && now > g_talkStart + 1250) {              // "talking": happy squint on the syllables, a hop on each
    float ph = (now - g_talkStart) / 1000.0f;
    if (fmodf(ph, 0.62f) < 0.31f) a.setExpr(EX_HAPPY, 0.2f);
    if (now >= g_kickAt) { a.sc.v += 0.07f; g_kickAt = now + 310; }
  }
  a.update(dt, calm, think, calm, full);
  g_aWiden = approach(g_aWiden, g_mode == GF_LISTEN, 10, dt);
  g_aListen = approach(g_aListen, g_mode == GF_LISTEN, 8, dt);
  g_aSleep = approach(g_aSleep, g_mode == GF_ERROR ? 0.30f : g_mode == GF_CONFUSED ? 0.12f : 0.0f, 3, dt);
  // glances + blinks (as the Desk Buddy)
  if (now > g_nextGlance) {
    static const float gx[] = {0, -1, 1, 0.5f, -0.6f, 0}, gy[] = {0, 0.2f, -0.2f, 0.6f, -0.4f, 0};
    int i = rs() % 6; g_lookTX = gx[i]; g_lookTY = gy[i]; g_nextGlance = now + 1500 + rs() % 3500;
  }
  float tx = g_lookTX, ty = g_lookTY;
  if (g_mode == GF_THINK) { tx = 0; ty = 0; }
  if (g_mode == GF_IDLE && a.pose.gaze) { tx = a.pose.gx; ty = a.pose.gy; }
  if (g_mode == GF_LISTEN) { tx = 0; ty = -0.15f; }
  if (g_mode == GF_REPLY) { tx = 0; ty = 0; }
  if (g_mode == GF_TYPE) { if (now < g_typedUntil) { tx = -0.45f; ty = 0.7f; } else { tx *= 0.5f; ty *= 0.5f; } }   // look at the text as it grows
  g_lookX = approach(g_lookX, tx, 9, dt); g_lookY = approach(g_lookY, ty, 9, dt);
  if (now > g_nextBlink) { g_blinkStart = now; g_nextBlink = (rs() % 100) < 22 ? now + 280 : now + 2500 + rs() % 3000; }
  render();
}
