// =====================================================================
//  config.h - pins, timing, endpoints. Safe to commit (no secrets here).
// =====================================================================
#pragma once
#include <stdint.h>

#if __has_include("secrets.h")
  #include "secrets.h"
#else
  #warning "secrets.h not found - using secrets.example.h placeholders. Copy it and fill in your keys."
  #include "secrets.example.h"
#endif

#define FW_VERSION "1.0.0"
#define DEVICE_NAME "cyd"

// Display variant. Uncomment one if colours look wrong (Arduino IDE has no -D flags).
// PlatformIO users can keep using `pio run -e cyd_inverted` / `-e cyd_st7789`, which
// set the same names via build flags, or uncomment a line here instead.
// #define CYD_PANEL_ST7789        // USB-C "CYD2USB" boards that ship an ST7789 panel
// #define CYD_INVERT 1            // ILI9341 colours come out inverted (white looks black)

#ifndef CORE_DEBUG_LEVEL
#define CORE_DEBUG_LEVEL 1
#endif

// ---------------- Pins -------------------------------------------------
// Board family. 1 = Elegoo E32R28T / "ESP32-32E 2.8in" (LCDwiki pin table, the
// Elegoo CYD with the ESP32-WROOM-32E), 0 = classic ESP32-2432S028R.
// The two differ only in: red LED (IO22 vs IO4), speaker amp enable (IO4 on
// Elegoo, active LOW), and what IO34 is wired to (battery divider vs LDR).
// Display, touch, SD and backlight pins are identical on both.
// Sources: https://www.lcdwiki.com/2.8inch_ESP32-32E_Display
//          http://wiki.elegoo.com/oshw-parts-%26-accessories/esp32-dispaly-rgbtouch
//          https://github.com/witnessmenow/ESP32-Cheap-Yellow-Display/blob/main/PINS.md
#ifndef CYD_BOARD_ELEGOO
#define CYD_BOARD_ELEGOO 1
#endif

// Display (ILI9341, or ST7789 on some USB-C boards) on HSPI
#define PIN_TFT_SCLK 14
#define PIN_TFT_MOSI 13
#define PIN_TFT_MISO 12
#define PIN_TFT_CS   15
#define PIN_TFT_DC    2
#define PIN_TFT_RST  -1     // tied to EN
#define PIN_TFT_BL   21
// XPT2046 resistive touch: its OWN pins (not the display bus), bit-banged so the
// SD card can keep VSPI. Override any of these before this header if your board differs.
#ifndef PIN_TOUCH_CLK
#define PIN_TOUCH_CLK  25   // T_CLK / TP_SCK
#endif
#ifndef PIN_TOUCH_MOSI
#define PIN_TOUCH_MOSI 32   // T_DIN / TP_DIN
#endif
#ifndef PIN_TOUCH_MISO
#define PIN_TOUCH_MISO 39   // T_DO / TP_DOUT (input-only pin)
#endif
#ifndef PIN_TOUCH_CS
#define PIN_TOUCH_CS   33
#endif
#ifndef PIN_TOUCH_IRQ
#define PIN_TOUCH_IRQ  36   // low while pressed
#endif
#define PIN_BOOT 0          // BOOT button: hold at power-up to run touch calibration
// microSD on VSPI
#define PIN_SD_SCK  18
#define PIN_SD_MISO 19
#define PIN_SD_MOSI 23
#define PIN_SD_CS    5
// RGB LED (active LOW)
#if CYD_BOARD_ELEGOO
  #define PIN_LED_R 22
  #define PIN_AMP_EN 4      // speaker amp enable, LOW = on
  #define PIN_GPS_RX2 -1    // IO22 is the red LED here, so no second GPS UART
#else
  #define PIN_LED_R 4
  #define PIN_AMP_EN -1
  #define PIN_GPS_RX2 22
#endif
#define PIN_LED_G 16
#define PIN_LED_B 17
// Light sensor (LDR) on the classic board; battery-voltage divider on the Elegoo board
#define PIN_LDR     34
#define PIN_SPEAKER 26
// GPS (GY-NEO6MV2): GPS TX -> IO35 (expansion connector). On the classic CYD IO22
// (CN1) is listened to as well. GPS RX is not needed.
//   VCC -> 3.3V, GND -> GND
#define PIN_GPS_RX  35
#define GPS_BAUD 9600

