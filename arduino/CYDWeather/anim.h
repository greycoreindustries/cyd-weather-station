// Behaviour + pose engine for the Grok Bot ball face (update 9 v2).
//
// Credit: the motion style here (spring-driven morphs, squash & stretch, loading
// dots, the "comet" run) is inspired by Benji Taylor's animation work:
//   https://github.com/benjitaylor
//   https://x.com/benjitaylor/status/2093784094060736634
//   https://benji.org
// No code from him is used (none is public); this is an independent
// implementation of that style, in our own colours (blue ball, black cut-out eyes).
//
// Pure maths, no Arduino / display dependencies, no heap. main.cpp calls
// Anim::update() once per frame and copies Anim::pose into the FaceFrame;
// face.cpp only draws what the pose says. tools/render_previews.py mirrors
// this file line for line (anim_sim.py: same xorshift RNG, same constants),
// and tools/test_anim.cpp / check_anim_parity.py check it on a PC.
//
// Everything that moves is a damped spring (Spring: stiffness k, damping ratio z):
// scale, position, squash, dot spread, eye shape. Nothing is a hard cut; an
// expression change is a ~150-250 ms morph of the eye parameters.
//
// Idle (and only idle):
//   rest      ball at ~56 % of the display width, slow vertical bob, blinks
//   head      occasional yaw/pitch turns (up, down, sides, diagonals), held 0.6-2 s, with
//             a small extra eye-glance on top. Driven by the same underdamped springs.
//   comet     every 15-30 s: shrink to a dot, race a figure-eight / loop to the outer
//             edge with a fading blue/cyan/magenta trail, stop abruptly at the centre,
//             pop to full face (spring overshoot ~18 %), eyes flash as slits, facing the user
//   others    every 6-12 s: suspicious (head turns left then right), surprise stretch-pop,
//             shrink-pop, swirl-in, angry/focused, derp, happy hops, sad (looks down),
//             look around (head turns); plus short expression flickers
// Think: may look up-ish, then ball -> three loading dots (centre bigger, outer dimmer,
// pulsing) -> outer dots merge, centre springs up facing the user. Reply: cyan notification
// dot + ball shrinks ~5 %, then text. Listen / talk / error: ball springs to full size at
// the centre and the face turns to the user (yaw = pitch = 0) and stays there.
#pragma once
#include <stdint.h>
#include <math.h>

#define ANIM_BALL_R      108.0f
#define ANIM_SAFE_R      118.5f   // ball + stretch must stay inside this radius of the screen centre
#define ANIM_REST        0.62f    // idle ball radius multiplier: 2*108*0.62 = 134 px = 56 % of 240
#define ANIM_DOT_RC      10.5f    // loading dots: centre dot radius
#define ANIM_DOT_RS      7.0f     //               outer dot radius
#define ANIM_DOT_GAP     27.0f
#define ANIM_COMET_S     0.075f   // comet head radius multiplier (8 px)
#define ANIM_SWIRL_R0    54.0f
#define ANIM_TRAIL_N     6

enum Expr : uint8_t { EX_NEUTRAL, EX_SURPRISED, EX_HAPPY, EX_SAD, EX_CONFUSED, EX_SLIT, EX_SUSPECT, EX_ANGRY, EX_COUNT };
enum Behav : uint8_t { B_NONE, B_COMET, B_SUSPECT, B_SURPRISE, B_SHRINKPOP, B_SWIRL, B_ANGRY, B_CONFUSED, B_HAPPY, B_SAD, B_LOOK, B_COUNT };
enum ThinkPhase : uint8_t { TH_OFF, TH_SHRINK, TH_DOTS, TH_MERGE };

// One eye. len/wid/dx/dy are fractions of the ball radius, ang/bend in radians.
// bend = 0 is a straight pill; bend > 0 curves it into a ^ (apex up before rotation).
struct EyePose { float len, wid, ang, bend, dx, dy; };

#define DEG2RAD_A 0.0174532925f
// Facing-the-user eye centres, in units of the ball radius. Two vertical pills,
// symmetric about the vertical centre line, slightly above centre.
// Left = i 0 (x < 0), right = i 1. yaw = pitch = 0 keeps these exact positions.
static const float ANIM_EYE_RX[2] = { -0.24f,  0.24f };
static const float ANIM_EYE_RY[2] = { -0.08f, -0.08f };
#define ANIM_YAW_MAX    0.85f
#define ANIM_PITCH_MAX  0.90f
#define ANIM_EYE_LIMIT  0.96f   // whole projected pill must stay inside this radius of the ball

// Idle head-turn targets, radians. pitch > 0 looks down (screen y is down); yaw > 0 looks right.
// Chosen so the full pill stays inside ANIM_EYE_LIMIT even with spring overshoot.
static const float ANIM_TURN_YAW[9]   = { 0, -0.70f, 0.70f,  0,     0,    -0.50f,  0.50f, -0.50f,  0.50f };
static const float ANIM_TURN_PITCH[9] = { 0,  0,     0,     -0.75f, 0.80f, -0.48f, -0.48f,  0.52f,  0.52f };

