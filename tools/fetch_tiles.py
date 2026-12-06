#!/usr/bin/env python3
"""Pre-fetch map tiles for the MAP page onto the SD card as /tiles/{z}/{x}/{y}.jpg.

The CYD decodes baseline JPEG only, so PNG tiles are converted (needs Pillow: pip install pillow).

    python3 tools/fetch_tiles.py --lat 35.4676 --lon -97.5164 --radius-km 3 --zooms 14-17 \
        --url "https://YOUR-TILE-SERVER/{z}/{x}/{y}.png" --out /media/SDCARD

Check the terms of the tile server you use. openstreetmap.org's volunteer servers do NOT allow
bulk/offline downloading (https://operations.osmfoundation.org/policies/tiles/). Use a provider
whose plan allows offline caching (e.g. MapTiler, Thunderforest, Stadia with an API key) or render
your own tiles. The script caps the job at --max tiles and waits --delay seconds between requests.
"""
import argparse, io, math, os, sys, time, urllib.request
def deg2tile(lat, lon, z):
    n = 2 ** z; x = int((lon + 180) / 360 * n); r = math.radians(lat)
    y = int((1 - math.log(math.tan(r) + 1 / math.cos(r)) / math.pi) / 2 * n); return x, y
ap = argparse.ArgumentParser()
ap.add_argument("--lat", type=float, required=True); ap.add_argument("--lon", type=float, required=True)
ap.add_argument("--radius-km", type=float, default=3); ap.add_argument("--zooms", default="14-17")
ap.add_argument("--url", required=True, help="template with {z} {x} {y}"); ap.add_argument("--out", required=True, help="SD card root")
ap.add_argument("--max", type=int, default=1500); ap.add_argument("--delay", type=float, default=0.25)
ap.add_argument("--ua", default="CYDWeatherStation-tilefetch/1.0 (personal offline use)")
a = ap.parse_args()
from PIL import Image
z0, z1 = (int(v) for v in a.zooms.split("-")) if "-" in a.zooms else (int(a.zooms),) * 2
dlat = a.radius_km / 110.57; dlon = a.radius_km / (111.32 * math.cos(math.radians(a.lat)))
jobs = []
for z in range(z0, z1 + 1):
    x0, y0 = deg2tile(a.lat + dlat, a.lon - dlon, z); x1, y1 = deg2tile(a.lat - dlat, a.lon + dlon, z)
    jobs += [(z, x, y) for x in range(x0, x1 + 1) for y in range(y0, y1 + 1)]
print(f"{len(jobs)} tiles"); 
if len(jobs) > a.max: sys.exit(f"too many tiles (> --max {a.max}); shrink --radius-km or --zooms")
for i, (z, x, y) in enumerate(jobs):
    p = os.path.join(a.out, "tiles", str(z), str(x), f"{y}.jpg")
    if os.path.exists(p): continue
    os.makedirs(os.path.dirname(p), exist_ok=True)
    req = urllib.request.Request(a.url.format(z=z, x=x, y=y), headers={"User-Agent": a.ua})
    try:
        data = urllib.request.urlopen(req, timeout=30).read()
        Image.open(io.BytesIO(data)).convert("RGB").save(p, "JPEG", quality=80, progressive=False, optimize=True)
    except Exception as e: print("fail", z, x, y, e)
    if i % 50 == 0: print(f"{i}/{len(jobs)}")
    time.sleep(a.delay)
print("done")
