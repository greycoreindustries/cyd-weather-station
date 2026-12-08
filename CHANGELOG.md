# Changelog

## v1.0.0 - 2026-12-07

First stable release, tested and confirmed working on the Elegoo ESP32-32E CYD. It collects the development updates 7 to 9 (internal firmware strings 1.0.7 to 1.0.9) on top of the initial public release. The firmware version string is `1.0.0`.

### Added
- **USGS topo map tiles** on the Map page from the USGS National Map `USGSTopo` service. Tiles are fetched on demand over one TLS session and cached on the SD card as `/tiles/{z}/{x}/{y}.jpg`. Above zoom 16 the z16 tile is pixel-doubled. Coverage is the US only.
- **GPS waypoint buttons:** RESET HOME, ADD WAYPT and CLEAR WPTS (tap twice to confirm) along the bottom of the GPS page. Home and waypoints are also drawn on the Radar and Storm Vector overlays.
- **Temperature colours and weather icons** on the Now page: blue under 40 °F, blue-green 40-60, green 60-80, yellow 80-90, orange 90-100, red above 100. Icons for thunderstorm, freezing rain/ice, snow and rain.
- **Header arrows and picker scroll bar:** `[<]` / `[>]` boxes in the status bar step through pages, and the page picker has a 44 px scroll bar on the right. A tap must be short (under 0.6 s) and move less than 16 px; anything else is a drag.
- **Animated Grok face:** a 72 px face at the top right of the Grok page (listening, thinking dots, happy reply, confused timeout, sad error; tap to poke it) and a 40 px face in the Grok keyboard that watches the text and hops with each key. It uses about 3.4 KB and only while those screens are open. Animation style credit: Benji Taylor (in the source headers).
- **Serial Monitor fallback** (`help`, `wifi`, `cal`, `touch`, `status`) so a dead or miscalibrated touch screen never leaves you stuck. Hold the BOOT button at power-up to run touch calibration.
- **Elegoo ESP32-32E pin set** (`CYD_BOARD_ELEGOO`, on by default): red LED on IO22, speaker amp enable on IO4.

### Changed
- **Per-source refresh:** each feed is polled on its own schedule (for example alerts every 2 min, 1 min when a watch or warning is near; forecast hourly). See `include/config.h`.
- **Stability:** the network task runs on core 1 at priority 1 so it can't starve the core 0 idle watchdog. Network reads are bounded by a byte cap, a deadline and an idle timeout, and yield while waiting. A stall monitor reports a stuck job and restarts cleanly after 120 s.
- **Grok replies over ntfy:** one streaming ntfy subscription instead of polling every 3 s, a 90 KB memory gate for ntfy's certificate chain, a 4-minute give-up, and replies cleaned to plain ASCII.
- **Launch Library 2:** one request usually covers both the Starship and SpaceX cards. A 429 backs off for an hour, and failures show "LL2 RATE LIMIT" or "LL2 ERROR n" instead of "none".

### Security
- The Grok Bot webhook URL moved from `config.h` to `secrets.h` (template: `secrets.example.h`), so no personal endpoint is in the repository.

## Initial public release - 2026-12-06

- Weather, alerts, radar, storm vectors, map, GPS, space weather, CME, Sun, quakes, sky, launch and Grok pages for the Elegoo CYD with a GY-NEO6MV2 GPS.