// Project a rest-space eye (nx, ny), in units of the ball radius, through a yaw/pitch
// rotation of the sphere. The front point goes to (sin(yaw) cos(pitch), sin(pitch)).
// Scale and angle are relative to the facing pose, so yaw = pitch = 0 is an identity
// (centered vertical pills). Near the rim the pills foreshorten by the projected
// tangent plane and tilt to follow the surface. animFitEyeInBall then keeps the
// whole capsule inside the ball outline.
struct EyeProj { float x, y, sLen, sWid, ang; bool vis; };

static inline void animEyeBasis(float nx, float ny, float nz,
                                float yaw, float pitch, float ang,
                                float& sl, float& sw, float& oa) {
  float cp = cosf(pitch), sp = sinf(pitch), cy = cosf(yaw), sy = sinf(yaw);
  float x2 = nx * cy + (-ny * sp + nz * cp) * sy;
  float y2 = ny * cp + nz * sp;
  float z2 = -nx * sy + (-ny * sp + nz * cp) * cy;
  // Face +X / +Y after the same rotation, then projected onto the tangent plane at the eye.
  float rx = cy,      ry = 0.0f, rz = -sy;
  float ux = -sy * sp, uy = cp,  uz = -cy * sp;
  float ndr = x2 * rx + y2 * ry + z2 * rz;
  float ndu = x2 * ux + y2 * uy + z2 * uz;
  float trx = rx - x2 * ndr, try_ = ry - y2 * ndr, trz = rz - z2 * ndr;
  float tux = ux - x2 * ndu, tuy = uy - y2 * ndu, tuz = uz - z2 * ndu;
  float tlen = sqrtf(trx * trx + try_ * try_ + trz * trz);
  if (tlen < 1e-5f) { sl = sw = 1.0f; oa = ang; return; }
  trx /= tlen; try_ /= tlen; trz /= tlen;
  float td = trx * tux + try_ * tuy + trz * tuz;
  tux -= trx * td; tuy -= try_ * td; tuz -= trz * td;
  float ulen = sqrtf(tux * tux + tuy * tuy + tuz * tuz);
  if (ulen > 1e-5f) { tux /= ulen; tuy /= ulen; tuz /= ulen; }
  float ca = cosf(ang), sa = sinf(ang);
  float ax = ca * trx + sa * tux, ay = ca * try_ + sa * tuy;
  float bx = -sa * trx + ca * tux, by = -sa * try_ + ca * tuy;
  sl = sqrtf(ax * ax + ay * ay);
  sw = sqrtf(bx * bx + by * by);
  oa = (sl > 1e-5f) ? atan2f(ay, ax) : ang;
}

static inline EyeProj animProjectEye(float nx, float ny, float yaw, float pitch, float ang) {
  EyeProj o;
  float r2 = nx * nx + ny * ny;
  if (r2 > 0.96f) { float s = 0.9798f / sqrtf(r2); nx *= s; ny *= s; r2 = nx * nx + ny * ny; }
  float nz = sqrtf(fmaxf(0.0f, 1.0f - r2));
  float cp = cosf(pitch), sp = sinf(pitch), cy = cosf(yaw), sy = sinf(yaw);
  float x1 = nx, y1 = ny * cp + nz * sp, z1 = -ny * sp + nz * cp;
  o.x = x1 * cy + z1 * sy;
  o.y = y1;
  float z2 = -x1 * sy + z1 * cy;
  o.vis = z2 > 0.12f;
  float sl0, sw0, a0, sl1, sw1, a1;
  animEyeBasis(nx, ny, nz, 0, 0, ang, sl0, sw0, a0);
  animEyeBasis(nx, ny, nz, yaw, pitch, ang, sl1, sw1, a1);
  o.sLen = (sl0 > 1e-4f) ? sl1 / sl0 : 1.0f;
  o.sWid = (sw0 > 1e-4f) ? sw1 / sw0 : 1.0f;
  if (o.sLen < 0.22f) o.sLen = 0.22f;
  if (o.sWid < 0.22f) o.sWid = 0.22f;
  o.ang = ang + (a1 - a0);
  if (!o.vis) { o.sLen = o.sWid = 0; }
  return o;
}

// How far a pill (cx, cy, len, wid, ang), in units of the ball radius, sticks out.
static inline float animCapsuleReach(float cx, float cy, float L, float W, float ang) {
  float rad = W * 0.5f;
  float ext = fmaxf(0.0f, L * 0.5f - rad);
  float ca = cosf(ang), sa = sinf(ang);
  float r = sqrtf(cx * cx + cy * cy) + rad;
  for (int s = -1; s <= 1; s += 2) {
    float px = cx + (float)s * ext * ca, py = cy + (float)s * ext * sa;
    float d = sqrtf(px * px + py * py) + rad;
    if (d > r) r = d;
  }
  return r;
}

