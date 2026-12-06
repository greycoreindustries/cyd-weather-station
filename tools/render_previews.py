#!/usr/bin/env python3
"""Mock-up renderer for the CYD pages (320x240, saved 2x) in both themes, using live data
for a sample location (Oklahoma City). Approximates the firmware layout; fonts differ slightly."""
import io, json, math, os, time, datetime as dt, urllib.request
from PIL import Image, ImageDraw, ImageFont
HERE = os.path.dirname(os.path.abspath(__file__)); OUT = os.path.join(HERE, "..", "previews")
CACHE = os.path.join(HERE, "preview_cache"); os.makedirs(CACHE, exist_ok=True); os.makedirs(OUT, exist_ok=True)
LAT, LON, PLACE = 35.4676, -97.5164, "OKLAHOMA CITY OK"
UA = {"User-Agent": "CYDWeatherStation-preview/1.0 (greycore)"}
CT = dt.timezone(dt.timedelta(hours=-6))
def get(url, name, binary=False):
    p = os.path.join(CACHE, name)
    if not os.path.exists(p) or time.time() - os.path.getmtime(p) > 3600:
        try:
            with urllib.request.urlopen(urllib.request.Request(url, headers=UA), timeout=40) as r: open(p, "wb").write(r.read())
        except Exception as e: print("fetch failed", url, e); return None
    d = open(p, "rb").read(); return d if binary else json.loads(d)
F = "/usr/share/fonts/truetype/dejavu/"
ORB = "/usr/share/fonts/truetype/sand-box/google/Orbitron/Orbitron-VariableFont_wght.ttf"
def font(path, size):
    try: return ImageFont.truetype(path, size)
    except Exception: return ImageFont.load_default()
THEMES = {
 "space": dict(bg=(0,0,0), fg=(255,255,255), dim=(160,164,168), line=(58,61,64), panel=(14,16,18), warn=(255,59,48), caution=(255,159,10), info=(58,141,255), low=(110,115,120), good=(48,209,88),
   title=font(F+"DejaVuSans-Bold.ttf", 12), body=font(F+"DejaVuSans.ttf", 11), small=font(F+"DejaVuSans.ttf", 8), big=font(ORB, 20), huge=font(ORB, 30)),
 "amber": dict(bg=(0,0,0), fg=(255,176,0), dim=(179,123,0), line=(74,51,0), panel=(20,12,0), warn=(255,42,26), caution=(255,106,0), info=(63,169,255), low=(122,90,26), good=(255,210,127),
   title=font(F+"DejaVuSansMono-Bold.ttf", 12), body=font(F+"DejaVuSansMono.ttf", 11), small=font(F+"DejaVuSansMono.ttf", 8), big=font(F+"DejaVuSansMono-Bold.ttf", 20), huge=font(F+"DejaVuSansMono-Bold.ttf", 34)),
}
class Scr:
    def __init__(s, th): s.t = THEMES[th]; s.im = Image.new("RGB", (320, 240), s.t["bg"]); s.d = ImageDraw.Draw(s.im)
    def txt(s, x, y, t, col="fg", f="body", anchor="la"): s.d.text((x, y), t, fill=s.t[col] if isinstance(col, str) else col, font=s.t[f], anchor=anchor)
    def bar(s, name, idx, alert=0):
        s.d.rectangle([0, 0, 319, 15], fill=s.t["warn"] if alert >= 3 else s.t["bg"])
        fg = (255,255,255) if alert >= 3 else s.t["fg"]
        s.txt(4, 2, name.upper(), fg); w = s.d.textlength(name.upper(), font=s.t["body"])
        for i in range(14): s.d.rectangle([4+w+8+i*5, 7, 4+w+10+i*5, 9], fill=fg if i == idx else s.t["line"])
        s.txt(316, 2, "21:47", fg, anchor="ra"); x = 268
        for i in range(4): s.d.rectangle([x+i*4, 13-(3+i*3), x+i*4+2, 13], fill=fg if i < 3 else s.t["line"])
        s.txt(262, 2, "9SAT", fg, anchor="ra"); s.txt(224, 2, "SD", "low", anchor="ra")
        if alert: s.d.polygon([(190,13),(196,2),(202,13)], fill=(255,255,255) if alert >= 3 else s.t["warn"])
        s.d.line([0, 15, 319, 15], fill=s.t["line"])
    def save(s, name): s.im.resize((640, 480), Image.NEAREST).save(os.path.join(OUT, name)); print("wrote", name)
def tloc(iso):
    return dt.datetime.fromisoformat(iso.replace("Z", "+00:00")).astimezone(CT)
