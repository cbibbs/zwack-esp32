// On-board AMOLED display + touch UI. See ui.h.
//
// Hardware: Waveshare ESP32-S3-Touch-AMOLED-1.75C
//   * 1.75" 466x466 round AMOLED, CO5300 controller on QSPI
//   * CST9217 capacitive touch on I2C (0x5A)
// Libraries: GFX Library for Arduino (Arduino_CO5300), SensorLib (TouchDrvCST92xx).
//
// Two pages, switched by swiping left / right anywhere on the screen. Two dots
// at the bottom show which page is up.
//
// Page 1, main (round display, centre 233,233):
//
//                 CONNECTED / ADVERTISING
//                       [###] 87%
//                     ERG target 200 W
//        ( - )            250             ( + )
//                          W
//              85 rpm   3.5 %   32.1 km/h
//               [ ERG ON ]   [ PAUSE ]
//                         o .
//
// Page 2, cadence:
//
//                         CADENCE
//                       [###] 87%
//                      power 200 W
//        ( - )             85             ( + )
//                          rpm
//                 [ 70 ]  [ 80 ]  [ 90 ]
//                         . o
//
// Main: - / + change the manual power by POWER_STEP_W (hold to repeat).
// ERG toggles ERG-follow, PAUSE toggles pause. Cadence: - / + move the cadence
// to the next multiple of CADENCE_STEP_RPM (hold to repeat), presets set it
// directly. All of them send the same commands as the serial console.
//
// Idle power-off countdown (SPEC 6.1), shown instead of either page:
//
//                       POWERING OFF
//                            20
//                          seconds
//                      tap to stay on
//        (orange ring around the edge, draining as time runs out)
//
// Burn-in protection (D-052): while connected the screen dims after a minute
// without a touch, and the whole picture shifts by a few pixels once a minute.
// Parts that never change are drawn dim and pills are rings, never solid
// (D-055); live values stay bright.
//
// Buttons act when the finger lifts (or, for - / +, once held), so a swipe
// that starts on a button does not press it.

#ifdef ZWACK_UI

#include "ui.h"

#include <Arduino_GFX_Library.h>
#include <TouchDrvCSTXXX.hpp>
#include <Wire.h>

// ---------------------------------------------------------------------------
// Pins (override with -D in platformio.ini if your board revision differs)
// ---------------------------------------------------------------------------
#ifndef UI_LCD_CS
#define UI_LCD_CS    12
#endif
#ifndef UI_LCD_SCLK
#define UI_LCD_SCLK  38
#endif
#ifndef UI_LCD_SDIO0
#define UI_LCD_SDIO0 4
#endif
#ifndef UI_LCD_SDIO1
#define UI_LCD_SDIO1 5
#endif
#ifndef UI_LCD_SDIO2
#define UI_LCD_SDIO2 6
#endif
#ifndef UI_LCD_SDIO3
#define UI_LCD_SDIO3 7
#endif
#ifndef UI_LCD_RST
#define UI_LCD_RST   1
#endif
#ifndef UI_IIC_SDA
#define UI_IIC_SDA   15
#endif
#ifndef UI_IIC_SCL
#define UI_IIC_SCL   14
#endif
#ifndef UI_TP_RST
#define UI_TP_RST    2
#endif
#ifndef UI_TP_INT
#define UI_TP_INT    11
#endif
#ifndef UI_TP_ADDR
#define UI_TP_ADDR   0x5A
#endif

static const int16_t LCD_W = 466;
static const int16_t LCD_H = 466;
static const int16_t LCD_COL_OFFSET = 6;  // CO5300 panel window offset (Waveshare examples)

static const uint8_t  BRIGHTNESS      = 180;  // 0-255
// Burn-in protection (SPEC 6.1, D-052).
static const uint8_t  DIM_BRIGHTNESS  = 45;     // ~25 % of full
static const uint32_t DIM_AFTER_MS    = 60000;  // connected, no touch for this long
static const uint32_t SHIFT_PERIOD_MS = 60000;  // picture moves once a minute
static const int      SHIFT_PX        = 3;      // offsets -3, 0, +3 in x and y
static const int      POWER_STEP_W    = 10;
static const int      CADENCE_STEP_RPM = 5;
static const int      CADENCE_MAX_RPM = 250;  // same limit as the console's 'c'
static const int      CADENCE_PRESETS[3] = {70, 80, 90};
static const int16_t  SWIPE_MIN_PX    = 70;   // horizontal travel that counts as a swipe
static const int16_t  TAP_SLOP_PX     = 30;   // movement allowed before hold-repeat is cancelled
static const uint32_t REDRAW_MIN_MS   = 100;  // at most 10 fps
static const uint32_t REDRAW_IDLE_MS  = 1000; // refresh at least this often
static const uint32_t TOUCH_POLL_MS   = 20;
static const uint32_t REPEAT_DELAY_MS = 450;
static const uint32_t REPEAT_RATE_MS  = 120;