// Keep the whole projected pill inside the ball outline (limit ~ 0.96 R).
// Prefers shrinking length (extra foreshortening); slides the centre inward
// only if it is already too close to the rim.
static inline void animFitEyeInBall(float& cx, float& cy, float& len, float& wid, float ang, float limit = ANIM_EYE_LIMIT) {
  if (animCapsuleReach(cx, cy, len, wid, ang) <= limit) return;
  float cr = sqrtf(cx * cx + cy * cy);
  float rad = wid * 0.5f;
  float maxC = limit - rad - 0.01f;
  if (maxC < 0.15f) maxC = 0.15f;
  if (cr > maxC && cr > 1e-5f) { float s = maxC / cr; cx *= s; cy *= s; }
  if (animCapsuleReach(cx, cy, len, wid, ang) <= limit) return;
  float lo = fminf(wid, len), hi = len;
  if (animCapsuleReach(cx, cy, lo, wid, ang) > limit) {
    float wlo = 0.04f, whi = wid;
    for (int i = 0; i < 10; i++) {
      float mid = 0.5f * (wlo + whi);
      if (animCapsuleReach(cx, cy, fminf(lo, mid * 2.0f), mid, ang) <= limit) wlo = mid; else whi = mid;
    }
    wid = wlo; len = fminf(lo, wid * 2.0f);
    return;
  }
  for (int i = 0; i < 10; i++) {
    float mid = 0.5f * (lo + hi);
    if (animCapsuleReach(cx, cy, mid, wid, ang) <= limit) lo = mid; else hi = mid;
  }
  len = lo;
}

// Neutral = facing the user: two chunky vertical pills (~0.22 R x 0.44 R), symmetric, slightly above centre.
static const EyePose EXPR_EYES[EX_COUNT][2] = {
  /* NEUTRAL   */ { {0.4400f, 0.2200f,  84.0f * DEG2RAD_A, 0.00f,  0.00f,  0.00f}, {0.4400f, 0.2200f,  96.0f * DEG2RAD_A, 0.00f,  0.00f,  0.00f} },
  /* SURPRISED */ { {0.3600f, 0.3400f,  90.0f * DEG2RAD_A, 0.00f,  0.00f, -0.04f}, {0.3600f, 0.3400f,  90.0f * DEG2RAD_A, 0.00f,  0.00f, -0.04f} },
  /* HAPPY ^ ^ */ { {0.4000f, 0.2200f,  -8.0f * DEG2RAD_A, 0.85f,  0.00f, -0.02f}, {0.4000f, 0.2200f,   8.0f * DEG2RAD_A, 0.85f,  0.00f, -0.02f} },
  /* SAD       */ { {0.4200f, 0.2100f, -28.0f * DEG2RAD_A, 0.60f,  0.00f,  0.04f}, {0.4200f, 0.2100f,  28.0f * DEG2RAD_A, 0.60f,  0.00f,  0.04f} },
  /* CONFUSED  */ { {0.4000f, 0.2400f,  40.0f * DEG2RAD_A, 0.00f,  0.00f,  0.00f}, {0.4000f, 0.1800f, -62.0f * DEG2RAD_A, 0.00f,  0.02f,  0.02f} },
  /* SLIT      */ { {0.4000f, 0.1000f,   0.0f * DEG2RAD_A, 0.00f,  0.00f,  0.02f}, {0.4000f, 0.1000f,   0.0f * DEG2RAD_A, 0.00f,  0.00f,  0.02f} },
  /* SUSPECT   */ { {0.4000f, 0.1200f,   8.0f * DEG2RAD_A, 0.30f,  0.00f,  0.02f}, {0.4000f, 0.1200f,  -8.0f * DEG2RAD_A, 0.30f,  0.00f,  0.02f} },
  /* ANGRY     */ { {0.4000f, 0.2400f,  32.0f * DEG2RAD_A, 0.00f,  0.00f,  0.00f}, {0.4000f, 0.2400f, -32.0f * DEG2RAD_A, 0.00f,  0.00f,  0.00f} },
};

struct TrailPt { float x, y, a; };   // a = alpha 1 (newest) .. 0

struct Pose {
  float ox = 0, oy = 0;            // ball centre offset from the screen centre, px
  float scale = ANIM_REST;         // ball radius multiplier (1 = full size; pop overshoots to ~1.09)
  float stretch = 1, stretchAng = 0;  // squash & stretch (area preserving): long axis * stretch, short axis / stretch
  bool  dotsOn = false;            // draw dots instead of the ball
  uint8_t dotMode = 0;             // 0 = loading dots in a row, 1 = swirl (three equal dots on a spiral)
  float dotSpread = 0, dotsT = 0;  // row: how far the outer dots have slid out; seconds of pulsing
  float swirlR = 0, swirlA = 0;    // swirl radius (px) and angle (rad)
  float notif = 0;                 // 0..1+ cyan notification dot (reply arrived)
  EyePose eye[2] = { EXPR_EYES[0][0], EXPR_EYES[0][1] };
  float jolt = 0;                  // CRT face twitch, about -1..1
  bool  gaze = false; float gx = 0, gy = 0;   // gaze override for the idle glance (on top of the head turn)
  float yaw = 0, pitch = 0;        // head orientation, radians (0,0 = facing the user)
  TrailPt trail[ANIM_TRAIL_N];     // comet trail, newest first
  uint8_t trailN = 0;
};

// Reusable damped spring: x'' = k (target - x) - 2 z sqrt(k) x'.   z < 1 overshoots.
struct Spring {
  float x = 0, v = 0, target = 0, k = 200, z = 0.6f;
  void set(float kk, float zz) { k = kk; z = zz; }
  void step(float h) { float a = k * (target - x) - 2.0f * z * sqrtf(k) * v; v += a * h; x += v * h; }
};

