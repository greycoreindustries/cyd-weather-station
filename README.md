# CYD Weather Station (Greycore Industries)

Firmware for the **Elegoo CYD** (ESP32-2432S028R style, USB-C) with a **GY-NEO6MV2 GPS**. It's built for tornado country: loud NWS warnings, radar over satellite, storm-cell tracks, space weather, earthquakes, Starlink/ISS passes, SpaceX launches, a walking map with home/waypoints, and a Grok Bot ask button.

> **Version 1.0.0.** This is the code from development updates 7 to 9 (internal firmware strings 1.0.7 to 1.0.9), and it has been **tested and confirmed working on the Elegoo ESP32-32E CYD**. It builds with PlatformIO for all three display variants and as an Arduino IDE 2.x sketch (see [arduino/CYDWeather/ARDUINO_IDE.md](arduino/CYDWeather/ARDUINO_IDE.md)). See [CHANGELOG.md](CHANGELOG.md) for what changed.

![The Grok page with the animated Grok face: idle, typing, listening, thinking, reply, error and confused states](previews/cyd-grokface-preview.png)

> If you use the Arduino IDE, open `arduino/CYDWeather/CYDWeather.ino`. Re-generate that folder after editing the PlatformIO sources with `python3 tools/make_arduino_ide.py`.

---

## 1. Hardware and wiring

| Part | Pins (from `include/config.h`) |
|---|---|
| Display ILI9341 (HSPI) | SCLK 14, MOSI 13, MISO 12, CS 15, DC 2, RST = EN, backlight 21 |
| Touch XPT2046 (software SPI) | CLK 25, DIN 32, DOUT 39, CS 33, IRQ 36 |
| microSD (VSPI) | SCK 18, MISO 19, MOSI 23, CS 5 |
| RGB LED (active low) | Elegoo ESP32-32E: R 22, G 16, B 17. Classic ESP32-2432S028R: R 4, G 16, B 17 (`CYD_BOARD_ELEGOO` in `config.h`, 1 by default) |
| IO34 | Elegoo board: battery-voltage divider. Classic board: light sensor (LDR) |
| Speaker connector (optional beeps) | 26 |
| **GPS GY-NEO6MV2** | GPS **TX → IO35** (expansion connector). On the classic CYD, IO22 (CN1) is listened to as well. GPS RX not needed, VCC → 3.3 V, GND → GND (9600 baud) |

The touch controller has **its own SPI pins**, separate from the display bus, so the SD card can keep VSPI.

The ESP32 has no PSRAM, so every image is decoded straight from the network or the SD card, 16 pixels at a time.

**Display variants.** Some USB-C CYDs ship an **ST7789** panel instead of the ILI9341, or an ILI9341 with inverted colours. If the picture is mirrored, garbled or colour-negative, flash a different environment:

| Environment | Use when |
|---|---|
| `cyd` (default) | Standard ILI9341 |
| `cyd_inverted` | Black looks white or colours look like a negative |
| `cyd_st7789` | ST7789 "CYD2USB" boards |

In the Arduino IDE sketch, uncomment the matching `#define` at the top of `config.h` instead (`CYD_INVERT` and/or `CYD_PANEL_ST7789`).

## 2. SD card (recommended, optional)

Use a FAT32 microSD card of **32 GB or smaller**. Copy the contents of `sd_card_template/` to the card root:

```
/cyd/waypoints.csv        home + waypoints (name,lat,lon). The device keeps this in sync.
/cyd/track/YYYYMMDD.csv   GPS breadcrumb log, one file per day
/cyd/cache/               cached radar, satellite and solar images plus the TLE cache (safe to delete)
/tiles/{z}/{x}/{y}.jpg    USGS topo map tiles, cached automatically as you browse the Map page
```

**Without a card** everything still works except:
- The MAP page still shows USGS topo tiles while WiFi is up, but it downloads them again on each visit, and it shows a grid when WiFi is down.
- Images are downloaded again on every visit instead of coming from the cache.
- Satellite TLEs are fetched again after each reboot.
- Points live only in flash memory (NVS), so there is no CSV to edit.

**Map tiles.** The Map page downloads USGS National Map topo tiles by itself when WiFi is up. To pre-load an area, `tools/fetch_tiles.py` downloads a small area, converts the tiles to JPEG and writes them in the layout above. Use a tile provider whose terms allow offline caching. The openstreetmap.org servers do **not** allow bulk downloads.