// RGB565 colours
static const uint16_t C_BLACK  = 0x0000;
static const uint16_t C_WHITE  = 0xFFFF;
static const uint16_t C_GREY   = 0x7BEF;
static const uint16_t C_DARK   = 0x2124;
static const uint16_t C_GREEN  = 0x07E0;
static const uint16_t C_ORANGE = 0xFD20;
static const uint16_t C_CYAN   = 0x07FF;
static const uint16_t C_RED    = 0xF800;
// Dim shades for parts that never change (burn-in, SPEC 6.1, D-055)
static const uint16_t C_DIMGREY  = 0x4208;
static const uint16_t C_DIMGREEN = 0x0400;
static const uint16_t C_DIMCYAN  = 0x0410;

// ---------------------------------------------------------------------------
// Drivers
// ---------------------------------------------------------------------------
static Arduino_DataBus* bus    = nullptr;
static Arduino_CO5300*  panel  = nullptr;
static Arduino_Canvas*  canvas = nullptr;  // full-frame buffer in PSRAM, flushed in one go
static TouchDrvCST92xx  touch;
static bool             touchOk = false;
static UiCommandFn      sendCommand = nullptr;
static bool             screenOn    = true;
static bool             touchWakes  = false;  // screen is off and a touch turns it on
static uint32_t         touchCount  = 0;      // new presses seen (uiTouchCount)
static uint32_t         attentionAt = 0;      // last touch or notable change (dimming)
static bool             dimmed      = false;
static int              shiftIdx    = 4;      // 0-8; 4 = no offset

// ---------------------------------------------------------------------------
// Hit areas
// ---------------------------------------------------------------------------
struct Button {
  int16_t x, y, w, h;  // bounding box
  bool contains(int16_t px, int16_t py) const {
    return px >= x && px < x + w && py >= y && py < y + h;
  }
};
// Generous boxes around the drawn shapes so taps near the edge still count.
static const Button BTN_MINUS = {10, 163, 130, 140};
static const Button BTN_PLUS  = {326, 163, 130, 140};
static const Button BTN_ERG   = {93, 352, 132, 64};
static const Button BTN_PAUSE = {241, 352, 132, 64};
// Cadence page: - / + reuse BTN_MINUS / BTN_PLUS; three presets underneath.
static const Button BTN_PRESET[3] = {{83, 340, 100, 64}, {183, 340, 100, 64}, {283, 340, 100, 64}};

enum class Page { Main, Cadence };
static Page page = Page::Main;

enum class Hit { None, Minus, Plus, Erg, Pause, CadMinus, CadPlus, Preset0, Preset1, Preset2 };

static Hit hitTest(int16_t x, int16_t y) {
  if (page == Page::Main) {
    if (BTN_MINUS.contains(x, y)) return Hit::Minus;
    if (BTN_PLUS.contains(x, y))  return Hit::Plus;
    if (BTN_ERG.contains(x, y))   return Hit::Erg;
    if (BTN_PAUSE.contains(x, y)) return Hit::Pause;
  } else {
    if (BTN_MINUS.contains(x, y)) return Hit::CadMinus;
    if (BTN_PLUS.contains(x, y))  return Hit::CadPlus;
    for (int i = 0; i < 3; i++)
      if (BTN_PRESET[i].contains(x, y)) return static_cast<Hit>(static_cast<int>(Hit::Preset0) + i);
  }
  return Hit::None;
}

static bool repeats(Hit h) {
  return h == Hit::Minus || h == Hit::Plus || h == Hit::CadMinus || h == Hit::CadPlus;
}