static inline float animClamp(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }

struct Anim {
  Pose pose;
  Spring px, py, sc, sq, ds, sr, nf;   // position, scale, squash, dot spread, swirl radius, notification
  Spring yw, pt;                       // head yaw / pitch
  Spring es[12];                       // per-eye: len wid ang bend dx dy (x2)
  float jx = 0, jv = 0;                // CRT jolt spring
  float clock = 0, restT = ANIM_REST;
  uint32_t rng = 2463534242u;

  // behaviour
  uint8_t behavior = B_NONE, stage = 0, lastBehavior = B_NONE;
  float stageT = 0, bt = 0;
  float nextBehavior = 5.0f, nextComet = 14.0f, nextFlicker = 8.0f, nextJolt = 6.0f;
  float nextTurn = 3.0f, turnUntil = 0, yawT = 0, pitchT = 0;
  uint8_t turning = 0;                 // 1 = holding an off-centre head pose
  float posTX = 0, posTY = 0, scaleT = ANIM_REST, sqT = 0;
  float pK = 260, pZ = 0.58f, scK = 220, scZ = 0.46f, kStr = 1.0f / 900.0f, maxStr = 0.28f;
  float gxT = 0, gyT = 0, gazeT = 0, dwellT = 0;
  float pathA = 90, psi = 0, mir = 1; uint8_t pathType = 0;
  bool swirlOn = false; float swirlA0 = 0;
  bool hopped[4] = {false, false, false, false}; bool didA = false, didB = false;
  uint8_t exprCur = EX_NEUTRAL; float exprUntil = 0, replyHappyUntil = 0, notifUntil = 0;
  float lastDirAng = 0, bobW = 0;
  // comet trail ring
  float trx[8], try_[8], trt[8]; int trHead = 0, trCount = 0; float trAcc = 0;

  // think: shrink -> dots -> merge
  uint8_t th = TH_OFF; float thT = 0, dotT = 0;

  // ---- RNG (xorshift32, identical in the Python preview) ----
  uint32_t rnd() { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }
  float rf() { return (rnd() >> 8) * (1.0f / 16777216.0f); }
  int ri(int n) { return (int)(rf() * n); }

  void begin(uint32_t seed) {
    rng = seed ? seed : 2463534242u;
    for (int i = 0; i < 4; i++) rnd();
    for (int e = 0; e < 2; e++) {
      const EyePose& p = EXPR_EYES[EX_NEUTRAL][e];
      float v[6] = {p.len, p.wid, p.ang, p.bend, p.dx, p.dy};
      for (int j = 0; j < 6; j++) { es[e * 6 + j].x = es[e * 6 + j].target = v[j]; }
    }
    sc.x = sc.target = ANIM_REST; sc.set(220, 0.46f);
    px.set(260, 0.58f); py.set(260, 0.58f);
    sq.set(300, 0.32f); ds.set(300, 0.55f); sr.set(30, 1.0f); nf.set(330, 0.45f);
    yw.set(240, 0.58f); pt.set(240, 0.58f);
    for (int i = 0; i < 8; i++) trx[i] = try_[i] = trt[i] = 0;
    nextBehavior = 4.0f + rf() * 3.0f; nextComet = 12.0f + rf() * 8.0f; nextFlicker = 7.0f + rf() * 4.0f; nextJolt = 4.0f + rf() * 6.0f;
    nextTurn = 2.0f + rf() * 2.5f; turnUntil = 0; turning = 0; yawT = pitchT = 0;
  }

  void setExpr(uint8_t e, float hold) { exprCur = e; exprUntil = clock + hold; }
  // A reply arrived: happy eyes, cyan notification dot, ball shrinks ~5 %; text waits for it.
  void onReply() { replyHappyUntil = clock + 1.25f; notifUntil = clock + 0.55f; }
  bool textReady() const { return th == TH_OFF && sc.x > 0.9f && clock >= notifUntil - 0.08f; }
  bool busy() const { return behavior != B_NONE || th != TH_OFF; }

  // Start a behaviour by hand (previews / tests). Only meaningful while idle.
  void trigger(uint8_t b) { startBehavior(b); }

