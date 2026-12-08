#!/usr/bin/env python3
"""Preview of the CYD Grok-face widget (src/grokface.cpp). The box has no host C++ compiler, so this is a
Python mirror of the same renderer (coverage-AA circle / ellipse / capsule / bent capsule at native 72 px, RGB565
quantised) and of the same mode machine, driven by the desk buddy's faithful anim.h mirror (anim_sim.py).
Credit: motion style inspired by Benji Taylor (https://github.com/benjitaylor); no code from him is used.
Usage: render_grokface.py [out.gif] [out.png]"""
import math, sys, os, random
import numpy as np
from PIL import Image, ImageDraw, ImageFont
sys.path.insert(0, '/workspace/esp32-desk-buddy/tools')
import anim_sim as A

def clamp(v, a, b): return a if v < a else (b if v > b else v)
def lerp(a, b, t): return a + (b - a) * t
def rgb(c): return np.array([(c >> 16) & 255, (c >> 8) & 255, c & 255], float)
def col_scale(c, k): return c if False else (lambda k: ((int(((c >> 16) & 255) * k) << 16) | (int(((c >> 8) & 255) * k) << 8) | int((c & 255) * k)))(clamp(k, 0, 1))
def col_lerp(a, b, t):
    t = clamp(t, 0, 1); ch = lambda s: int(lerp((a >> s) & 255, (b >> s) & 255, t)) & 255
    return (ch(16) << 16) | (ch(8) << 8) | ch(0)
def col_desat(c, t):
    r, g, b = (c >> 16) & 255, (c >> 8) & 255, c & 255; m = (r * 77 + g * 150 + b * 29) >> 8
    return col_lerp(c, (m << 16) | (m << 8) | m, t)
def q565(c):
    r, g, b = (c >> 16) & 255, (c >> 8) & 255, c & 255
    return np.array([(r >> 3) * 255 / 31, (g >> 2) * 255 / 63, (b >> 3) * 255 / 31])

class Strip:
    def __init__(s, W): s.W = W; s.img = np.zeros((W, W, 3)); s.yy, s.xx = np.mgrid[0:W, 0:W]; s.px = s.xx + 0.5; s.py = s.yy + 0.5
    def put(s, cov, col):
        cov = np.where(cov < 0.004, 0, np.clip(cov, 0, 1))[..., None]; s.img = s.img * (1 - cov) + q565(col) * cov
    def circle(s, cx, cy, R, col):
        if R <= 0.2: return
        s.put(np.clip(R + 0.5 - np.hypot(s.px - cx, s.py - cy), 0, 1), col)
    def ring(s, cx, cy, r0, r1, col):
        d = np.hypot(s.px - cx, s.py - cy); s.put(np.clip(np.minimum(d - r0, r1 - d) + 0.5, 0, 1), col)
    def ellipse(s, cx, cy, a, b, ang, col):
        c, sn = math.cos(ang), math.sin(ang); dx, dy = s.px - cx, s.py - cy; u = dx * c + dy * sn; v = -dx * sn + dy * c
        g2 = u * u / (a * a) + v * v / (b * b); g = np.sqrt(np.maximum(g2, 1e-12)); grad = np.sqrt((u / a / a) ** 2 + (v / b / b) ** 2) / g
        s.put(np.where(g2 < 1e-6, 1.0, np.clip(0.5 - (g - 1) / np.maximum(grad, 1e-9), 0, 1)), col)
    def capsule(s, cx, cy, ln, wid, ang, col):
        rad = wid * 0.5
        if rad < 0.3 or ln < 0.3: return
        ext = max(0, ln * 0.5 - rad); ax, ay = math.cos(ang) * ext, math.sin(ang) * ext; x1, y1, vx, vy = cx - ax, cy - ay, 2 * ax, 2 * ay; v2 = max(vx * vx + vy * vy, 1e-6)
        t = np.clip(((s.px - x1) * vx + (s.py - y1) * vy) / v2, 0, 1)
        s.put(np.clip(rad + 0.5 - np.hypot(s.px - (x1 + t * vx), s.py - (y1 + t * vy)), 0, 1), col)
    def bent(s, cx, cy, ln, wid, ang, bend, col):
        h = abs(bend); rad = wid * 0.5; arc = ln - wid
        if h < 0.04 or arc < 0.5: return s.capsule(cx, cy, ln, wid, ang, col)
        Ra = arc / (2 * h); sg = 1 if bend > 0 else -1; nx, ny = -math.sin(ang) * sg, math.cos(ang) * sg
        Cx, Cy = cx + nx * Ra, cy + ny * Ra; ux, uy = -nx, -ny; ch, sh = math.cos(h), math.sin(h)
        pxu, pyu, mxu, myu = ux * ch - uy * sh, ux * sh + uy * ch, ux * ch + uy * sh, -ux * sh + uy * ch
        qx, qy = s.px - Cx, s.py - Cy; inw = (mxu * qy - myu * qx >= 0) & (qx * pyu - qy * pxu >= 0)
        r = np.hypot(qx, qy); d_arc = np.abs(r - Ra)
        e1 = (Cx + Ra * pxu, Cy + Ra * pyu); e2 = (Cx + Ra * mxu, Cy + Ra * myu)
        d_tip = np.minimum(np.hypot(s.px - e1[0], s.py - e1[1]), np.hypot(s.px - e2[0], s.py - e2[1]))
        s.put(np.clip(rad + 0.5 - np.where(inw, d_arc, d_tip), 0, 1), col)