# ------------------------------------------------------------------ data
pts = get(f"https://api.weather.gov/points/{LAT},{LON}", "points.json") or {}
fc = get(pts.get("properties", {}).get("forecast", "https://api.weather.gov/gridpoints/OUN/97,94/forecast"), "fc.json") or {}
periods = fc.get("properties", {}).get("periods", [])
om = get(f"https://api.open-meteo.com/v1/forecast?latitude={LAT}&longitude={LON}&current=temperature_2m,apparent_temperature,relative_humidity_2m,dew_point_2m,wind_speed_10m,wind_gusts_10m,wind_direction_10m,pressure_msl,cape,weather_code&hourly=temperature_2m,precipitation_probability,cape&forecast_hours=24&temperature_unit=fahrenheit&wind_speed_unit=mph&timezone=UTC&timeformat=unixtime", "om.json") or {}
aq = get(f"https://air-quality-api.open-meteo.com/v1/air-quality?latitude={LAT}&longitude={LON}&current=us_aqi,pm2_5,ozone&timezone=UTC", "aq.json") or {}
alerts = (get(f"https://api.weather.gov/alerts/active?point={LAT},{LON}", "alerts.json") or {}).get("features", [])
sbw = (get("https://mesonet.agron.iastate.edu/geojson/sbw.geojson", "sbw.json") or {}).get("features", [])
cells = (get("https://mesonet.agron.iastate.edu/geojson/nexrad_attr.geojson", "cells.json") or {}).get("features", [])
scales = get("https://services.swpc.noaa.gov/products/noaa-scales.json", "scales.json") or {}
kpf = get("https://services.swpc.noaa.gov/products/noaa-planetary-k-index-forecast.json", "kpf.json") or []
wind = get("https://services.swpc.noaa.gov/products/summary/solar-wind-speed.json", "wind.json") or [{}]
mag = get("https://services.swpc.noaa.gov/products/summary/solar-wind-mag-field.json", "mag.json") or [{}]
flare = get("https://services.swpc.noaa.gov/json/goes/primary/xray-flares-latest.json", "flare.json") or [{}]
ham = (get("https://www.hamqsl.com/solarxml.php", "ham.xml", True) or b"").decode()
start = (dt.datetime.now(dt.timezone.utc) - dt.timedelta(days=7)).strftime("%Y-%m-%d")
enlil = get(f"https://api.nasa.gov/DONKI/WSAEnlilSimulations?startDate={start}&api_key=DEMO_KEY", "enlil.json") or []
cmea = get(f"https://api.nasa.gov/DONKI/CMEAnalysis?startDate={start}&mostAccurateOnly=true&api_key=DEMO_KEY", "cmea.json") or []
qstart = (dt.datetime.now(dt.timezone.utc) - dt.timedelta(days=14)).strftime("%Y-%m-%d")
quakes = (get(f"https://earthquake.usgs.gov/fdsnws/event/1/query?format=geojson&latitude={LAT}&longitude={LON}&maxradiuskm=322&minmagnitude=2&starttime={qstart}&orderby=time&limit=60", "quakes.json") or {}).get("features", [])
geo = {}
exec(open(os.path.join(HERE, "geo_preview.py")).read()) if os.path.exists(os.path.join(HERE, "geo_preview.py")) else None
states = json.load(open(os.path.join(HERE, "states.json")))
def xmltag(t):
    import re; m = re.search(f"<{t}>([^<]*)</{t}>", ham); return m.group(1).strip() if m else "--"
def band(name, tod):
    import re; m = re.search(f'<band name="{name}" time="{tod}">([^<]*)<', ham); return m.group(1) if m else "--"
def compass(d): return ["N","NNE","NE","ENE","E","ESE","SE","SSE","S","SSW","SW","WSW","W","WNW","NW","NNW"][int((d % 360 + 11.25) / 22.5) % 16]
def dist(a1, o1, a2, o2):
    r = math.radians; h = math.sin(r(a2-a1)/2)**2 + math.cos(r(a1))*math.cos(r(a2))*math.sin(r(o2-o1)/2)**2; return 3958.8*2*math.atan2(math.sqrt(h), math.sqrt(1-h))
def brg(a1, o1, a2, o2):
    r = math.radians; y = math.sin(r(o2-o1))*math.cos(r(a2)); x = math.cos(r(a1))*math.sin(r(a2)) - math.sin(r(a1))*math.cos(r(a2))*math.cos(r(o2-o1)); return (math.degrees(math.atan2(y, x)) + 360) % 360
class View:
    def __init__(s, lat, lon, miles, x=0, y=16, w=320, h=224):
        s.lat0, s.lon0, s.x, s.y, s.w, s.h = lat, lon, x, y, w, h; s.pl = w / (miles / 69.05); s.po = s.pl * math.cos(math.radians(lat))
    def sx(s, lon): return s.x + s.w/2 + (lon - s.lon0) * s.po
    def sy(s, lat): return s.y + s.h/2 - (lat - s.lat0) * s.pl
    def bbox(s): return (s.lon0 - s.w/2/s.po, s.lat0 - s.h/2/s.pl, s.lon0 + s.w/2/s.po, s.lat0 + s.h/2/s.pl)
