// Lightweight UI kit: themes, text, status bar, touch gestures and modal widgets.
#pragma once
#include "app.h"

struct Theme {
  uint16_t bg, fg, dim, line, panel, warn, caution, info, low, good;
  const lgfx::IFont *title, *body, *small, *big, *huge;
  bool hugeDigitsOnly;
};
extern Theme TH;
void themeApply();
uint16_t levelColor(uint8_t level);   // alert/importance level -> colour

// ---- text
const char* up(const char* s);        // upper-cased copy (ring of static buffers)
void txt(const char* s, int x, int y, uint16_t col, const lgfx::IFont* f, textdatum_t d = textdatum_t::top_left);
void txtf(int x, int y, uint16_t col, const lgfx::IFont* f, textdatum_t d, const char* fmt, ...);
int  wrapText(const char* s, int x, int y, int w, int maxY, const lgfx::IFont* f, uint16_t col, int skipLines, int* totalLines = nullptr);
void degreeMark(int x, int y, int r, uint16_t col);
void clearContent();
void hline(int y, uint16_t col = 0xFFFF);
void label(int x, int y, const char* k, const char* v, uint16_t vc = 0);   // small key over value

// ---- status bar
void statusBar(const char* pageName, int idx, int count, bool force);

// ---- touch
enum EvType : uint8_t { EV_NONE, EV_TAP, EV_LONG, EV_SWIPE_L, EV_SWIPE_R, EV_SWIPE_U, EV_SWIPE_D };
struct TouchEv { EvType type; int16_t x, y; };
void touchBegin();                       // pins + boot self-test (prints [touch] lines)
bool touchRaw(int& rx, int& ry, int& z); // validated raw sample (false = no touch / rejected)
bool touchRead(int& x, int& y);
TouchEv touchPoll();
void touchReset();                       // forget a half-seen press (after a modal read the panel itself)
extern int16_t g_barNextX;               // status bar: x of the NEXT-page arrow box (PREV box is at x 0..23)
bool touchCalibrate(uint32_t cornerTimeoutMs = 15000);   // 4-corner; true = saved
void touchSelfTest(bool verbose);        // idle samples + decoder search (no touch needed)
bool touchOk();                          // self-test saw plausible XPT2046 data
bool bootButton();                       // BOOT (IO0) held
void touchLiveDump(uint32_t ms);         // Serial: raw/mapped samples for a few seconds

// ---- Serial Monitor fallback (115200, line ending = Newline): help / wifi / cal / touch
void serialCliPoll();
extern volatile bool g_serialWifiDone;   // set when a Wi-Fi join finished over Serial

// ---- widgets
struct Btn { int16_t x, y, w, h; };
inline bool hit(const Btn& b, int x, int y) { return x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h; }
void drawBtn(const Btn& b, const char* label, bool active = false, uint16_t col = 0);
void chip(int x, int y, const char* s, uint16_t col, bool filled = false, textdatum_t d = textdatum_t::top_left);

// Blocking modals. They keep GPS and LEDs serviced while open.
int  menuRun(const char* title, const char* const* items, int n, int sel = -1);
bool keyboardRun(const char* title, char* buf, size_t cap, bool password);
void textViewer(const char* title, const char* body, uint16_t col = 0);
void toast(const char* msg, uint16_t col = 0);
bool toastExpired();       // true once when a toast should be wiped (page full redraw)
void uiIdle();             // called from blocking loops
extern void (*g_uiIdleHook)();      // optional: called from every blocking UI loop (e.g. animate the Grok face in the keyboard)
extern void (*g_uiRedrawHook)();    // optional: called after a modal repaints its screen
extern void (*g_uiKeyHook)();       // optional: keyboard added/removed a character