BLUE, ACCENT, DK = 0x2B91FF, 0xB3DEFF, 1.6
def draw_face(z, f, K, c0):
    pz = f['pose']; W = z.W
    breath = 2.4 * math.sin(f['t'] * 1.55) * pz.scale; pulse = f['listen'] * (3 + 7 * f['level'])
    R240 = A.BALL_R * pz.scale + breath + pulse; R = R240 * K; bx, by = c0 + pz.ox * K, c0 + pz.oy * K
    ballC = col_scale(col_desat(BLUE, 0.78 * f['sleep']), 1 - 0.42 * f['sleep'])
    n = len(pz.trail)
    for i in range(n - 1, -1, -1):
        u = i / (n - 1) if n > 1 else 0.0
        tc = col_lerp(0x39E6FF, 0x2B91FF, u * 2) if u < 0.5 else col_lerp(0x2B91FF, 0xD23CFF, (u - 0.5) * 2)
        x, y, a = pz.trail[i]; z.circle(c0 + x * K, c0 + y * K, max(1.6, R240 * (0.40 + 0.5 * a) * K), col_scale(tc, 0.2 + 0.65 * a))
    if pz.dotsOn and pz.dotMode == 1:
        for i in range(3):
            a = pz.swirlA + i * 2.0943951; z.circle(bx + math.cos(a) * pz.swirlR * K, by + math.sin(a) * pz.swirlR * K, (A.DOT_RS + 1.5) * K * DK, ballC)
    elif pz.dotsOn:
        for i in range(3):
            bump = A.dot_bump(pz.dotsT, i); r = ((A.DOT_RC if i == 1 else A.DOT_RS) + 3 * bump) * K * DK
            br = (0.78 if i == 1 else 0.45) + (0.22 if i == 1 else 0.40) * bump
            z.circle(bx + (i - 1) * A.DOT_GAP * K * DK * pz.dotSpread, by - 5 * bump * K * DK, r, col_scale(ballC, br))
    else:
        sa = pz.stretchAng; cs, sn = math.cos(sa), math.sin(sa); sq = abs(pz.stretch - 1) >= 0.004
        if not sq: z.circle(bx, by, R, ballC)
        else: z.ellipse(bx, by, R * pz.stretch, R / pz.stretch, sa, ballC)
        if R240 > 18:
            hx, hy, hr = -0.40 * R, -0.45 * R, 0.16 * R
            if sq:
                u = hx * cs + hy * sn; v = -hx * sn + hy * cs; u *= pz.stretch; v /= pz.stretch; hx = u * cs - v * sn; hy = u * sn + v * cs
            z.circle(bx + hx, by + hy, hr, col_lerp(ballC, 0xD8EEFF, 0.10))
        if f['listen'] > 0.01:
            th = (2.5 + f['level'] * 7 + 1.2 * math.sin(f['t'] * 6)) * K * DK
            z.ring(bx, by, R + 1, R + 1 + th, col_scale(ACCENT, f['listen'] * (0.45 + 0.5 * f['level'])))
        opn = clamp(f['eyeOpen'] * (1 - 0.88 * f['sleep']), 0, 1)
        if R240 > 14:
            for i in range(2):
                e = pz.eye[i]; nx = A.EYE_RX[i] + e[4] + f['lookX'] * 0.09; ny = A.EYE_RY[i] + e[5] + f['lookY'] * 0.074 + (f['bounce'] / R240 if R240 > 1 else 0)
                px, py, sl, sw, ang, vis = A.project_eye(nx, ny, pz.yaw, pz.pitch, e[2])
                if not vis: continue
                ul = e[0] * sl * (1 + 0.08 * f['widen']); uw = e[1] * sw * (1 + 0.20 * f['widen'])
                px, py, ul, uw = A.fit_eye_in_ball(px, py, ul, uw, ang, A.EYE_LIMIT)
                ex, ey, ln, wid = px * R, py * R, ul * R, max(uw * R * opn, 1.1)
                if sq:
                    u = ex * cs + ey * sn; v = -ex * sn + ey * cs; u *= pz.stretch; v /= pz.stretch; ex = u * cs - v * sn; ey = u * sn + v * cs
                    dxa, dya = math.cos(ang), math.sin(ang); du = (dxa * cs + dya * sn) * pz.stretch; dv = (-dxa * sn + dya * cs) / pz.stretch
                    lf = math.hypot(du, dv); ang = math.atan2(dv, du) + sa; ln *= lf; wid /= lf
                z.bent(bx + ex, by + ey, ln, wid, ang, e[3], 0)
    if pz.notif > 0.02:
        d = max(0.97 * R240, 20) * 0.7071 * K; nr = 11 * pz.notif * K * 1.3
        z.circle(bx + d, by - d, nr + 1.6, 0); z.circle(bx + d, by - d, nr, 0x00E5FF)