def draw_states(sc, v, col):
    for f in states["features"]:
        g = f["geometry"]; rings = g["coordinates"] if g["type"] == "Polygon" else [r for p in g["coordinates"] for r in p]
        for r in rings: sc.d.line([(v.sx(p[0]), v.sy(p[1])) for p in r], fill=sc.t[col], width=1)
def ring_of(geom):
    if not geom: return []
    c = geom["coordinates"]; return c[0][0] if geom["type"] == "MultiPolygon" else c[0]
SBWC = {"TO": "warn", "SV": "caution", "FF": "good", "EW": "caution"}
# ------------------------------------------------------------------ pages
def page_now(th):
    s = Scr(th); s.bar("Now", 0, 2 if alerts else 0)
    c = om.get("current", {}); s.txt(6, 20, f"{PLACE}  [G]", "dim", "small")
    t = f"{round(c.get('temperature_2m', 0))}"; s.txt(6, 26, t, "fg", "huge"); w = s.d.textlength(t, font=s.t["huge"])
    s.d.ellipse([6+w+3, 31, 6+w+9, 37], outline=s.t["fg"], width=2); s.txt(6+w+12, 30, "F", "dim")
    now = dt.datetime.now(CT); s.txt(314, 20, now.strftime("%H:%M"), "fg", "big", "ra"); s.txt(314, 50, now.strftime("%a %b %d").upper(), "dim", "small", "ra")
    s.txt(6, 68, periods[0]["shortForecast"] if periods else "--")
    s.d.line([0, 86, 319, 86], fill=s.t["line"])
    vals = [("FEELS", f"{round(c.get('apparent_temperature',0))}"), ("WIND", f"{compass(c.get('wind_direction_10m',0))} {round(c.get('wind_speed_10m',0))}MPH"), ("GUST", f"{round(c.get('wind_gusts_10m',0))}MPH"), ("CAPE J/KG", f"{round(c.get('cape',0))}"),
            ("HUMIDITY", f"{round(c.get('relative_humidity_2m',0))}%"), ("DEW PT", f"{round(c.get('dew_point_2m',0))}"), ("PRESSURE", f"{c.get('pressure_msl',0)*0.02953:.2f} IN"), ("UPDATED", now.strftime("%H:%M"))]
    for i, (k, v) in enumerate(vals):
        x, y = 6 + (i % 4) * 79, 90 + (i // 4) * 26; s.txt(x, y, k, "dim", "small"); s.txt(x, y + 9, v, "caution" if k.startswith("CAPE") and c.get("cape", 0) >= 1000 else "fg")
    if alerts:
        p = alerts[0]["properties"]; s.d.rectangle([0, 144, 319, 163], fill=s.t["warn"] if "Warning" in p["event"] else s.t["caution"])
        s.txt(6, 148, f"{p['event'].upper()} UNTIL {tloc(p.get('ends') or p['expires']).strftime('%H:%M')}", (0,0,0))
    else: s.d.rectangle([0, 144, 319, 163], outline=s.t["line"]); s.txt(6, 148, "NO ACTIVE ALERTS", "low")
    for i in range(1, 4): s.d.line([i*80, 174, i*80, 234], fill=s.t["line"])
    if len(periods) > 1: p = periods[1]; s.txt(4, 172, p["name"].upper(), "dim", "small"); s.txt(4, 184, str(p["temperature"]), "fg", "big"); s.txt(4, 214, f"{p['probabilityOfPrecipitation']['value'] or 0}% PRECIP", "info" if (p['probabilityOfPrecipitation']['value'] or 0) >= 60 else "dim", "small")
    a = aq.get("current", {}).get("us_aqi", -1); s.txt(84, 172, "AIR QUALITY", "dim", "small"); s.txt(84, 184, str(a), "good" if a <= 50 else "fg", "big"); s.txt(84, 216, "GOOD" if a <= 50 else "MODERATE", "good" if a <= 50 else "fg", "small")
    kp = 0
    for e in kpf:
        if dt.datetime.fromisoformat(e["time_tag"]).replace(tzinfo=dt.timezone.utc) <= dt.datetime.now(dt.timezone.utc): kp = e["kp"]
    s.txt(164, 172, "SPACE WX", "dim", "small"); s.txt(164, 184, f"KP{round(kp)}", "fg", "big"); s.txt(164, 216, f"G{scales.get('0',{}).get('G',{}).get('Scale','0')} R{scales.get('0',{}).get('R',{}).get('Scale','0')} S{scales.get('0',{}).get('S',{}).get('Scale','0')}", "dim", "small")
    s.txt(244, 172, "NEXT LAUNCH", "dim", "small"); s.txt(244, 190, "T-1D 17H", "fg"); s.txt(244, 208, "ONEWEB 21", "dim", "small"); s.txt(244, 220, "Go", "low", "small")
    s.save(f"now_{th}.png")
def page_radar(th):
    s = Scr(th); s.bar("Radar", 3, 2 if alerts else 0)
    v = View(LAT, LON, 120); W, S_, E, N = v.bbox(); bb = f"{W:.4f},{S_:.4f},{E:.4f},{N:.4f}"
    sat = get(f"https://gibs.earthdata.nasa.gov/wms/epsg4326/best/wms.cgi?SERVICE=WMS&REQUEST=GetMap&VERSION=1.1.1&LAYERS=GOES-East_ABI_GeoColor&STYLES=&SRS=EPSG:4326&BBOX={bb}&WIDTH=320&HEIGHT=224&FORMAT=image/jpeg", "sat.jpg", True)
    rdr = get(f"https://mesonet.agron.iastate.edu/cgi-bin/wms/nexrad/n0q.cgi?SERVICE=WMS&REQUEST=GetMap&VERSION=1.1.1&LAYERS=nexrad-n0q-900913&STYLES=&SRS=EPSG:4326&BBOX={bb}&WIDTH=320&HEIGHT=224&FORMAT=image/jpeg&BGCOLOR=0x000000", "rdr.jpg", True)
    if sat: s.im.paste(Image.open(io.BytesIO(sat)).convert("RGB"), (0, 16))
    if rdr:
        r = Image.open(io.BytesIO(rdr)).convert("RGB"); mask = r.point(lambda p: 255 if p > 40 else 0).convert("L")
        mask = Image.eval(r.convert("RGB").split()[0], lambda p: 0).point(lambda p: 0)
        px = r.load(); m = Image.new("L", r.size, 0); mp = m.load()
        for yy in range(r.size[1]):
            for xx in range(r.size[0]):
                a = px[xx, yy]
                if max(a) > 40: mp[xx, yy] = 255
        s.im.paste(r, (0, 16), m)
    draw_states(s, v, "dim")
    for f in sbw:
        ph = f["properties"]["phenomena"]
        if f["properties"]["significance"] == "W" and ph in SBWC: s.d.line([(v.sx(p[0]), v.sy(p[1])) for p in ring_of(f["geometry"])], fill=s.t[SBWC[ph]], width=2 if ph == "TO" else 1)
    for a in alerts:
        rr = ring_of(a.get("geometry"))
        if rr: s.d.line([(v.sx(p[0]), v.sy(p[1])) for p in rr], fill=s.t["warn"], width=2)
    cx, cy = v.sx(LON), v.sy(LAT)
    for i in (1, 2, 3):
        r = 20 * i * v.pl / 69.05; s.d.ellipse([cx-r, cy-r, cx+r, cy+r], outline=s.t["line"]); s.txt(cx+3, cy-r+2, f"{20*i}MI", "line", "small")
    s.d.ellipse([cx-4, cy-4, cx+4, cy+4], fill=s.t["fg"]); s.d.ellipse([cx-7, cy-7, cx+7, cy+7], outline=s.t["fg"])
    s.d.rectangle([26, 224, 92, 235], fill=s.t["fg"]); s.txt(30, 226, "SAT+RADAR", (0,0,0), "small")
    s.d.rectangle([100, 224, 140, 235], outline=s.t["fg"], fill=s.t["bg"]); s.txt(104, 226, "120MI", "fg", "small")
    s.d.rectangle([284, 224, 316, 235], outline=s.t["dim"], fill=s.t["bg"]); s.txt(288, 226, "21:45", "dim", "small")
    s.save(f"radar_{th}.png")
def page_vector(th):
    s = Scr(th); s.bar("Storm Vec", 4, 2 if alerts else 0)
    v = View(LAT, LON, 200)
    for lo in range(math.floor(v.bbox()[0]), math.ceil(v.bbox()[2]) + 1): s.d.line([v.sx(lo), 16, v.sx(lo), 240], fill=s.t["panel"])
    for la in range(math.floor(v.bbox()[1]), math.ceil(v.bbox()[3]) + 1): s.d.line([0, v.sy(la), 320, v.sy(la)], fill=s.t["panel"])
    draw_states(s, v, "dim")
    for f in sbw:
        ph = f["properties"]["phenomena"]
        if f["properties"]["significance"] == "W" and ph in SBWC: s.d.line([(v.sx(p[0]), v.sy(p[1])) for p in ring_of(f["geometry"])], fill=s.t[SBWC[ph]], width=2 if ph == "TO" else 1)
    for a in alerts:
        rr = ring_of(a.get("geometry"))
        if rr: s.d.line([(v.sx(p[0]), v.sy(p[1])) for p in rr], fill=s.t["warn"], width=2)
    cx, cy = v.sx(LON), v.sy(LAT)
    for i in (1, 2, 3):
        r = 25 * i * v.pl / 69.05; s.d.ellipse([cx-r, cy-r, cx+r, cy+r], outline=s.t["line"]); s.txt(cx+3, cy-r+2, f"{25*i}MI", "line", "small")
    n = 0
    for f in cells:
        lon, lat = f["geometry"]["coordinates"]; p = f["properties"]
        if dist(LAT, LON, lat, lon) > 150: continue
        n += 1; x, y = v.sx(lon), v.sy(lat); dbz = p["max_dbz"]; col = "warn" if dbz >= 60 or p["tvs"] != "NONE" else "caution" if dbz >= 50 else "fg" if dbz >= 40 else "dim"
        hd = math.radians((p["drct"] + 180) % 360); mph = p["sknt"] * 1.15078; kx = math.cos(math.radians(LAT)) * 69.17
        x2, y2 = v.sx(lon + math.sin(hd) * mph / kx), v.sy(lat + math.cos(hd) * mph / 69.05); s.d.line([x, y, x2, y2], fill=s.t["dim"])
        r = 4 if dbz >= 60 else 3 if dbz >= 50 else 2; s.d.ellipse([x-r, y-r, x+r, y+r], fill=s.t[col])
        if p["meso"] not in ("NONE", ""): s.d.ellipse([x-r-3, y-r-3, x+r+3, y+r+3], outline=s.t["caution"])
    s.d.ellipse([cx-4, cy-4, cx+4, cy+4], fill=s.t["fg"]); s.d.ellipse([cx-7, cy-7, cx+7, cy+7], outline=s.t["fg"])
    s.txt(4, 19, f"CELLS {n}  RANGE 100MI", "dim", "small")
    for i, (l, c) in enumerate([("TOR", "warn"), ("SVR", "caution"), ("FFW", "good"), ("TVS/MESO", "warn")]): s.txt(316, 19 + i * 10, l, c, "small", "ra")
    s.txt(4, 228, "NEXRAD STORM ATTRIBUTES (IEM) 21:44  TAP: RANGE", "low", "small")
    s.save(f"vector_{th}.png")
def page_space(th):
    s = Scr(th); s.bar("Space Wx", 7)
    sc0 = scales.get("0", {})
    for i, (k, nm) in enumerate([("G", "GEOMAG"), ("R", "RADIO"), ("S", "SOLAR RAD")]):
        v = int(sc0.get(k, {}).get("Scale") or 0); x = 4 + i * 50; c = "warn" if v >= 3 else "caution" if v else "good"
        s.d.rectangle([x, 20, x+45, 49], outline=s.t[c], fill=s.t[c] if v else None); s.txt(x+23, 35, f"{k}{v}", (0,0,0) if v else c, "title", "mm"); s.txt(x+23, 52, nm, "dim", "small", "ma")
    f0 = flare[0] if flare else {}; s.txt(162, 20, "X-RAY", "dim", "small"); s.txt(162, 30, f0.get("current_class", "--"), "fg", "big")
    s.txt(316, 20, "LAST FLARE", "dim", "small", "ra"); s.txt(316, 30, f0.get("max_class", "--"), "caution" if f0.get("max_class", "B")[0] == "M" else "fg", "body", "ra")
    cx, cy, cw, ch = 18, 66, 180, 62; s.d.rectangle([cx, cy, cx+cw, cy+ch], outline=s.t["line"])
    now = dt.datetime.now(dt.timezone.utc); arr = [e for e in kpf if dt.datetime.fromisoformat(e["time_tag"]).replace(tzinfo=dt.timezone.utc) >= now - dt.timedelta(hours=24)][:16]
    g1 = cy + ch - 5 * ch / 9
    for x in range(cx, cx + cw, 4): s.d.point((x, g1), fill=s.t["caution"])
    bw = cw / 16
    for i, e in enumerate(arr):
        h = e["kp"] * ch / 9; c = "warn" if e["kp"] >= 5 else "caution" if e["kp"] >= 4 else "fg"; x = cx + 1 + i * bw
        box = [x, cy + ch - 1 - h, x + bw - 2, cy + ch - 1]
        s.d.rectangle(box, fill=s.t[c]) if e["observed"] == "observed" else s.d.rectangle(box, outline=s.t[c])
    s.txt(cx, cy + ch + 2, "KP  24H OBSERVED | 24H FORECAST", "dim", "small")
    for i, (k, v) in enumerate([("SOLAR WIND", f"{wind[0].get('proton_speed','--')} KM/S"), ("BZ / BT", f"{mag[0].get('bz_gsm','--')} / {mag[0].get('bt','--')} NT"), ("R1 / S1 TOMORROW", f"{scales.get('1',{}).get('R',{}).get('MinorProb','--')}% / {scales.get('1',{}).get('S',{}).get('Prob','--')}%")]):
        s.txt(210, 64 + i * 26, k, "dim", "small"); s.txt(210, 73 + i * 26, v)
    s.d.line([0, 142, 319, 142], fill=s.t["line"])
    s.txt(4, 146, f"SFI {xmltag('solarflux')}   SSN {xmltag('sunspots')}   A {xmltag('aindex')}   K {xmltag('kindex')}   OVAL {xmltag('latdegree')}N")
    s.txt(4, 166, "HF BAND", "dim", "small"); s.txt(74, 166, "DAY", "dim", "small"); s.txt(120, 166, "NIGHT", "dim", "small")
    bc = {"Good": "good", "Fair": "caution", "Poor": "warn"}
    for i, (b, lb) in enumerate([("80m-40m", "80-40M"), ("30m-20m", "30-20M"), ("17m-15m", "17-15M"), ("12m-10m", "12-10M")]):
        y = 178 + i * 15; s.txt(4, y, lb); d, n = band(b, "day"), band(b, "night"); s.txt(74, y, d.upper(), bc.get(d, "low")); s.txt(120, y, n.upper(), bc.get(n, "low"))
    for i, (k, v) in enumerate([("GEOMAG FIELD", xmltag("geomagfield")), ("NOISE / MUF", f"{xmltag('signalnoise')} / {xmltag('muf')}"), ("VHF AURORA / ES NA", "BAND C / BAND C")]):
        s.txt(180, 166 + i * 26, k, "dim", "small"); s.txt(180, 175 + i * 26, v, "dim" if i == 2 else "fg")
    s.save(f"space_{th}.png")
def page_cme(th):
    s = Scr(th); s.bar("CME", 8)
    cx, cy, au = 104, 128, 62; d = (time.time() - 946728000) / 86400; le = (100.46 + 0.985609 * d) % 360
    pl = [("ME", .387, 252.25, 4.09233, "dim"), ("VE", .723, 181.98, 1.60213, "caution"), ("EARTH", 1, 100.46, .985609, "info"), ("MA", 1.524, 355.43, .524033, "warn")]
    for p in pl: r = p[1] * au; s.d.ellipse([cx-r, cy-r, cx+r, cy+r], outline=s.t["line"])
    cmes = {}
    for a in cmea:
        if (a.get("speed") or 0) >= 250: cmes[a["associatedCMEID"]] = dict(t21=a["time21_5"], lon=a["longitude"] or 0, half=a["halfAngle"] or 20, speed=a["speed"], earth=None, gb=False)
    for e in enlil:
        i = e["cmeInputs"][0]; c = cmes.setdefault(i["CMEID"], dict(t21=i["time21_5"], lon=i["longitude"] or 0, half=i["halfAngle"] or 20, speed=i["speed"], earth=None, gb=False))
        c["earth"] = e.get("estimatedShockArrivalTime"); c["gb"] = e.get("isEarthGB")
    now = time.time()
    for c in cmes.values():
        t21 = dt.datetime.fromisoformat(c["t21"].replace("Z", "+00:00")).timestamp(); r = 0.1 + c["speed"] * (now - t21) / 1.496e8
        if not (0.1 <= r <= 1.75): continue
        col = "caution" if c["earth"] and c["gb"] else "warn" if c["earth"] else "fg"
        for a in range(int(-c["half"]), int(c["half"]) + 1, 2):
            ang = math.radians(c["lon"] + a); x, y = cx + r * au * math.sin(ang), cy + r * au * math.cos(ang)
            if x < 208: s.d.ellipse([x-1, y-1, x+1, y+1], fill=s.t[col])
    for n, a, L0, rate, col in pl:
        rel = math.radians(((L0 + rate * d) % 360) - le); x, y = cx + a * au * math.sin(rel), cy + a * au * math.cos(rel)
        rr = 4 if a == 1 else 3; s.d.ellipse([x-rr, y-rr, x+rr, y+rr], fill=s.t[col]); s.txt(x+5, y+2, n, col, "small")
    s.d.ellipse([cx-6, cy-6, cx+6, cy+6], fill=s.t["caution"]); s.d.ellipse([cx-8, cy-8, cx+8, cy+8], outline=s.t["caution"])
    s.txt(4, 18, "INNER SOLAR SYSTEM  (EARTH FIXED BELOW SUN)", "low", "small")
    s.d.line([208, 16, 208, 240], fill=s.t["line"]); x, y = 212, 20; s.txt(x, y, "CMEs  LAST 7 DAYS", "dim", "small"); y += 12
    lst = sorted(cmes.values(), key=lambda c: c["t21"], reverse=True)
    nxt = [c for c in lst if c["earth"]]
    if nxt:
        c = nxt[0]; s.d.rectangle([x-2, y, 319, y+39], fill=s.t["caution" if c["gb"] else "warn"]); s.txt(x, y+2, "EARTH GLANCING BLOW" if c["gb"] else "EARTH IMPACT", (0,0,0), "small")
        s.txt(x, y+13, tloc(c["earth"]).strftime("%a %H:%M").upper(), (0,0,0)); y += 44
    for c in lst:
        if y > 210: break
        s.txt(x, y, tloc(c["t21"]).strftime("%m-%d %H:%M"), "fg", "small"); s.txt(x, y+9, f"{int(c['speed'])}KM/S {'W' if c['lon']>=0 else 'E'}{abs(int(c['lon']))} HW{int(c['half'])}", "dim", "small")
        s.txt(x, y+18, f"ARR {tloc(c['earth']).strftime('%m-%d %H:%M')}" if c["earth"] else "NO EARTH ARRIVAL", ("caution" if c["gb"] else "warn") if c["earth"] else "low", "small"); y += 30
    if not lst: s.txt(x, y, "NONE", "low")
    s.txt(316, 230, "NASA DONKI / WSA-ENLIL", "low", "small", "ra")
    s.save(f"cme_{th}.png")
def page_sun(th):
    s = Scr(th); s.bar("Sun", 9)
    img = get("https://sdo.gsfc.nasa.gov/assets/img/latest/f_211_193_171_256.jpg", "sdo.jpg", True)
    if img: s.im.paste(Image.open(io.BytesIO(img)).convert("RGB").crop((16, 16, 240, 240)), (0, 16))
    s.txt(230, 22, "AIA 211/", "fg", "title"); s.txt(230, 36, "193/171", "fg", "title"); s.txt(230, 54, "SDO COMPOSITE", "dim", "small"); s.txt(230, 64, "CORONA", "dim", "small")
    for i, (k, v) in enumerate([("X-RAY", flare[0].get("current_class", "--") if flare else "--"), ("KP", "3"), ("SUNSPOTS", xmltag("sunspots"))]): s.txt(230, 96 + i * 26, k, "dim", "small"); s.txt(230, 105 + i * 26, v)
    s.txt(230, 216, "1/9  TAP: NEXT", "low", "small"); s.save(f"sun_{th}.png")
def page_quakes(th):
    s = Scr(th); s.bar("Quakes", 10); v = View(LAT, LON, 440, 0, 16, 320, 194)
    draw_states(s, v, "line"); cx, cy = v.sx(LON), v.sy(LAT)
    for i in (1, 2): r = 100 * i * v.pl / 69.05; s.d.ellipse([cx-r, cy-r, cx+r, cy+r], outline=s.t["line"]); s.txt(cx+3, cy-r+2, f"{100*i}MI", "line", "small")
    now = time.time()
    for f in reversed(quakes):
        m = f["properties"]["mag"] or 0; lon, lat = f["geometry"]["coordinates"][:2]; x, y = v.sx(lon), v.sy(lat); r = 2 + (m - 2) * 3
        col = s.t["warn" if m >= 5 else "caution" if m >= 4 else "fg" if m >= 3 else "dim"]
        if now - f["properties"]["time"] / 1000 < 86400: s.d.ellipse([x-r, y-r, x+r, y+r], fill=col)
        else: s.d.ellipse([x-r, y-r, x+r, y+r], outline=col)
    s.d.ellipse([cx-4, cy-4, cx+4, cy+4], fill=s.t["fg"])
    s.d.rectangle([0, 210, 319, 239], fill=s.t["bg"]); s.d.line([0, 210, 319, 210], fill=s.t["line"])
    s.txt(4, 19, f"200 MI RADIUS  {len(quakes)} EVENTS  M2+  14 DAYS", "dim", "small"); s.txt(316, 19, "FILLED = LAST 24H", "low", "small", "ra")
    if quakes:
        q = quakes[0]["properties"]; h = int((now - q["time"] / 1000) / 3600); s.txt(4, 213, f"LATEST M{q['mag']:.1f} {h}H AGO"); s.txt(4, 229, q["place"], "dim", "small")
        s.txt(316, 213, f"MAX M{max(f['properties']['mag'] or 0 for f in quakes):.1f}", "fg", "body", "ra")
    s.txt(316, 229, "TAP: LOCAL / CONUS", "low", "small", "ra"); s.save(f"quakes_{th}.png")
def page_map(th):
    s = Scr(th); s.bar("Map", 5)
    for x in range(10, 320, 48): s.d.line([x, 16, x, 240], fill=s.t["line"])
    for y in range(30, 240, 48): s.d.line([0, y, 320, y], fill=s.t["line"])
    trk = [(60, 200), (80, 185), (95, 170), (120, 160), (140, 150), (155, 135), (160, 128)]
    s.d.line(trk, fill=s.t["info"], width=2)
    hx, hy = 60, 200; s.d.polygon([(hx-6, hy-1), (hx, hy-7), (hx+6, hy-1)], fill=s.t["caution"]); s.d.rectangle([hx-4, hy-1, hx+4, hy+5], fill=s.t["caution"])
    for (x, y, n, sel) in [(230, 70, "WP01", True), (110, 60, "WP02", False)]:
        c = s.t["warn" if sel else "fg"]; s.d.polygon([(x, y-6), (x-5, y), (x, y+6), (x+5, y)], fill=c); s.txt(x+7, y-4, n, "warn" if sel else "fg", "small")
    for k in range(0, 20, 2): s.d.line([160 + (230-160)*k/20, 128 + (70-128)*k/20, 160 + (230-160)*(k+1)/20, 128 + (70-128)*(k+1)/20], fill=s.t["warn"])
    s.d.polygon([(166, 122), (156, 128), (162, 134)], fill=s.t["fg"])
    s.d.rectangle([6, 200, 54, 202], fill=s.t["fg"]); s.txt(6, 188, "100M", "fg", "small")
    for i, l in enumerate(["+", "-", "@"]): s.d.rectangle([250, 22 + i * 32, 279, 49 + i * 32], outline=s.t["line"], fill=s.t["fg"] if l == "@" else None); s.txt(265, 35 + i * 32, l, (0,0,0) if l == "@" else "fg", "body", "mm")
    s.txt(4, 19, "Z17 GRID (NO TILES)", "dim", "small")
    s.d.rectangle([0, 210, 319, 239], fill=s.t["bg"]); s.d.line([0, 210, 319, 210], fill=s.t["line"])
    s.txt(4, 212, "WP01 0.21MI 049 NE", "warn"); s.txt(4, 228, "HOME 0.15MI 225 SW", "caution", "small"); s.txt(316, 214, "3MPH", "fg", "small", "ra"); s.txt(316, 228, "TRK 7 PTS", "dim", "small", "ra")
    s.save(f"map_{th}.png")
def page_takeover(th):
    s = Scr(th); s.d.rectangle([0, 0, 319, 239], fill=(220, 0, 0)); W = (255, 255, 255)
    s.d.text((160, 18), "TORNADO WARNING", fill=W, font=font(F+"DejaVuSans-Bold.ttf", 24), anchor="ma")
    s.d.text((8, 66), "8.2MI WSW OF YOU", fill=W, font=font(F+"DejaVuSans-Bold.ttf", 16))
    s.d.text((8, 98), "UNTIL 21:45  MOVING NE 35MPH", fill=W, font=THEMES[th]["body"])
    s.d.text((8, 140), "TAKE SHELTER NOW", fill=W, font=font(F+"DejaVuSans-Bold.ttf", 16)); s.d.text((8, 170), "LOWEST FLOOR, INTERIOR ROOM", fill=W, font=THEMES[th]["body"])
    s.d.text((8, 222), "TAP TO ACKNOWLEDGE", fill=W, font=THEMES[th]["body"])
    s.d.rectangle([190, 120, 313, 231], outline=W); s.d.polygon([(200, 200), (215, 140), (262, 132), (255, 190)], outline=W); s.d.line([(200, 200), (215, 140), (262, 132), (255, 190), (200, 200)], fill=W, width=2)
    s.d.ellipse([281, 175, 289, 183], fill=W); s.d.ellipse([278, 172, 292, 186], outline=W); s.d.text((302, 124), "N", fill=W, font=THEMES[th]["small"])
    s.save(f"takeover_{th}.png")
def page_grok(th):
    s = Scr(th); s.bar("Grok", 13); s.txt(4, 20, "REPLY", "good", "small"); s.txt(316, 20, "21:46", "dim", "small", "ra")
    s.txt(4, 32, "Should I worry about the storms near me right now?", "dim", "small"); s.d.rectangle([0, 44, 319, 171], outline=s.t["line"])
    reply = ["The strongest cells are 40+ miles west and moving", "northeast near 35 mph, so they reach you in about", "an hour if they hold together. No tornado warning", "covers you right now, but keep this page handy and", "plan to be inside by 10:45 PM."]
    for i, l in enumerate(reply): s.txt(6, 48 + i * 16, l)
    for i, l in enumerate(["FORECAST", "STORM?", "SPACE WX", "TONIGHT", "OUTSIDE?", "TYPE..."]):
        x, y = [24, 116, 208][i % 3], [176, 208][i // 3]; c = "info" if i == 5 else "fg"
        s.d.rectangle([x, y, x + 87, y + 29], outline=s.t["line"]); s.txt(x + 44, y + 15, l, c, "body", "mm")
    s.save(f"grok_{th}.png")
for th in THEMES:
    for fn in (page_now, page_radar, page_vector, page_space, page_cme, page_sun, page_quakes, page_map, page_takeover, page_grok):
        try: fn(th)
        except Exception as e: import traceback; traceback.print_exc()
