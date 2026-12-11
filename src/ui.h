// On-board AMOLED display + touch UI for ZwackESP32.
//
// Built only when ZWACK_UI is defined (the Waveshare ESP32-S3-Touch-AMOLED-1.75C
// env). On other boards these calls compile to no-ops, so main.cpp needs no
// #ifdefs of its own.
//
// The UI never touches the simulator directly: main.cpp hands it a snapshot
// each loop, and touch actions come back as the same text commands the serial
// console accepts ("p 160", "c 90", "e", "x"), so there is one code path for
// changes. Two pages, switched by swiping sideways: main (power) and cadence.
#pragma once
#include <Arduino.h>

struct UiState {
  bool  connected;      // a BLE central (Zwift) is connected
  bool  paused;
  int   powerW;         // power actually being reported
  int   manualPowerW;   // power the rider set
  bool  ergFollow;      // report the app's ERG target instead of manual power
  bool  hasTargetPower; // the app sent an ERG target
  int   targetPowerW;
  float cadenceRpm;     // as reported (0 while paused)
  float cadenceSetRpm;  // cadence the rider set (shown on the cadence page)
  float speedKph;       // as reported
  float gradePct;       // from sim mode
  int   batteryPct;     // 0-100 from the AXP2101 fuel gauge, -1 = no battery
  bool  charging;       // battery is charging (USB in)
};

using UiCommandFn = void (*)(String);

#ifdef ZWACK_UI
// Starts the display and touch. Returns false (and the firmware carries on
// headless) if the display could not be started.
bool uiBegin(UiCommandFn onCommand);
// Call every loop(): polls touch and redraws when something changed.
void uiLoop(const UiState& s);
// Clears the screen and shows one line of centred text (e.g. "Powering off").
void uiShowMessage(const char* msg);
// Screen on/off (BOOT button). While off the panel sleeps, nothing is redrawn
// and touch is ignored, so taps in a pocket change nothing.
void uiSetScreenOn(bool on);
bool uiIsScreenOn();
#else
inline bool uiBegin(UiCommandFn) { return false; }
inline void uiLoop(const UiState&) {}
inline void uiShowMessage(const char*) {}
inline void uiSetScreenOn(bool) {}
inline bool uiIsScreenOn() { return false; }
#endif