## 3. Setup

1. `cp include/secrets.example.h include/secrets.h`, then fill it in. `secrets.h` is git-ignored, so never commit it.
   - `GROK_WEBHOOK` and `GROKBOT_SENDER_KEY`: in the Grok Bot app, open the desk-buddy webhook routine and copy the webhook URL and sender key.
   - `NTFY_TOPIC`: use the same reply topic as the desk buddy. Pick a long random name and treat it like a password.
   - `NASA_API_KEY`: `DEMO_KEY` works (30 requests an hour, 50 a day). A free key from https://api.nasa.gov is better.
   - `UA_CONTACT`: your email or website. api.weather.gov asks every client to identify itself.
2. Build and flash: `pio run -e cyd -t upload` (or `-e cyd_inverted` / `-e cyd_st7789`), then run `pio device monitor` to watch the logs.
3. On first boot, with no saved WiFi, the **WiFi screen** opens. Tap a network and type the password on the on-screen keyboard.
4. If touches land in the wrong place: long-press, then **SETTINGS → CALIBRATE TOUCH**. Hold the **BOOT** button at power-up to start touch calibration too.
5. **Serial Monitor fallback** (115200 baud, line ending "Newline"): if the touch screen is dead or badly calibrated, type `help`, `wifi` (scan, pick a network by number, type the password), `cal`, `touch` or `status`.

## 4. Controls

The old on-screen **colour** and **theme** buttons are gone. The whole screen is content now.

| Gesture | Action |
|---|---|
| Swipe left or right, or tap the left or right **edge** (22 px) | Next or previous page |
| Tap the **`[<]` / `[>]` boxes** in the status bar | Previous or next page |
| Tap the rest of the **status bar** at the top | Page picker (jump to any page; drag the list or use the 44 px scroll bar on the right to scroll) |
| **Long-press** anywhere (0.7 s) | Page actions plus **THEME**, **SETTINGS** and **WIFI** |
| Swipe up or down | Scroll lists or zoom maps, depending on the page |

The status bar shows the page name, page dots, an alert triangle (it flashes red for warnings), SD, GPS satellites, WiFi bars and the clock.

**Settings** (long-press → SETTINGS): theme, units, WiFi, location mode (AUTO = GPS, then home, then city; HOME; or pick from a list of about 34 cities), brightness (automatic from the LDR, or fixed), alert sound, a test tornado screen, touch calibration, refresh all, and an about/status screen that shows heap and the HTTP result of every feed.

## 5. What's in v1.0.0

- **USGS topo map tiles** on the Map page, fetched on demand over one TLS session and cached on the SD card, so each tile is downloaded once. Home and waypoints are drawn on the Map page and on the Radar and Storm Vector overlays.
- **GPS waypoint buttons:** RESET HOME, ADD WAYPT and CLEAR WPTS (double-tap to confirm) on the GPS page.
- **Temperature colours and weather icons** on the Now page: the temperature is blue under 40 °F, blue-green 40-60, green 60-80, yellow 80-90, orange 90-100 and red above 100. An icon shows thunderstorm, freezing rain/ice, snow or rain (bright when it is falling now, dim when it only comes from the forecast text).
- **Per-source refresh:** each feed is polled on its own schedule instead of one fast timer, and faster when a watch or warning is near or its page is open (details in `include/config.h`).
- **Grok Bot integration over ntfy:** one streaming ntfy subscription waits for the reply instead of polling every few seconds, gives up after 4 minutes with a message, and cleans the reply to plain ASCII.
- **Launch Library 2 rate-limit handling:** one request usually covers both the Starship and SpaceX cards, a 429 backs off for an hour, and a failure shows "LL2 RATE LIMIT" or "LL2 ERROR n" instead of "none".
- **Header and page picker:** `[<]` / `[>]` boxes in the status bar step through pages, and the picker has a 44 px scroll bar. A tap has to be short and still; anything that moves is a drag.
- **Animated Grok face:** 72 px on the Grok page and 40 px in its keyboard (animation style credit: Benji Taylor, in the source headers).
- **Stability:** the network task runs on core 1 so it can't starve the core 0 watchdog, and every network read is bounded by a byte cap and a deadline and yields while it waits.

## 6. Pages