  // ---------------------------------------------------------------
  // idleOK   : idle on the settled Grok face, nothing else on screen -> behaviours may run
  // thinking : THINK state on the Grok face -> loading dots
  // idleAny  : idle (any face) -> CRT jolts may run
  // full     : the ball should be full size (anything but plain idle)
  void update(float dt, bool idleOK, bool thinking, bool idleAny, bool full) {
    clock += dt;
    restT = full ? 1.0f : ANIM_REST;
    if (behavior != B_NONE && !idleOK) abortBehavior();
    if (!idleOK) {
      if (nextBehavior < clock + 4.0f) nextBehavior = clock + 4.0f + rf() * 3.0f;
      if (nextComet < clock + 8.0f) nextComet = clock + 8.0f + rf() * 4.0f;
      if (nextFlicker < clock + 3.0f) nextFlicker = clock + 3.0f + rf() * 3.0f;
      if (nextTurn < clock + 2.0f) nextTurn = clock + 2.0f + rf() * 2.0f;
    }
    updateThink(dt, thinking);

    if (idleOK && th == TH_OFF) {
      if (behavior != B_NONE) stepBehavior(dt);
      else {
        if (clock >= nextComet) startBehavior(B_COMET);
        else if (clock >= nextBehavior) startBehavior(pick());
        else if (clock >= nextFlicker) {
          int r = ri(10);
          setExpr(r < 4 ? EX_SURPRISED : r < 8 ? EX_HAPPY : EX_CONFUSED, 0.35f + rf() * 0.25f);
          sc.v += 0.35f;
          nextFlicker = clock + 7.0f + rf() * 6.0f;
          if (nextFlicker < nextBehavior && nextBehavior - nextFlicker < 1.0f) nextFlicker = nextBehavior + 1.0f;
        }
        stepHeadTurn();
      }
    }
    if (idleAny && clock >= nextJolt) {
      float sgn = rf() < 0.5f ? -1.0f : 1.0f;      // (separate statements: C++ leaves operand order unspecified)
      float mag = 16.0f + rf() * 8.0f;
      jv += sgn * mag; nextJolt = clock + 6.0f + rf() * 8.0f;
    }

    // ---- targets and spring settings ----
    bool fast = !idleOK || th != TH_OFF;     // not idle: snap home quickly
    if (behavior == B_NONE) {
      posTX = posTY = 0; scaleT = restT; sqT = 0; pose.gaze = false;
      pK = fast ? 320.0f : 260.0f; pZ = fast ? 0.85f : 0.58f;
      scK = full ? 260.0f : 220.0f; scZ = full ? 0.55f : 0.46f;
      kStr = 1.0f / 900.0f; maxStr = 0.28f;
    }
    if (th != TH_OFF) { posTX = posTY = 0; scaleT = ANIM_DOT_RC / ANIM_BALL_R; pK = 320; pZ = 0.85f; scK = 330; scZ = 0.75f; sqT = 0; }
    px.target = posTX; py.target = posTY; sc.target = scaleT; sq.target = sqT;
    px.set(pK, pZ); py.set(pK, pZ); sc.set(scK, scZ); sq.set(300, 0.32f);
    ds.target = th == TH_DOTS ? 1.0f : 0.0f; ds.set(300, 0.55f);
    nf.target = clock < notifUntil ? 1.0f : 0.0f; nf.set(330, 0.45f);
    sr.set(30, 1.0f);
    float bobT = (idleOK && behavior == B_NONE && th == TH_OFF && !full) ? 1.0f : 0.0f;
    bobW += (bobT - bobW) * (6.0f * dt > 1.0f ? 1.0f : 6.0f * dt);

    // Head yaw / pitch. Listen, talk, error and the think-return all face the user;
    // thinking looks up-ish (visible during the shrink, before the dots take over).
    if (!idleOK || th != TH_OFF) {
      yawT = 0;
      pitchT = (thinking && (th == TH_OFF || th == TH_SHRINK || th == TH_DOTS)) ? -0.34f : 0.0f;
      turning = 0;
    }
    yawT = animClamp(yawT, -ANIM_YAW_MAX, ANIM_YAW_MAX);
    pitchT = animClamp(pitchT, -ANIM_PITCH_MAX, ANIM_PITCH_MAX);
    yw.target = yawT; pt.target = pitchT;
    float yk = fast ? 360.0f : 240.0f, yz = fast ? 0.80f : 0.58f;
    yw.set(yk, yz); pt.set(yk, yz);

    uint8_t ex = exprCur;
    if (clock >= exprUntil) ex = EX_NEUTRAL;
    if (clock < replyHappyUntil) ex = EX_HAPPY;
    for (int e = 0; e < 2; e++) {
      const EyePose& p = EXPR_EYES[ex][e];
      float v[6] = {p.len, p.wid, p.ang, p.bend, p.dx, p.dy};
      for (int j = 0; j < 6; j++) { Spring& s = es[e * 6 + j]; s.target = v[j]; s.set(300, 0.7f); }   // ~200 ms morph
    }

    // ---- integrate in small steps so stiff springs stay stable at any frame time ----
    float rem = dt;
    while (rem > 1e-5f) {
      float h = rem > 0.008f ? 0.008f : rem; rem -= h;
      px.step(h); py.step(h); sc.step(h); sq.step(h); ds.step(h); sr.step(h); nf.step(h);
      yw.step(h); pt.step(h);
      for (int i = 0; i < 12; i++) es[i].step(h);
      float ja = 300.0f * (0 - jx) - 2.0f * 0.25f * sqrtf(300.0f) * jv; jv += ja * h; jx += jv * h;
    }

    // comet trail: remember where the head was
    if (behavior == B_COMET && stage == 1) {
      trAcc += dt;
      if (trAcc >= 0.03f) {
        trAcc -= 0.03f;
        trHead = (trHead + 1) & 7; trx[trHead] = px.x; try_[trHead] = py.x; trt[trHead] = clock;
        if (trCount < 8) trCount++;
      }
    }
    derivePose();
  }

