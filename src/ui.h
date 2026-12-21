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
// During the idle power-off countdown (UiState.powerOffInSec >= 0) a
// full-screen countdown replaces the pages.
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
  int   powerOffInSec;  // idle power-off countdown: seconds left, -1 = none
  int   powerOffWarnSec;// length of the countdown, for the draining ring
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
// Screen on/off. While off the panel sleeps and nothing is redrawn. With
// touchWakes false (BOOT button) touch is ignored, so taps in a pocket change
// nothing. With touchWakes true (idle screen-off) a touch turns the screen
// back on; that touch only wakes it and presses nothing.
void uiSetScreenOn(bool on, bool touchWakes = false);
bool uiIsScreenOn();
// Counts touches (each new finger-down, with the screen on or off), so the
// idle timers in power.cpp can see touch activity.
uint32_t uiTouchCount();
#else
inline bool uiBegin(UiCommandFn) { return false; }
inline void uiLoop(const UiState&) {}
inline void uiShowMessage(const char*) {}
inline void uiSetScreenOn(bool, bool = false) {}
inline bool uiIsScreenOn() { return false; }
inline uint32_t uiTouchCount() { return 0; }
#endif