// ---------------------------------------------------------------------------
// Drawing helpers (built-in 6x8 font, scaled)
// ---------------------------------------------------------------------------
static void textCentered(const char* s, int16_t cx, int16_t cy, uint8_t size, uint16_t color) {
  int16_t w = static_cast<int16_t>(strlen(s)) * 6 * size - size;
  int16_t h = 8 * size;
  canvas->setTextSize(size);
  canvas->setTextColor(color);
  canvas->setCursor(cx - w / 2, cy - h / 2);
  canvas->print(s);
}

static void pillButton(const Button& b, const char* label, bool active, uint16_t activeColor) {
  int16_t bx = b.x + 6, by = b.y + 6, bw = b.w - 12, bh = b.h - 12;
  // Never a solid fill: a filled pill's interior stays lit wherever the
  // pixel shift moves it (D-055).
  int rings = active ? 3 : 2;
  uint16_t ring = active ? activeColor : C_DIMGREY;
  for (int k = 0; k < rings; k++)
    canvas->drawRoundRect(bx + k, by + k, bw - 2 * k, bh - 2 * k, bh / 2 - k, ring);
  textCentered(label, bx + bw / 2, by + bh / 2, 3, active ? activeColor : C_GREY);
}

// Battery icon + percentage, centred on (cx, cy), text size 2 like rpm / km/h.
// Fill: green, orange below 30 %, red below 15 %, cyan with a bolt while
// charging. pct < 0 (no battery fitted) shows a grey "USB".
static void batteryGauge(int pct, bool charging, int16_t cx, int16_t cy) {
  char label[16];
  bool have = pct >= 0;
  if (have) snprintf(label, sizeof(label), "%d%%", pct);
  else      strcpy(label, "USB");
  uint16_t outline = C_GREY;  // dim: it sits still for hours (D-055)
  uint16_t fill = C_GREEN;
  if (pct < 30) fill = C_ORANGE;
  if (pct < 15) fill = C_RED;
  if (charging) fill = C_CYAN;

  const int16_t iw = 30, ih = 16, gap = 8;
  int16_t tw = static_cast<int16_t>(strlen(label)) * 12 - 2;
  int16_t x0 = cx - (iw + 3 + gap + tw) / 2;
  int16_t iy = cy - ih / 2;
  canvas->drawRoundRect(x0, iy, iw, ih, 3, outline);
  canvas->drawRoundRect(x0 + 1, iy + 1, iw - 2, ih - 2, 2, outline);
  canvas->fillRect(x0 + iw, iy + 5, 3, 6, outline);  // terminal nub
  if (have) {
    int16_t fw = static_cast<int16_t>(((iw - 6) * constrain(pct, 0, 100) + 50) / 100);
    if (fw > 0) canvas->fillRect(x0 + 3, iy + 3, fw, ih - 6, fill);
    if (charging) {  // lightning bolt
      int16_t mx = x0 + iw / 2;
      canvas->fillTriangle(mx + 3, iy + 1, mx - 4, cy + 1, mx + 2, cy + 1, C_WHITE);
      canvas->fillTriangle(mx - 3, iy + ih - 2, mx + 4, cy - 1, mx - 2, cy - 1, C_WHITE);
    }
  }
  textCentered(label, x0 + iw + 3 + gap + tw / 2, cy, 2, outline);
}

// Page indicator: one dot per page, the current one filled.
static void pageDots() {
  const int16_t cy = 446;
  for (int i = 0; i < 2; i++) {
    int16_t x = 233 - 12 + i * 24;
    if (i == static_cast<int>(page)) {
      canvas->fillCircle(x, cy, 6, C_GREY);
    } else {
      canvas->drawCircle(x, cy, 5, C_DIMGREY);
      canvas->drawCircle(x, cy, 4, C_DIMGREY);
    }
  }
}

static void roundButton(int16_t cx, int16_t cy, const char* label, bool pressed) {
  if (pressed) canvas->fillCircle(cx, cy, 46, C_DARK);
  canvas->drawCircle(cx, cy, 46, C_DIMGREY);
  canvas->drawCircle(cx, cy, 45, C_DIMGREY);
  textCentered(label, cx, cy, 6, C_GREY);
}

// ---------------------------------------------------------------------------
// Render
// ---------------------------------------------------------------------------
static Hit held = Hit::None;