  uint8_t pick() {
    static const uint8_t w[B_COUNT] = {0, 0, 6, 6, 4, 4, 3, 4, 4, 2, 2};
    for (int tries = 0; tries < 4; tries++) {
      float r = rf() * 35.0f; int b = B_SUSPECT;
      for (int i = B_SUSPECT; i < B_COUNT; i++) { if (r < w[i]) { b = i; break; } r -= w[i]; }
      if (b != lastBehavior || tries == 3) return (uint8_t)b;
    }
    return B_SUSPECT;
  }

  void startBehavior(uint8_t b) {
    behavior = b; lastBehavior = b; stage = 0; stageT = 0; bt = 0;
    for (int i = 0; i < 4; i++) hopped[i] = false;
    didA = didB = false;
    gazeT = 0; pose.gaze = false; gxT = gyT = 0;
    yawT = pitchT = 0; turning = 0;
    switch (b) {
      case B_COMET:
        pathType = rf() < 0.5f ? 0 : 1; psi = rf() * 6.2831853f; mir = rf() < 0.5f ? -1.0f : 1.0f; pathA = 88.0f + rf() * 8.0f;
        scaleT = ANIM_COMET_S; scK = 330; scZ = 0.75f; break;
      case B_SUSPECT:  setExpr(EX_SUSPECT, 2.7f); sqT = 0.08f; lastDirAng = 0; break;
      case B_SURPRISE: setExpr(EX_SURPRISED, 1.1f); sq.v += 4.5f; lastDirAng = 1.5707963f; sc.v += 0.5f; py.v -= 60.0f; pitchT = -0.16f; break;
      case B_SHRINKPOP: scaleT = restT * 0.1f; scK = 330; scZ = 0.8f; break;
      case B_SWIRL:    scaleT = ANIM_DOT_RC / ANIM_BALL_R; scK = 330; scZ = 0.75f; break;
      case B_ANGRY:    setExpr(EX_ANGRY, 1.9f); sqT = 0.07f; lastDirAng = 1.5707963f; break;
      case B_CONFUSED: setExpr(EX_CONFUSED, 1.7f); break;
      case B_HAPPY:    setExpr(EX_HAPPY, 1.4f); pitchT = -0.08f; break;
      case B_SAD:      setExpr(EX_SAD, 1.6f); scaleT = restT * 0.95f; posTY = 5; pitchT = 0.42f; break;
      case B_LOOK:     break;
    }
  }

  void abortBehavior() {
    behavior = B_NONE; exprUntil = 0; swirlOn = false;
    yawT = pitchT = 0; turning = 0;
  }

  void endBehavior() {
    bool wasComet = behavior == B_COMET;
    behavior = B_NONE; pose.gaze = false; swirlOn = false;
    yawT = pitchT = 0; turning = 0;
    nextTurn = clock + 1.0f + rf() * 2.0f;
    nextBehavior = clock + 3.5f + rf() * 5.0f;      // start-to-start about 6-12 s with the behaviour's own length
    if (wasComet) { nextComet = clock + 11.0f + rf() * 13.0f; if (nextBehavior < clock + 4.0f) nextBehavior = clock + 4.0f; }
    else if (nextComet < clock + 4.0f) nextComet = clock + 4.0f;
    if (nextFlicker < clock + 2.0f) nextFlicker = clock + 2.0f + rf() * 2.0f;
  }

  bool arrived(float tx, float ty, float tol) {
    float dx = px.x - tx, dy = py.x - ty;
    return dx * dx + dy * dy < tol * tol && px.v * px.v + py.v * py.v < 60.0f * 60.0f;
  }
  void gotoStage(uint8_t s) { stage = s; stageT = 0; }

  void gazeWander(float dt, float period, float amp) {
    gazeT -= dt;
    if (gazeT <= 0) {
      gazeT = period;
      int i = 1 + ri(8);
      yawT = ANIM_TURN_YAW[i]; pitchT = ANIM_TURN_PITCH[i];
      gxT = (rf() * 2 - 1) * amp; gyT = (rf() * 2 - 1) * amp * 0.6f;
    }
  }

  void pickTurn() {
    int i = 1 + ri(8);
    yawT = ANIM_TURN_YAW[i]; pitchT = ANIM_TURN_PITCH[i];
    float hold = 0.6f + rf() * 1.4f;
    turnUntil = clock + hold;
    turning = 1;
  }

  void stepHeadTurn() {
    if (turning) {
      if (clock >= turnUntil) {
        if (rf() < 0.40f) pickTurn();
        else { turning = 0; yawT = 0; pitchT = 0; nextTurn = clock + 0.8f + rf() * 1.6f; }
      }
    } else if (clock >= nextTurn) {
      pickTurn();
    }
  }

  // comet path, phi 0..2pi, starts and ends at the centre
  void cometPoint(float phi, float& x, float& y) {
    float lx, ly;
    if (pathType == 0) { lx = pathA * sinf(phi); ly = mir * 0.55f * pathA * sinf(phi) * cosf(phi) * 2.0f; }       // figure-eight
    else { float r = pathA * sinf(phi * 0.5f); lx = r * cosf(mir * phi); ly = r * sinf(mir * phi); }                 // one wide loop through the centre
    float c = cosf(psi), s = sinf(psi);
    x = lx * c - ly * s; y = lx * s + ly * c;
  }

