// On-board AMOLED display + touch UI. See ui.h.
//
// Hardware: Waveshare ESP32-S3-Touch-AMOLED-1.75C
//   * 1.75" 466x466 round AMOLED, CO5300 controller on QSPI
//   * CST9217 capacitive touch on I2C (0x5A)
// Libraries: GFX Library for Arduino (Arduino_CO5300), SensorLib (TouchDrvCST92xx).
//
// Screen layout (round display, centre 233,233):
//
//                 CONNECTED / ADVERTISING
//                       [###] 87%
//                     ERG target 200 W
//        ( - )            250             ( + )
//                          W
//              85 rpm   3.5 %   32.1 km/h
//               [ ERG ON ]   [ PAUSE ]
//
// Taps on - / + change the manual power by POWER_STEP_W (hold to repeat).
// ERG toggles ERG-follow, PAUSE toggles pause; both send the same commands as
// the serial console.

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
static const int      POWER_STEP_W    = 10;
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

enum class Hit { None, Minus, Plus, Erg, Pause };

static Hit hitTest(int16_t x, int16_t y) {
  if (BTN_MINUS.contains(x, y)) return Hit::Minus;
  if (BTN_PLUS.contains(x, y))  return Hit::Plus;
  if (BTN_ERG.contains(x, y))   return Hit::Erg;
  if (BTN_PAUSE.contains(x, y)) return Hit::Pause;
  return Hit::None;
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
  if (active) {
    canvas->fillRoundRect(bx, by, bw, bh, bh / 2, activeColor);
    textCentered(label, bx + bw / 2, by + bh / 2, 3, C_BLACK);
  } else {
    canvas->drawRoundRect(bx, by, bw, bh, bh / 2, C_GREY);
    canvas->drawRoundRect(bx + 1, by + 1, bw - 2, bh - 2, bh / 2 - 1, C_GREY);
    textCentered(label, bx + bw / 2, by + bh / 2, 3, C_WHITE);
  }
}

// Battery icon + percentage, centred on (cx, cy), text size 2 like rpm / km/h.
// Fill: green, orange below 30 %, red below 15 %, cyan with a bolt while
// charging. pct < 0 (no battery fitted) shows a grey "USB".
static void batteryGauge(int pct, bool charging, int16_t cx, int16_t cy) {
  char label[16];
  bool have = pct >= 0;
  if (have) snprintf(label, sizeof(label), "%d%%", pct);
  else      strcpy(label, "USB");
  uint16_t outline = have ? C_WHITE : C_GREY;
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

static void roundButton(int16_t cx, int16_t cy, const char* label, bool pressed) {
  if (pressed) canvas->fillCircle(cx, cy, 46, C_DARK);
  canvas->drawCircle(cx, cy, 46, C_GREY);
  canvas->drawCircle(cx, cy, 45, C_GREY);
  textCentered(label, cx, cy, 6, C_WHITE);
}

// ---------------------------------------------------------------------------
// Render
// ---------------------------------------------------------------------------
static Hit held = Hit::None;

static void render(const UiState& s) {
  char buf[32];
  canvas->fillScreen(C_BLACK);

  // Connection status
  textCentered(s.connected ? "CONNECTED" : "ADVERTISING", 233, 62, 3,
               s.connected ? C_GREEN : C_GREY);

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
    if (held != Hit::None) forceRedraw = true;
    held = Hit::None;
    return;
  }
  if (held == Hit::None) {  // new press
    held = hitTest(x, y);
    pressStart = lastRepeat = now;
    if (held != Hit::None) act(held, s);
    return;
  }
  // still held: auto-repeat only for -/+
  if ((held == Hit::Minus || held == Hit::Plus) &&
      now - pressStart >= REPEAT_DELAY_MS && now - lastRepeat >= REPEAT_RATE_MS) {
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
         static_cast<int>(a.speedKph * 10) == static_cast<int>(b.speedKph * 10) &&
         static_cast<int>(a.gradePct * 10) == static_cast<int>(b.gradePct * 10) &&
         a.batteryPct == b.batteryPct && a.charging == b.charging;
}

void uiLoop(const UiState& s) {
  if (!canvas || !screenOn) return;
  pollTouch(s);

  static uint32_t lastDraw = 0;
  uint32_t now = millis();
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

void uiSetScreenOn(bool on) {
  if (!canvas || on == screenOn) return;
  screenOn = on;
  if (on) {
    panel->displayOn();
    panel->setBrightness(BRIGHTNESS);
    held = Hit::None;      // drop any touch that was in progress
    forceRedraw = true;    // repaint on the next uiLoop()
  } else {
    panel->setBrightness(0);
    panel->displayOff();
  }
  Serial.println(on ? "[UI] Screen on" : "[UI] Screen off");
}

bool uiIsScreenOn() { return canvas ? screenOn : false; }

#endif  // ZWACK_UI