| # | Page | What it shows | Taps |
|---|---|---|---|
| 1 | **Now** | Temperature, clock, conditions, feels-like, wind/gust, CAPE, humidity, dew point, pressure, alert banner, next period, AQI, Kp/G-R-S, next launch countdown | Banner → Alerts. Tiles → their pages. Top area → location |
| 2 | **Forecast** | 24 h chart (temperature line, rain % bars, CAPE ticks), NWS 7-day periods, AQI. Pollen is shown only if available (see notes) | Swipe to scroll; tap a period for details |
| 3 | **Alerts** | NWS alerts for your point, colour-coded, with storm motion; IEM storm-based warnings within 150 mi with distance and direction | Tap an alert for its full text |
| 4 | **Radar** | GOES-East GeoColor satellite with the NEXRAD mosaic keyed on top, plus state lines, warning polygons, range rings and you | Tap the mode chip (SAT+RADAR / RADAR / SATELLITE), the range chip, or the image to zoom |
| 5 | **Storm Vec** | Technical view: warning polygons, NEXRAD storm cells sized and coloured by dBZ, TVS and meso markers, hail size, 30/60 min motion vectors, range rings, state lines, graticule. A bar shows the next cell **due to pass within 6 mi, with an ETA** | Tap to change range |
| 6 | **Map** | Walking map on **USGS National Map topo tiles** (downloaded on demand, cached on the SD card as `/tiles/{z}/{x}/{y}.jpg`, US coverage; a grid when offline or outside the US): you (with a heading arrow), breadcrumb track, home, waypoints, a dashed line to the selected waypoint, distance and bearing to it and to home, scale bar | + / − / follow buttons. Tap a waypoint to select it. Tap elsewhere to pan. **Long-press: Set Home, Add Waypoint (GPS fix), Add Waypoint at the pressed point, Next/Delete waypoint, Clear track** |
| 7 | **GPS** | Coordinates (decimal and DMS), altitude, speed, course, HDOP, satellites used/in view, fix age, a compass with arrows to home and the selected waypoint, and a wiring hint if no NMEA data arrives. Buttons along the bottom: **RESET HOME**, **ADD WAYPT** (WP01, WP02 ...) and **CLEAR WPTS** (tap twice to confirm) | **Long-press: Set Home, Add Waypoint, Next Waypoint, Clear Home, Clear waypoints** |
| 8 | **Space Wx** | NOAA G/R/S scales, X-ray class and latest flare, Kp bars (24 h observed + 24 h forecast), solar wind speed, Bz/Bt, tomorrow's R1/S1 odds, SFI/SSN/A/K/aurora oval latitude, HF band table day/night, VHF aurora/E-skip, noise, MUF | none |
| 9 | **CME** | Drawn on the device: top-down inner solar system (Sun, Mercury, Venus, Earth, Mars) with each CME as an arc at its current distance and direction. Earth-directed ones are red (amber for a glancing blow). A list shows speed, direction and predicted Earth arrival, with a countdown to the next arrival | none |
| 10 | **Sun** | Image carousel: SDO AIA 211/193/171 composite, AIA 193, AIA 304, AIA 171, HMI sunspots, LASCO C2, LASCO C3, OVATION aurora north/south | Tap or swipe for the next image |
| 11 | **Quakes** | USGS M2+ within 200 mi (14 days), or CONUS M2.5+ (3 days). Circles are scaled and coloured by magnitude; filled = last 24 h | Tap to toggle local / CONUS |
| 12 | **Sky** | World map with ground tracks and live positions of the ISS and the newest **Starlink trains**, plus the next passes over 10° with "visible" flags | none |
| 13 | **Launch** | Next **Starship** flight with a live countdown, and the next 5 SpaceX launches | none |
| 14 | **Grok** | Preset questions and **TYPE...** with an on-screen keyboard. The device attaches your location, conditions, alerts, Kp and next pass. The reply arrives through ntfy. A **72 px animated Grok face** sits at the top right: listening after you send, three bouncing dots while it waits, happy when the reply arrives, confused on timeout, sad on an error. The keyboard has a smaller **40 px** face that watches the text and hops with each key | Tap the reply to read it full screen. Swipe the reply to scroll. Tap the face to poke it |