  void stepBehavior(float dt) {
    bt += dt; stageT += dt;
    switch (behavior) {
      case B_COMET:
        if (stage == 0) {                                   // shrink to a dot
          if ((stageT > 0.12f && sc.x < 0.12f) || stageT > 0.45f) { kStr = 1.0f / 420.0f; maxStr = 0.85f; pK = 700; pZ = 0.85f; gotoStage(1); }
        } else if (stage == 1) {                            // race
          float phi = 6.2831853f * (stageT / 1.9f);
          if (phi > 6.2831853f) phi = 6.2831853f;
          cometPoint(phi, posTX, posTY);
          if (stageT >= 1.9f) {                             // abrupt stop at the centre, pop to full face, slit eyes
            posTX = posTY = 0; pK = 520; pZ = 0.5f; scaleT = restT; scK = 200; scZ = 0.42f;
            setExpr(EX_SLIT, 0.30f); sq.v -= 3.0f; kStr = 1.0f / 900.0f; maxStr = 0.28f;
            gotoStage(2);
          }
        } else {
          if ((stageT > 0.35f && arrived(0, 0, 2.0f) && fabsf(sc.x - restT) < 0.03f) || stageT > 1.8f) endBehavior();
        }
        break;
      case B_SUSPECT:                                       // slit eyes, slight squash, head turns left then right
        pose.gaze = true;
        if (bt > 0.25f && !didA) { didA = true; yawT = -0.55f; pitchT = 0.10f; posTX = -14; gxT = -0.55f; }
        if (bt > 1.30f && !didB) { didB = true; yawT = 0.38f; pitchT = 0.10f; posTX = 14; gxT = 0.50f; }
        if (bt > 2.35f && posTX != 0) { posTX = 0; yawT = 0; pitchT = 0; gxT = 0; sqT = 0; }
        if (bt > 3.1f) endBehavior();
        break;
      case B_SURPRISE:
        if (bt > 1.6f) endBehavior();
        break;
      case B_SHRINKPOP:
        if (bt > 0.5f) { scaleT = restT; scK = 220; scZ = 0.44f; }
        if (bt > 0.7f && ((fabsf(sc.x - restT) < 0.02f && fabsf(sc.v) < 0.05f) || bt > 2.2f)) endBehavior();
        break;
      case B_SWIRL:
        if (stage == 0) {                                   // shrink, then the dot splits into three
          if ((stageT > 0.12f && sc.x < 0.14f) || stageT > 0.4f) { swirlOn = true; swirlA0 = rf() * 6.2831853f; sr.x = 0; sr.v = 0; sr.target = ANIM_SWIRL_R0; sr.k = 260; sr.z = 0.45f; gotoStage(1); }
        } else if (stage == 1) {
          sr.k = 260; sr.z = 0.45f;
          if (stageT > 0.3f) { sr.target = 0; gotoStage(2); }
        } else if (stage == 2) {                            // spiral in
          sr.k = 30; sr.z = 1.0f;
          if (sr.x < 4.0f) {                                // merge: the centre dot springs up with a bounce
            swirlOn = false; sc.x = ANIM_DOT_RC / ANIM_BALL_R; sc.v = 0; scaleT = restT; scK = 200; scZ = 0.4f; gotoStage(3);
          }
        } else {
          if ((stageT > 0.4f && fabsf(sc.x - restT) < 0.02f && fabsf(sc.v) < 0.05f) || stageT > 2.0f) endBehavior();
        }
        break;
      case B_ANGRY:
        if (bt > 0.3f && bt < 1.3f) posTX = 3.5f * sinf(bt * 28.0f); else posTX = 0;
        if (bt > 2.3f) endBehavior();
        break;
      case B_CONFUSED:
        yawT = sinf(bt * 5.5f) * 0.38f; pitchT = 0.06f;
        gxT = sinf(bt * 5.5f) * 0.45f; gyT = 0; pose.gaze = true;
        posTX = bt < 1.5f ? sinf(bt * 5.5f) * 5.0f : 0;
        if (bt > 2.1f) endBehavior();
        break;
      case B_HAPPY: {
        static const float hopT[3] = {0.15f, 0.60f, 1.00f};
        for (int i = 0; i < 3; i++) if (!hopped[i] && bt > hopT[i]) { hopped[i] = true; py.v -= 170.0f; px.v += (i == 1 ? 40.0f : -40.0f); sq.v += 1.5f; lastDirAng = 1.5707963f; }
        if (bt > 1.9f) endBehavior();
      } break;
      case B_SAD:
        gxT = 0; gyT = 0.35f; pose.gaze = true; pitchT = 0.42f;
        if (bt > 1.6f) { scaleT = restT; posTY = 0; gyT = 0; pitchT = 0; }
        if (bt > 2.3f) endBehavior();
        break;
      case B_LOOK:
        pose.gaze = true;
        if (bt < 2.4f) { gazeWander(dt, 0.90f, 0.45f); posTX = yawT * 12.0f; posTY = pitchT * 12.0f; }
        else { posTX = posTY = 0; gxT = gyT = 0; yawT = pitchT = 0; }
        if (bt > 3.0f) endBehavior();
        break;
    }
  }