IDLE, TYPE, LISTEN, THINK, REPLY, ERROR, CONFUSED = range(7)
class Widget:
    """mirror of gfTick(): mode machine + glances/blinks; time is simulated."""
    def __init__(s, size, mode, seed=11):
        s.size = size; s.K = size / 256; s.a = A.Anim(); s.a.begin(seed); s.r = random.Random(seed); s.mode = mode; s.now = 0.0
        s.t = 0; s.lx = s.ly = s.ltx = s.lty = 0.0; s.wid = s.lis = s.slp = 0.0; s.nb = 1.5; s.ng = 2.5; s.bs = -9; s.typed = 0; s.ts = s.tu = s.kick = 0
    def type_key(s): s.typed = s.now + 0.55; s.a.sc.v += 0.16; (s.r.random() < 0.2) and setattr(s, 'bs', s.now)
    def set_mode(s, m):
        s.mode = m
        if m == REPLY: s.ts = s.now; s.tu = s.now + 3.2; s.a.on_reply(); s.kick = 0
    def tick(s, dt):
        s.now += dt; s.t += dt; a = s.a; m = s.mode
        if m == REPLY and s.now > s.tu: s.mode = m = IDLE
        calm = m == IDLE; think = m == THINK; full = not calm
        if m == ERROR: a.set_expr(A.EX_SAD, 0.3)
        elif m == CONFUSED: a.set_expr(A.EX_CONFUSED, 0.3)
        elif m == REPLY and s.now > s.ts + 1.25:
            if math.fmod(s.now - s.ts, 0.62) < 0.31: a.set_expr(A.EX_HAPPY, 0.2)
            if s.now >= s.kick: a.sc.v += 0.07; s.kick = s.now + 0.31
        a.update(dt, calm, think, calm, full)
        ap = lambda c, t, r: c + (t - c) * min(1, r * dt)
        s.wid = ap(s.wid, m == LISTEN, 10); s.lis = ap(s.lis, m == LISTEN, 8); s.slp = ap(s.slp, 0.30 if m == ERROR else 0.12 if m == CONFUSED else 0, 3)
        if s.now > s.ng:
            gx = [0, -1, 1, .5, -.6, 0]; gy = [0, .2, -.2, .6, -.4, 0]; i = s.r.randrange(6); s.ltx, s.lty = gx[i], gy[i]; s.ng = s.now + 1.5 + s.r.random() * 3.5
        tx, ty = s.ltx, s.lty
        if m == THINK or m == REPLY: tx = ty = 0
        if m == IDLE and a.pose.gaze: tx, ty = a.pose.gx, a.pose.gy
        if m == LISTEN: tx, ty = 0, -0.15
        if m == TYPE: (tx, ty) = (-0.45, 0.7) if s.now < s.typed else (tx * .5, ty * .5)
        s.lx = ap(s.lx, tx, 9); s.ly = ap(s.ly, ty, 9)
        if s.now > s.nb: s.bs = s.now; s.nb = s.now + (0.28 if s.r.random() < 0.22 else 2.5 + s.r.random() * 3)
    def render(s):
        m = s.mode; bt = s.now - s.bs; op = abs(bt - 0.08) / 0.08 if bt < 0.16 else 1.0
        if m == THINK: op *= 0.85
        f = dict(t=s.t, eyeOpen=op, widen=s.wid, lookX=s.lx, lookY=s.ly, listen=s.lis, sleep=s.slp,
                 level=0.35 + 0.30 * math.sin(s.t * 7) if m == LISTEN else 0.0,
                 bounce=2.4 * math.sin(s.t * 10) if (m == REPLY and s.now > s.ts + 1.0 and s.now < s.tu) else 0.0, pose=s.a.pose)
        z = Strip(s.size); draw_face(z, f, s.K, s.size * 0.5); return np.clip(z.img + 0.5, 0, 255).astype(np.uint8)