#ifndef CYD_INVERT
#define CYD_INVERT 0
#endif
#define TFT_SPI_HZ 40000000

// ---------------- Screen layout ---------------------------------------
#define SCR_W 320
#define SCR_H 240
#define BAR_H 16          // top status bar
#define EDGE_W 22         // tap this close to the left/right edge = previous/next page

// ---------------- Local time ------------------------------------------
#define TZ_POSIX "CST6CDT,M3.2.0,M11.1.0"   // US Central with DST

// ---------------- Refresh intervals (seconds) -------------------------
// Each source is polled on its own update cycle (checked Dec 2026), not on one fast timer:
//   alerts/active (NWS)   event driven, CDN max-age 5 s    -> 2 min quiet, 1 min when a watch/warning is near
//   storm warnings (NWS)  same feed, state filtered         -> 3 min quiet, 90 s when a watch/warning is near
//   NEXRAD cell attrs     one radar volume scan = 4-10 min  -> 5 min (radar/vector page or storms), else 15 min
//   NWS forecast          issued every few hours, CDN 1 h   -> hourly, never before the Expires/max-age it sends
//   Open-Meteo current    15-minute analysis (current.interval = 900) -> 75 s after each new slot (:01 :16 :31 :46)
//   Open-Meteo air        hourly values (interval = 3600)   -> 2 min after the hour
//   SWPC scales/wind/xray 1-min products, Kp 3-hourly       -> 15 min (display summary)
//   hamqsl solar XML      re-issued about hourly            -> hourly
//   NASA DONKI            DEMO_KEY 50/day                   -> 3 h
//   USGS quakes           real-time (minutes)               -> 15 min, 5 min while the Quakes page is open
//   Celestrak Starlink    GP sets refresh a few times a day; Celestrak asks for no more than ~2-hourly -> daily (SD cache)
//   Launch Library 2      free tier 15 requests/hour        -> hourly, 15 min within 3 h of a launch
#define IV_ALERTS        120
#define IV_ALERTS_ACTIVE  60
#define IV_SBW           180
#define IV_SBW_ACTIVE     90
#define IV_CELLS         300
#define IV_CELLS_IDLE    900
#define IV_CURRENT       900     // fallback when Open-Meteo gives no current.time
#define IV_FORECAST     3600
#define IV_AIR          3600
#define IV_SPACE         900
#define IV_HAMQSL       3600
#define IV_DONKI       10800     // 3 h: DEMO_KEY allows 50 requests a day
#define IV_QUAKES        900
#define IV_QUAKES_PAGE   300
#define IV_TLE         86400
#define IV_PASSES       1800     // computed on the device, no network
#define IV_LAUNCH       3600
#define IV_LAUNCH_SOON   900
#define IV_NTFY_WAIT       2     // gap between ~50 s ntfy reply-wait windows while a question is outstanding
#define IMG_MAX_AGE   600     // re-download cached images after this

// ---------------- Alert behaviour -------------------------------------
#define TOR_TAKEOVER_MI   10.0f   // a tornado warning polygon this close (not covering you) = full-screen takeover
#define TOR_BANNER_MI     40.0f   // ... this close = red banner
#define SVR_BANNER_MI     15.0f
#define CELL_RANGE_MI    150.0f   // storm cells kept for the vector page

// ---------------- Grok Bot ask button ---------------------------------
#define GROK_BOT_ID   "grokbot"
#ifndef GROK_WEBHOOK
#define GROK_WEBHOOK  "PASTE_GROK_BOT_WEBHOOK_URL_HERE"   // real URL goes in secrets.h
#endif
#define GROK_REPLY_WAIT_S 240

// ---------------- Misc --------------------------------------------------
#define MAX_WIFI_SAVED 6
#define MAX_WAYPOINTS 24
#define TRACK_POINTS 600
#define TRACK_MIN_M   8.0f
#define USER_AGENT "CYDWeatherStation/" FW_VERSION " (" UA_CONTACT ")"