### Severe weather behaviour
- **Full-screen takeover** (flashing red/black, backlight pulsing, red LED, beeps if a speaker is connected): any NWS **Tornado Warning, Severe Thunderstorm Warning, Extreme Wind Warning or Tornado Emergency** covering your point, **or** any tornado-warning polygon within **10 mi** of you (IEM). The screen shows distance and direction to the polygon (or "YOU ARE IN THE WARNING"), storm motion, expiry, and a mini map of the polygon relative to you. Tap to acknowledge. Updates to the same warning (same VTEC event) don't re-trigger it; a new warning does.
- **Red banner, flashing status-bar triangle and slow red LED blink**: any other warning, or a tornado warning within 40 mi.
- **Orange**: watches, or a severe thunderstorm warning within 15 mi.
- **Blue**: advisories.
- Thresholds are in `config.h` (`TOR_TAKEOVER_MI`, `TOR_BANNER_MI`, `SVR_BANNER_MI`).
- **Don't rely on this as your only warning source.** Keep a NOAA weather radio or phone alerts. The device depends on WiFi and on third-party servers.

### Themes
- **Mission (default):** black, white and greys, thin lines, uppercase sans labels, Orbitron numerals. The look is SpaceX-inspired, with no logos.
- **Greycore Amber:** amber `#FFB000` phosphor on black, monospace titles, 7-segment numerals.
- In both themes **red = warning, orange = watch/caution, blue = advisory/info, grey or dim amber = low importance**. Green (pale amber in the amber theme) means good.

## 7. Data sources (all checked with curl on 2026-12-05)

| Feed | Endpoint | Key / terms |
|---|---|---|
| NWS point lookup | `https://api.weather.gov/points/{lat},{lon}` | No key. **User-Agent with contact required** |
| NWS forecast | `forecast` URL returned by /points | same |
| NWS alerts | `https://api.weather.gov/alerts/active?point={lat},{lon}` | same. Polled every **60 s** |
| Storm-based warnings (nearby) | `https://mesonet.agron.iastate.edu/geojson/sbw.geojson` | IEM, free; please be gentle (120 s) |
| NEXRAD storm cells | `https://mesonet.agron.iastate.edu/geojson/nexrad_attr.geojson` (~270 KB, streamed and filtered) | IEM |
| Radar image | IEM WMS `cgi-bin/wms/nexrad/n0q.cgi ... FORMAT=image/jpeg&BGCOLOR=0x000000` | IEM |
| Satellite image | NASA GIBS WMS `GOES-East_ABI_GeoColor` (JPEG) | NASA open data |
| Current, hourly, CAPE | `https://api.open-meteo.com/v1/forecast` | Free for non-commercial use, no key |
| Air quality | `https://air-quality-api.open-meteo.com/v1/air-quality` | same. **Pollen comes back null for US points** (CAMS Europe only), so the page falls back to AQI |
| NOAA scales, Kp, solar wind, flares | `services.swpc.noaa.gov/products/noaa-scales.json`, `.../noaa-planetary-k-index-forecast.json`, `.../summary/solar-wind-speed.json`, `.../summary/solar-wind-mag-field.json`, `.../json/goes/primary/xray-flares-latest.json` | Public domain |
| HF band conditions | `https://www.hamqsl.com/solarxml.php` (N0NBH) | Free; credit N0NBH; polled every 30 min |
| CMEs | `https://api.nasa.gov/DONKI/CMEAnalysis` and `.../WSAEnlilSimulations` | `DEMO_KEY` or your key; polled every 3 h |
| SDO imagery | `https://sdo.gsfc.nasa.gov/assets/img/latest/f_211_193_171_256.jpg`, `latest_256_0193.jpg`, `latest_256_0304.jpg`, `latest_256_0171.jpg`, `latest_256_HMIIC.jpg` (256 px, baseline JPEG) | NASA |
| Corona | `https://soho.nascom.nasa.gov/data/realtime/c2/512/latest.jpg`, `.../c3/512/latest.jpg` | ESA/NASA SOHO |
| Aurora | `https://services.swpc.noaa.gov/images/animations/ovation/north/latest.jpg` (and `south`) | NOAA |
| Earthquakes | `https://earthquake.usgs.gov/fdsnws/event/1/query?format=geojson&latitude=..&longitude=..&maxradiuskm=322&minmagnitude=2` | USGS, public domain |
| Satellites | Celestrak `gp.php?CATNR=25544&FORMAT=tle` and `gp.php?GROUP=starlink&FORMAT=tle` (~1.7 MB, streamed; only the newest launches kept) | Free; **no more than about once per update**: we fetch daily and cache on SD |
| Launches | `https://ll.thespacedevs.com/2.3.0/launches/upcoming/?lsp__name=SpaceX&mode=list&hide_recent_previous=true` and `?search=Starship` | Free tier is 15 requests an hour; we use 2 an hour |
| USGS topo tiles | `basemap.nationalmap.gov` USGSTopo tile service | USGS, public domain |
| Grok Bot | Webhook URL (`GROK_WEBHOOK`) with a Bearer sender key; replies on `ntfy.sh/<topic>` | URL and key in `secrets.h` |