  void updateThink(float dt, bool wanted) {
    const float dotS = ANIM_DOT_RC / ANIM_BALL_R;
    thT += dt;
    if (th == TH_DOTS || th == TH_MERGE) dotT += dt;
    switch (th) {
      case TH_OFF:
        if (wanted) { th = TH_SHRINK; thT = 0; }
        break;
      case TH_SHRINK:
        if (!wanted) th = TH_OFF;                           // the scale spring carries the ball back
        else if ((thT > 0.1f && sc.x < dotS * 1.5f) || thT > 0.45f) { th = TH_DOTS; thT = 0; dotT = 0; ds.x = 0; ds.v = 0; }
        break;
      case TH_DOTS:
        if (!wanted) { th = TH_MERGE; thT = 0; }
        break;
      case TH_MERGE:
        if (wanted) { th = TH_DOTS; thT = 0; }
        else if (ds.x < 0.12f || thT > 0.35f) { th = TH_OFF; sc.x = dotS; sc.v = 0.4f; }   // centre dot springs up
        break;
    }
  }

  void derivePose() {
    Pose& p = pose;
    for (int e = 0; e < 2; e++) {
      EyePose& d = p.eye[e];
      d.len = es[e * 6 + 0].x; d.wid = es[e * 6 + 1].x; d.ang = es[e * 6 + 2].x;
      d.bend = animClamp(es[e * 6 + 3].x, -1.3f, 1.3f); d.dx = es[e * 6 + 4].x; d.dy = es[e * 6 + 5].x;
    }
    p.jolt = jx;
    float nfv = animClamp(nf.x, 0, 1.4f);
    p.notif = nfv;
    float scl = sc.x * (1.0f - 0.05f * animClamp(nfv, 0, 1));
    p.scale = animClamp(scl, 0.04f, 1.09f);
    float vx = px.v, vy = py.v, sp = sqrtf(vx * vx + vy * vy);
    if (sp > 40.0f) lastDirAng = atan2f(vy, vx);
    float along = 1.0f + animClamp(sp * kStr, 0, maxStr) + sq.x;
    along = animClamp(along, 0.7f, p.scale < 0.15f ? 1.85f : 1.34f);
    float rbase = (ANIM_BALL_R + 2.4f) * p.scale;
    float mx = along > 1 ? along : 1.0f / along;
    float lim = (ANIM_SAFE_R + 1.5f) / rbase;
    if (mx > lim && lim > 1.0f) along = along > 1 ? lim : 1.0f / lim;
    else if (lim <= 1.0f) along = 1.0f;
    p.stretch = along; p.stretchAng = lastDirAng;
    float ox = px.x, oy = py.x + bobW * 3.0f * sinf(clock * 1.7f);
    float rmax = rbase * (along > 1 ? along : 1.0f / along);
    float dist = sqrtf(ox * ox + oy * oy), allow = ANIM_SAFE_R - rmax;
    if (allow < 0) allow = 0;
    if (dist > allow) { float k = dist > 1e-4f ? allow / dist : 0; ox *= k; oy *= k; }
    p.ox = ox; p.oy = oy;
    p.dotsOn = th == TH_DOTS || th == TH_MERGE || swirlOn;
    p.dotMode = swirlOn ? 1 : 0;
    p.dotsT = dotT; p.dotSpread = ds.x;
    p.swirlR = sr.x;
    p.swirlA = swirlA0 + 6.2831853f * 1.5f * (1.0f - animClamp(sr.x / ANIM_SWIRL_R0, 0, 1));
    p.gaze = p.gaze && behavior != B_NONE;
    p.gx = gxT; p.gy = gyT;
    if (yw.x > ANIM_YAW_MAX) { yw.x = ANIM_YAW_MAX; if (yw.v > 0) yw.v = 0; }
    if (yw.x < -ANIM_YAW_MAX) { yw.x = -ANIM_YAW_MAX; if (yw.v < 0) yw.v = 0; }
    if (pt.x > ANIM_PITCH_MAX) { pt.x = ANIM_PITCH_MAX; if (pt.v > 0) pt.v = 0; }
    if (pt.x < -ANIM_PITCH_MAX) { pt.x = -ANIM_PITCH_MAX; if (pt.v < 0) pt.v = 0; }
    p.yaw = yw.x; p.pitch = pt.x;
    // trail, newest first, fading over ~0.21 s
    int n = 0;
    for (int i = 0; i < trCount && n < ANIM_TRAIL_N; i++) {
      int k = (trHead - i) & 7;
      float a = 1.0f - (clock - trt[k]) / 0.21f;
      if (a <= 0.03f) break;
      p.trail[n].x = trx[k]; p.trail[n].y = try_[k]; p.trail[n].a = a; n++;
    }
    p.trailN = (uint8_t)n;
  }
};

// Loading-dots pulse for dot i (0 left, 1 centre, 2 right) at time t: 0..1, left to right.
static inline float animDotBump(float t, int i) {
  float cyc = fmodf(t, 0.9f) / 0.9f - i * 0.16f;
  if (cyc < 0) cyc += 1.0f;
  return cyc < 0.5f ? sinf(cyc * 6.2831853f) : 0.0f;
}
