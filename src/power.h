// Board buttons and power for ZwackESP32 (Waveshare ESP32-S3-Touch-AMOLED-1.75C).
//
//   PWR  held 2 s  -> power off (AXP2101 shutdown; a short PWR press powers on)
//   BOOT short     -> screen on/off
//   Battery %      -> AXP2101 fuel gauge, shown on the screen
//
// Built only when ZWACK_PMU is defined (the Waveshare env). On other boards
// these calls compile to no-ops, so main.cpp needs no #ifdefs of its own.
#pragma once

#ifdef ZWACK_PMU
// Call once from setup(), after uiBegin() (touch has already started the
// shared I2C bus on SDA 15 / SCL 14; the PMU joins it).
void powerBegin();
// Call every loop(): polls the PWR and BOOT buttons and refreshes the battery.
void powerLoop();
// Battery charge 0-100 % from the AXP2101 fuel gauge, or -1 when no battery
// is connected (or there is no PMU). Refreshed every few seconds.
int powerBatteryPercent();
// True while the battery is charging (USB connected and not yet full).
bool powerIsCharging();
// True once a PWR-hold power-off has begun (BLE must not re-advertise).
bool powerShuttingDown();
#else
inline void powerBegin() {}
inline void powerLoop() {}
inline int  powerBatteryPercent() { return -1; }
inline bool powerIsCharging() { return false; }
inline bool powerShuttingDown() { return false; }
#endif