Checked and **not used**: `services.swpc.noaa.gov/products/solar-wind/plasma-2-hour.json` and `mag-2-hour.json` now return 404. Celestrak `GROUP=last-30-days` returns "No GP data found". NWS RIDGE GIFs work, but GIF decoding plus their fixed 600×550 frame was a poor fit, so the WMS radar is used instead.

## 8. How it fits in 300 KB of RAM

- One HTTPS request at a time (a mutex). A background task on core 1 (priority 1) runs a scheduler, and each feed has its own refresh interval (see the table in `include/config.h`): alerts every 2 min (1 min when a watch or warning is near), nearby storm warnings every 3 min (90 s when active), storm cells every 5 or 15 min, current conditions on each Open-Meteo 15-minute slot, forecast hourly, and slower feeds up to daily.
- Big JSON feeds are parsed **one array element at a time** with ArduinoJson filters, so the 270 KB storm-cell feed and the 1.7 MB TLE file never sit in RAM.
- JPEGs are decoded with the TJpgDec copy in the ESP32 ROM, straight from the socket or an SD file (about 4 KB of work RAM). Radar "transparency" is done by skipping near-black pixels.
- The Grok face uses about 3.4 KB, allocated only while the Grok page (or its keyboard) is on screen and freed when you leave it.
- Static RAM use is about 89 KB out of 320 KB. The app is about 1.44 MB of the 3 MB `huge_app` partition (no OTA).

## 9. Security notes

- **Saved WiFi passwords are stored unencrypted** in NVS flash. Anyone with the board and a USB cable can read them. To protect them, enable ESP32 **flash encryption** and **NVS encryption** (this is a one-way eFuse change; read Espressif's docs first).
- The ntfy topic works like a password: anyone who knows it can read replies.
- Never commit `include/secrets.h`.

## 10. Files

```
platformio.ini            three envs: cyd / cyd_inverted / cyd_st7789
include/config.h          pins, intervals, thresholds
include/secrets.example.h copy to secrets.h (webhook URL, keys, ntfy topic)
include/display.h         LovyanGFX panel setup
include/geodata.h         simplified US state lines and world coastline (tools/gen_geodata.py)
src/main.cpp              page table, gestures, main loop
src/net.cpp               WiFi manager, HTTPS helper, scheduler, all feed parsers, Grok/ntfy
src/jpeg.cpp              streaming JPEG decoder and SD image cache
src/core.cpp              settings, GPS, waypoints/track, SD, cities, geo/time helpers
src/ui.cpp, touch.cpp     themes, status bar, gestures, menus, keyboard, text viewer
src/pages_*.cpp           the pages
src/grokface.*, src/anim.h animated Grok face (renderer and animation engine)
src/serial_cli.cpp        Serial Monitor fallback (wifi, cal, touch, status)
tools/render_previews.py  PNG mock-ups in previews/ (live data for a sample OKC location)
tools/fetch_tiles.py      offline map tiles to SD
tools/make_cert_bundle.sh refresh the Mozilla CA bundle
sd_card_template/         copy to the SD card root
```

## 11. Known limits

- Tested on the Elegoo ESP32-32E CYD. The ST7789 and inverted-colour display variants are build-tested only.
- USGS topo tiles cover the US only. Outside it the Map page shows the grid.
- A full redraw on data refresh can flicker slightly (there's no frame buffer, since the RAM isn't there).
- County lines aren't drawn (too much data for flash at useful detail); state lines are.
- Starship has no TLE before launch, so it appears on the Launch page, not the Sky page.
- Pollen isn't available from free US sources without a key.

## License

[MIT](LICENSE) © 2026 Greycore Industries

## 3D-printed parts

- [hardware/stylus-clip/](hardware/stylus-clip/): low-profile PETG clip for the CYD stylus, superglued to the side of the case (fit confirmed Dec 9, 2026).