static void renderMain(const UiState& s) {
  char buf[32];

  // Connection status
  textCentered(s.connected ? "CONNECTED" : "ADVERTISING", 233, 62, 3,
               s.connected ? C_DIMGREEN : C_GREY);

  // Battery, just under the connection status
  batteryGauge(s.batteryPct, s.charging, 233, 94);

  // ERG line (only when the app has sent a target)
  bool ergDriving = s.ergFollow && s.hasTargetPower && !s.paused;
  if (s.hasTargetPower) {
    snprintf(buf, sizeof(buf), "ERG target %d W", s.targetPowerW);
    textCentered(buf, 233, 124, 3, s.ergFollow ? C_ORANGE : C_GREY);
  }

  // Big power number: orange when it's following ERG, red-ish when paused
  snprintf(buf, sizeof(buf), "%d", s.powerW);
  uint8_t big = s.powerW >= 1000 ? 8 : 10;
  uint16_t powerColor = s.paused ? C_RED : (ergDriving ? C_ORANGE : C_WHITE);
  textCentered(buf, 233, 220, big, powerColor);
  if (ergDriving && s.manualPowerW != s.powerW) {
    snprintf(buf, sizeof(buf), "W  (manual %d)", s.manualPowerW);
    textCentered(buf, 233, 282, 2, C_GREY);
  } else {
    textCentered(s.paused ? "W  PAUSED" : "W", 233, 282, 3, C_GREY);
  }

  // - / + buttons
  roundButton(70, 233, "-", held == Hit::Minus);
  roundButton(396, 233, "+", held == Hit::Plus);

  // Cadence / grade / speed row
  snprintf(buf, sizeof(buf), "%d rpm", static_cast<int>(s.cadenceRpm + 0.5f));
  textCentered(buf, 118, 326, 2, C_CYAN);
  snprintf(buf, sizeof(buf), "%.1f%%", s.gradePct);
  textCentered(buf, 233, 326, 2, C_CYAN);
  snprintf(buf, sizeof(buf), "%.1f km/h", s.speedKph);
  textCentered(buf, 348, 326, 2, C_CYAN);

  // Toggles
  pillButton(BTN_ERG, "ERG", s.ergFollow, C_ORANGE);
  pillButton(BTN_PAUSE, s.paused ? "GO" : "PAUSE", s.paused, C_RED);
}

static void renderCadence(const UiState& s) {
  char buf[32];
  textCentered("CADENCE", 233, 62, 3, C_DIMCYAN);
  batteryGauge(s.batteryPct, s.charging, 233, 94);
  snprintf(buf, sizeof(buf), "power %d W", s.powerW);
  textCentered(buf, 233, 124, 3, C_GREY);

  // The set cadence, even while paused (Zwift then gets 0, the label says so).
  int rpm = static_cast<int>(s.cadenceSetRpm + 0.5f);
  snprintf(buf, sizeof(buf), "%d", rpm);
  textCentered(buf, 233, 220, 10, s.paused ? C_RED : C_CYAN);
  textCentered(s.paused ? "rpm  PAUSED" : "rpm", 233, 282, 3, C_GREY);

  roundButton(70, 233, "-", held == Hit::CadMinus);
  roundButton(396, 233, "+", held == Hit::CadPlus);

  for (int i = 0; i < 3; i++) {
    snprintf(buf, sizeof(buf), "%d", CADENCE_PRESETS[i]);
    pillButton(BTN_PRESET[i], buf, rpm == CADENCE_PRESETS[i], C_CYAN);
  }
}

// Arc of the edge ring from a0 to a1 degrees (0 = 3 o'clock, clockwise),
// with 0 <= a0 < a1 <= 720; split at 360 so fillArc never has to wrap.
static void ringArc(float a0, float a1, uint16_t color) {
  const int16_t r1 = 226, r2 = 212;
  if (a1 <= 360.0f) {
    canvas->fillArc(233, 233, r1, r2, a0, min(a1, 359.9f), color);
  } else {
    canvas->fillArc(233, 233, r1, r2, a0, 359.9f, color);
    canvas->fillArc(233, 233, r1, r2, 0.0f, a1 - 360.0f, color);
  }
}