def font(px, bold=False):
    for p in ('/usr/share/fonts/truetype/dejavu/DejaVuSans%s.ttf' % ('-Bold' if bold else ''), '/usr/share/fonts/dejavu/DejaVuSans.ttf'):
        if os.path.exists(p): return ImageFont.truetype(p, px)
    return ImageFont.load_default()
FS, FB = font(8), font(10, True)
def mock_grok(state, reply, asked, face, fx=226, fy=24, hint=True):
    im = Image.new('RGB', (320, 240), 'black'); d = ImageDraw.Draw(im)
    d.rectangle((0, 0, 319, 17), fill=(20, 28, 44)); d.text((160, 9), "GROK", font=FB, fill=(220, 230, 255), anchor='mm'); d.text((8, 9), "<", font=FB, fill=(150, 170, 200), anchor='mm'); d.text((312, 9), ">", font=FB, fill=(150, 170, 200), anchor='mm')
    names = {0: "ASK GROK BOT", 1: "SENDING...", 2: "WAITING FOR GROK BOT...", 3: "REPLY", 4: "ERROR"}; cols = {0: (150, 150, 150), 1: (255, 200, 60), 2: (255, 200, 60), 3: (80, 220, 120), 4: (255, 90, 80)}
    d.text((4, 20), names[state], font=FS, fill=cols[state]); d.text((4, 32), asked[:40], font=FS, fill=(140, 140, 140))
    d.rectangle((0, 44, 217, 171), outline=(60, 70, 90))
    for i, ln in enumerate(reply): d.text((6, 50 + i * 14), ln, font=FS, fill=(235, 235, 235))
    if state == 3: d.text((262, fy + 78), "14:32", font=FS, fill=(150, 150, 150), anchor='ma'); d.text((262, fy + 92), "SWIPE: SCROLL", font=FS, fill=(100, 100, 100), anchor='ma'); d.text((262, fy + 104), "TAP: FULL TEXT", font=FS, fill=(100, 100, 100), anchor='ma')
    for i, nme in enumerate(["WEATHER", "SPACE", "HIKE", "SKY", "JOKE", "TYPE..."]):
        x, y = 4 + (i % 3) * 104, 178 + (i // 3) * 30; d.rounded_rectangle((x, y, x + 98, y + 25), 4, outline=(70, 130, 200) if i == 5 else (80, 90, 110), fill=(18, 22, 32)); d.text((x + 49, y + 13), nme, font=FS, fill=(220, 230, 255), anchor='mm')
    im.paste(Image.fromarray(face), (fx, fy)); return im
def mock_kb(text, face):
    im = Image.new('RGB', (320, 240), 'black'); d = ImageDraw.Draw(im)
    d.rectangle((0, 0, 319, 43), fill=(14, 18, 28)); d.text((160, 10), "ASK GROK BOT", font=FB, fill=(220, 230, 255), anchor='mm'); d.text((8, 30), text + "_", font=FB, fill=(255, 255, 255), anchor='lm')
    for r in range(4):
        for c in range(10): x, y = 2 + c * 31.6, 48 + r * 48; d.rounded_rectangle((x, y, x + 29, y + 44), 3, fill=(28, 34, 48), outline=(60, 70, 90))
    im.paste(Image.fromarray(face), (276, 2)); return im

def main():
    gif = sys.argv[1] if len(sys.argv) > 1 else '/workspace/cyd-grokface-preview.gif'; png = sys.argv[2] if len(sys.argv) > 2 else gif.replace('.gif', '.png')
    dt = 0.04; frames = []; marks = {}
    w = Widget(72, IDLE); ASK = "hello grok this is typed from the cyd"
    reply = ["Hello from the CYD! Nice to meet you.", "Currently 54 F and clear in", "Mount Pleasant; light wind from the", "north. Kp is 2, so no aurora tonight."]
    snaps = {}
    def seg(sec, mk, label):
        for i in range(int(sec / dt)):
            w.tick(dt); face = w.render()
            if i % 2 == 0: frames.append(mk(face))
            if i == int(sec * .7 / dt) or (label == 'reply' and i == int(2.0 / dt)): snaps[label] = mk(face)
    idle = lambda f: mock_grok(0, ["Tap a preset or TYPE to ask", "Grok Bot. Your location,", "conditions, alerts and space", "weather are attached."], "", f)
    seg(3.0, idle, 'idle')
    w2 = Widget(40, TYPE, 5); text = ""; kb_frames = 0
    for i in range(int(3.2 / dt)):                       # keyboard: 40 px face, hop per key
        if i % 4 == 0 and len(text) < 26: text = ASK[:len(text) + 1]; w2.type_key()
        w2.tick(dt); face = w2.render(); im = mock_kb(text, face)
        if i % 2 == 0: frames.append(im)
        if i == int(2.4 / dt): snaps['typing'] = im
    w.set_mode(LISTEN); w.mode = LISTEN; seg(1.2, lambda f: mock_grok(1, [], ASK, f), 'listen')
    w.set_mode(THINK); seg(3.4, lambda f: mock_grok(2, [], ASK, f), 'thinking')
    w.set_mode(REPLY); seg(4.2, lambda f: mock_grok(3, reply, ASK, f), 'reply')
    seg(1.4, idle, 'idle2')
    w.set_mode(CONFUSED); seg(2.6, lambda f: mock_grok(4, ["No reply after 90 s - check the ntfy", "topic, then try again."], ASK, f), 'confused')
    w.set_mode(ERROR); seg(2.6, lambda f: mock_grok(4, ["Send failed (HTTP 429)."], ASK, f), 'error')
    w.set_mode(IDLE); seg(1.5, idle, 'idle3')
    S = 2; out = [f.resize((640, 480), Image.NEAREST) for f in frames]
    out[0].save(gif, save_all=True, append_images=out[1:], duration=int(dt * 2 * 1000), loop=0, optimize=True)
    order = ['idle', 'typing', 'listen', 'thinking', 'reply', 'confused', 'error']
    sheet = Image.new('RGB', (4 * 320, 2 * 240), 'black'); d = ImageDraw.Draw(sheet)
    for i, k in enumerate(order): sheet.paste(snaps[k], ((i % 4) * 320, (i // 4) * 240)); d.text(((i % 4) * 320 + 6, (i // 4) * 240 + 226), k, font=FB, fill=(255, 255, 0))
    sheet = sheet.resize((sheet.width * 3 // 2, sheet.height * 3 // 2), Image.NEAREST); sheet.save(png)
    # enlarged face strip for eyeballing the 72 px rendering
    print(gif, len(frames), 'frames', os.path.getsize(gif) // 1024, 'KB;', png)
main()
