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

// ---------------- Pins: Elegoo CYD / ESP32-2432S028R ------------------
// Display (ILI9341, or ST7789 on some USB-C boards) on HSPI
#define PIN_TFT_SCLK 14
#define PIN_TFT_MOSI 13
#define PIN_TFT_MISO 12
#define PIN_TFT_CS   15
#define PIN_TFT_DC    2
#define PIN_TFT_RST  -1     // tied to EN
#define PIN_TFT_BL   21
// XPT2046 resistive touch: its own pins, driven by software SPI
#define PIN_TOUCH_CLK  25
#define PIN_TOUCH_MOSI 32
#define PIN_TOUCH_MISO 39
#define PIN_TOUCH_CS   33
#define PIN_TOUCH_IRQ  36
// microSD on VSPI
#define PIN_SD_SCK  18
#define PIN_SD_MISO 19
#define PIN_SD_MOSI 23
#define PIN_SD_CS    5
// RGB LED (active LOW)
#define PIN_LED_R  4
#define PIN_LED_G 16
#define PIN_LED_B 17
// Light sensor (LDR) and speaker connector (through the on-board amp)
#define PIN_LDR     34
#define PIN_SPEAKER 26
// GPS (GY-NEO6MV2), matching the original sketch: GPS TX -> IO35 (P3 connector)
// or IO22 (CN1 connector); both are listened to. GPS RX is not needed.
//   VCC -> 3.3V, GND -> GND
#define PIN_GPS_RX  35
#define PIN_GPS_RX2 22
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
#define IV_ALERTS      60
#define IV_SBW        120     // nearby storm-based warnings (IEM)
#define IV_CELLS      180     // storm cells when something is happening / page open
#define IV_CELLS_IDLE 900
#define IV_CURRENT    600
#define IV_FORECAST  1800
#define IV_AIR       3600
#define IV_SPACE      600     // SWPC summary feeds
#define IV_HAMQSL    1800
#define IV_DONKI    10800     // 3 h: DEMO_KEY allows 50 requests a day
#define IV_QUAKES     600
#define IV_TLE      86400     // Celestrak asks for no more than ~once per update; daily is plenty
#define IV_PASSES    1800
#define IV_LAUNCH    3600     // Launch Library 2 free tier = 15 requests/hour
#define IV_NTFY_IDLE   30
#define IV_NTFY_FAST    3
#define IMG_MAX_AGE   600     // re-download cached images after this

// ---------------- Alert behaviour -------------------------------------
#define TOR_TAKEOVER_MI   10.0f   // a tornado warning polygon this close (not covering you) = full-screen takeover
#define TOR_BANNER_MI     40.0f   // ... this close = red banner
#define SVR_BANNER_MI     15.0f
#define CELL_RANGE_MI    150.0f   // storm cells kept for the vector page

// ---------------- Grok Bot ask button ---------------------------------
#define GROK_BOT_ID   "grokbot"
#define GROK_REPLY_WAIT_S 180

// ---------------- Misc --------------------------------------------------
#define MAX_WIFI_SAVED 6
#define MAX_WAYPOINTS 24
#define TRACK_POINTS 600
#define TRACK_MIN_M   8.0f
#define USER_AGENT "CYDWeatherStation/" FW_VERSION " (" UA_CONTACT ")"