static void renderCountdown(const UiState& s) {
  char buf[8];
  float frac = s.powerOffWarnSec > 0
                   ? constrain(static_cast<float>(s.powerOffInSec) / s.powerOffWarnSec, 0.0f, 1.0f)
                   : 0.0f;
  canvas->fillArc(233, 233, 226, 212, 0.0f, 360.0f, C_DARK);  // track for the drained part
  if (frac > 0.0f) ringArc(270.0f, 270.0f + 360.0f * frac, C_ORANGE);  // from 12 o'clock
  textCentered("POWERING OFF", 233, 120, 3, C_ORANGE);
  snprintf(buf, sizeof(buf), "%d", s.powerOffInSec);
  textCentered(buf, 233, 225, 12, C_WHITE);
  textCentered("seconds", 233, 300, 3, C_GREY);
  textCentered("tap to stay on", 233, 360, 3, C_WHITE);
}

// Pixel shift (D-052): move the finished frame by (dx, dy) in the canvas
// buffer before it is flushed; pixels pushed off the edge are dropped and the
// uncovered strip is black.
static void copyRow(uint16_t* dst, const uint16_t* src, int dx) {
  if (dx >= 0) {
    memmove(dst + dx, src, (LCD_W - dx) * sizeof(uint16_t));
    memset(dst, 0, dx * sizeof(uint16_t));
  } else {
    memmove(dst, src - dx, (LCD_W + dx) * sizeof(uint16_t));
    memset(dst + LCD_W + dx, 0, -dx * sizeof(uint16_t));
  }
}

static void shiftFrame(int dx, int dy) {
  uint16_t* fb = canvas->getFramebuffer();
  if (!fb || (dx == 0 && dy == 0)) return;
  // Walk rows so each source row is read before it is overwritten.
  for (int i = 0; i < LCD_H; i++) {
    int y  = dy > 0 ? LCD_H - 1 - i : i;
    int sy = y - dy;
    uint16_t* row = fb + y * LCD_W;
    if (sy < 0 || sy >= LCD_H) memset(row, 0, LCD_W * sizeof(uint16_t));
    else                       copyRow(row, fb + sy * LCD_W, dx);
  }
}

static void render(const UiState& s) {
  canvas->fillScreen(C_BLACK);
  if (s.powerOffInSec >= 0) {
    renderCountdown(s);
  } else {
    if (page == Page::Main) renderMain(s);
    else                    renderCadence(s);
    pageDots();
  }
  shiftFrame((shiftIdx % 3 - 1) * SHIFT_PX, (shiftIdx / 3 - 1) * SHIFT_PX);
  canvas->flush();
}

// ---------------------------------------------------------------------------
// Touch
// ---------------------------------------------------------------------------
static UiState  lastState;
static bool     haveLast = false;
static uint32_t lastTouchPoll = 0;
static uint32_t pressStart = 0, lastRepeat = 0;
static bool     forceRedraw = true;
// Current touch: where it started, where it is, and what it has done so far.
static bool     touching = false;
static int16_t  startX = 0, startY = 0, lastX = 0, lastY = 0;
static bool     swiped = false;    // this touch already turned the page
static bool     repeated = false;  // this touch already fired by being held

static void act(Hit h, const UiState& s) {
  if (!sendCommand) return;
  char cmd[16];
  switch (h) {
    case Hit::Minus:
    case Hit::Plus: {
      int w = s.manualPowerW + (h == Hit::Plus ? POWER_STEP_W : -POWER_STEP_W);
      w = constrain(w, 0, 2000);
      snprintf(cmd, sizeof(cmd), "p %d", w);
      sendCommand(String(cmd));
      break;
    }
    case Hit::CadMinus:
    case Hit::CadPlus: {
      // Snap to the next multiple of the step: 83 -> 85 (+) or 80 (-).
      // Uses the unrounded value, so 79.5 goes to 80 (+) and 80.25 to 80 (-).
      float steps = s.cadenceSetRpm / CADENCE_STEP_RPM;
      int r = (h == Hit::CadPlus ? static_cast<int>(floorf(steps)) + 1
                                 : static_cast<int>(ceilf(steps)) - 1) * CADENCE_STEP_RPM;
      r = constrain(r, 0, CADENCE_MAX_RPM);
      snprintf(cmd, sizeof(cmd), "c %d", r);
      sendCommand(String(cmd));
      break;
    }
    case Hit::Preset0:
    case Hit::Preset1:
    case Hit::Preset2:
      snprintf(cmd, sizeof(cmd), "c %d",
               CADENCE_PRESETS[static_cast<int>(h) - static_cast<int>(Hit::Preset0)]);
      sendCommand(String(cmd));
      break;
    case Hit::Erg:   sendCommand(String("e")); break;
    case Hit::Pause: sendCommand(String("x")); break;
    default: break;
  }
  forceRedraw = true;
}

static void pollTouch(const UiState& s) {
  if (!touchOk) return;
  uint32_t now = millis();
  if (now - lastTouchPoll < TOUCH_POLL_MS) return;
  lastTouchPoll = now;

  int16_t x = 0, y = 0;
  bool down = touch.getPoint(&x, &y, 1) > 0;

  if (!down) {
    if (!touching) return;
    // Finger lifted: a tap fires here, unless the touch was a swipe, already
    // fired by being held, or slid off the button it started on.
    if (held != Hit::None && !swiped && !repeated && hitTest(lastX, lastY) == held) act(held, s);
    if (held != Hit::None) forceRedraw = true;
    held = Hit::None;
    touching = false;
    return;
  }

  if (!touching) {  // new press
    touching = true;
    touchCount++;
    attentionAt = now;
    startX = lastX = x;
    startY = lastY = y;
    swiped = repeated = false;
    if (s.powerOffInSec >= 0) {
      // Countdown on screen: this touch cancels it (power.cpp sees the
      // count change) and must not press the button that reappears under it.
      swiped = true;
      held = Hit::None;
      return;
    }
    held = hitTest(x, y);
    pressStart = lastRepeat = now;
    if (held != Hit::None) forceRedraw = true;  // show the pressed state
    return;
  }
  lastX = x;
  lastY = y;
  if (swiped) return;

  int16_t dx = x - startX, dy = y - startY;
  // Mostly-sideways travel turns the page: swipe left = next, right = back.
  if (!repeated && abs(dx) >= SWIPE_MIN_PX && abs(dx) > 2 * abs(dy)) {
    Page next = dx < 0 ? Page::Cadence : Page::Main;
    swiped = true;
    held = Hit::None;
    if (next != page) {
      page = next;
      Serial.println(page == Page::Main ? "[UI] Page: main" : "[UI] Page: cadence");
    }
    forceRedraw = true;
    return;
  }
  // Moved too far for a hold: drop the button (it may still become a swipe).
  if (held != Hit::None && !repeated && (abs(dx) > TAP_SLOP_PX || abs(dy) > TAP_SLOP_PX)) {
    held = Hit::None;
    forceRedraw = true;
    return;
  }
  // Held still on - / +: first step after REPEAT_DELAY_MS, then every REPEAT_RATE_MS.
  if (repeats(held) && now - pressStart >= REPEAT_DELAY_MS &&
      (!repeated || now - lastRepeat >= REPEAT_RATE_MS)) {
    repeated = true;
    lastRepeat = now;
    act(held, s);
  }
}

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------
bool uiBegin(UiCommandFn onCommand) {
  sendCommand = onCommand;

  bus    = new Arduino_ESP32QSPI(UI_LCD_CS, UI_LCD_SCLK, UI_LCD_SDIO0, UI_LCD_SDIO1,
                                 UI_LCD_SDIO2, UI_LCD_SDIO3);
  panel  = new Arduino_CO5300(bus, UI_LCD_RST, 0 /* rotation */, LCD_W, LCD_H,
                              LCD_COL_OFFSET, 0, 0, 0);
  canvas = new Arduino_Canvas(LCD_W, LCD_H, panel);
  if (!canvas->begin()) {
    Serial.println("[UI] Display init failed; running without the screen");
    canvas = nullptr;
    return false;
  }
  panel->setBrightness(BRIGHTNESS);
  canvas->fillScreen(C_BLACK);
  textCentered("ZwackESP32", 233, 233, 4, C_WHITE);
  canvas->flush();
  Serial.println("[UI] Display ready (CO5300 466x466)");

  touch.setPins(UI_TP_RST, UI_TP_INT);
  touchOk = touch.begin(Wire, UI_TP_ADDR, UI_IIC_SDA, UI_IIC_SCL);
  if (touchOk) {
    touch.setMaxCoordinates(LCD_W, LCD_H);
    touch.setMirrorXY(true, true);  // panel is mounted rotated 180 deg vs. touch (Waveshare examples)
    Serial.println("[UI] Touch ready (CST9217)");
  } else {
    Serial.println("[UI] Touch init failed; display only");
  }
  return true;
}

static bool sameState(const UiState& a, const UiState& b) {
  return a.connected == b.connected && a.paused == b.paused && a.powerW == b.powerW &&
         a.manualPowerW == b.manualPowerW && a.ergFollow == b.ergFollow &&
         a.hasTargetPower == b.hasTargetPower && a.targetPowerW == b.targetPowerW &&
         static_cast<int>(a.cadenceRpm) == static_cast<int>(b.cadenceRpm) &&
         static_cast<int>(a.cadenceSetRpm) == static_cast<int>(b.cadenceSetRpm) &&
         static_cast<int>(a.speedKph * 10) == static_cast<int>(b.speedKph * 10) &&
         static_cast<int>(a.gradePct * 10) == static_cast<int>(b.gradePct * 10) &&
         a.batteryPct == b.batteryPct && a.charging == b.charging &&
         a.powerOffInSec == b.powerOffInSec;
}

// Screen off after idling: a touch turns it back on. The touch is treated as
// already used (like a finished swipe), so lifting the finger presses nothing.
static void pollWakeTouch() {
  if (!touchOk || !touchWakes) return;
  uint32_t now = millis();
  if (now - lastTouchPoll < TOUCH_POLL_MS) return;
  lastTouchPoll = now;
  int16_t x = 0, y = 0;
  if (touch.getPoint(&x, &y, 1) <= 0) return;
  touchCount++;
  uiSetScreenOn(true);  // also restarts the dimming timer
  Serial.println("[UI] Woken by touch");
  touching = true;
  swiped = true;
  held = Hit::None;
  startX = lastX = x;
  startY = lastY = y;
}

void uiLoop(const UiState& s) {
  if (!canvas) return;
  if (!screenOn) {
    pollWakeTouch();
    if (!screenOn) return;
  }
  pollTouch(s);

  static uint32_t lastDraw = 0;
  uint32_t now = millis();

  // Dim when untouched while connected (D-052). An ERG target change, a
  // connect, a pause or a resume counts as attention, like a touch.
  if (haveLast && (s.connected != lastState.connected || s.paused != lastState.paused ||
                   s.hasTargetPower != lastState.hasTargetPower ||
                   s.targetPowerW != lastState.targetPowerW))
    attentionAt = now;
  bool wantDim = s.connected && s.powerOffInSec < 0 && now - attentionAt >= DIM_AFTER_MS;
  if (wantDim != dimmed) {
    dimmed = wantDim;
    panel->setBrightness(dimmed ? DIM_BRIGHTNESS : BRIGHTNESS);
    Serial.println(dimmed ? "[UI] Dimmed" : "[UI] Full brightness");
  }

  // Pixel shift: next of nine positions once a minute.
  int idx = static_cast<int>((now / SHIFT_PERIOD_MS) % 9);
  if (idx != shiftIdx) {
    shiftIdx = idx;
    forceRedraw = true;
  }
  if (now - lastDraw < REDRAW_MIN_MS) return;
  bool changed = !haveLast || !sameState(s, lastState);
  if (!changed && !forceRedraw && now - lastDraw < REDRAW_IDLE_MS) return;

  render(s);
  lastState = s;
  haveLast = true;
  forceRedraw = false;
  lastDraw = now;
}

void uiShowMessage(const char* msg) {
  if (!canvas) return;
  if (!screenOn) uiSetScreenOn(true);
  canvas->fillScreen(C_BLACK);
  textCentered(msg, LCD_W / 2, LCD_H / 2, 4, C_WHITE);
  canvas->flush();
}

void uiSetScreenOn(bool on, bool wakeOnTouch) {
  if (!canvas || on == screenOn) return;
  screenOn = on;
  touchWakes = !on && wakeOnTouch;
  if (on) {
    panel->displayOn();
    panel->setBrightness(BRIGHTNESS);
    dimmed = false;
    attentionAt = millis();
    held = Hit::None;      // drop any touch that was in progress
    touching = false;
    forceRedraw = true;    // repaint on the next uiLoop()
  } else {
    panel->setBrightness(0);
    panel->displayOff();
  }
  Serial.println(on ? "[UI] Screen on" : "[UI] Screen off");
}

bool uiIsScreenOn() { return canvas ? screenOn : false; }

uint32_t uiTouchCount() { return touchCount; }

#endif  // ZWACK_UI
