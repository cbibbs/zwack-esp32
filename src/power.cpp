// Board buttons and power: see power.h.
//
// Wiring (Waveshare ESP32-S3-Touch-AMOLED-1.75C schematic):
//   PWR key  -> 510R -> AXP2101 PWRON (active low at the PMU), and through
//               a BSS138 inverter to GPIO3 (10K pull-up): GPIO3 is HIGH while
//               PWR is pressed.
//   BOOT key -> GPIO0, active low.
//   AXP2101  -> I2C 0x34 on SDA 15 / SCL 14 (shared with touch). Its IRQ pin
//               is not wired to the ESP32, so IRQ status is polled over I2C.
//
// The AXP2101's own long-press power-off can only be set to 4 s or longer, so
// the 2 s hold is detected in firmware: the PMU's PKEY long-press IRQ is set
// to fire at 2 s and polled. Without a PMU the GPIO3 level is timed instead,
// and power-off falls back to deep sleep with wake on GPIO3.
//
// Idle timeouts (SPEC 6.1, D-049, D-052): while no BLE client is connected, the
// screen turns off after a while and the board later powers off through the
// same path as a PWR hold, with a countdown on screen for the last 30 s.
// Touch, BOOT, a PWR tap, any console or touch command, and a BLE connect or
// disconnect restart the timers. While connected and paused, only the screen
// turns off. Times can be overridden with -D for testing.
#ifdef ZWACK_PMU

#include "power.h"

#include <Arduino.h>
#include <NimBLEDevice.h>
#include <Wire.h>
#include <esp_sleep.h>

#define XPOWERS_CHIP_AXP2101
#include <XPowersLib.h>

#include "ui.h"

static const int      PIN_I2C_SDA  = 15;
static const int      PIN_I2C_SCL  = 14;
static const gpio_num_t PIN_PWR_KEY = GPIO_NUM_3;  // HIGH while pressed
static const int      PIN_BOOT_KEY = 0;            // LOW while pressed

static const uint32_t PWR_HOLD_MS       = 2000;  // GPIO fallback hold time
static const uint32_t PMU_POLL_MS       = 100;
static const uint32_t BOOT_DEBOUNCE_MS  = 30;
static const uint32_t BOOT_SHORT_MAX_MS = 1000;  // longer presses are ignored
static const uint32_t RELEASE_WAIT_MS   = 8000;
static const uint32_t BATTERY_POLL_MS   = 5000;

// Idle timeouts in seconds (SPEC 6.1).
#ifndef IDLE_SCREEN_OFF_S
#define IDLE_SCREEN_OFF_S   120   // not connected, not paused
#endif
#ifndef IDLE_POWER_OFF_S
#define IDLE_POWER_OFF_S    600
#endif
#ifndef PAUSED_SCREEN_OFF_S
#define PAUSED_SCREEN_OFF_S 30    // not connected, paused
#endif
#ifndef PAUSED_POWER_OFF_S
#define PAUSED_POWER_OFF_S  180
#endif
#ifndef CONNECTED_PAUSED_SCREEN_OFF_S
#define CONNECTED_PAUSED_SCREEN_OFF_S 120  // connected and paused: screen only (burn-in)
#endif
#ifndef POWER_OFF_WARNING_S
#define POWER_OFF_WARNING_S 30    // countdown before an idle power-off
#endif

// Charge target: 4.1 V instead of the AXP2101's 4.2 V default, so a battery
// that sits on USB for days isn't held at 100 % (SPEC 6.1, D-051).
static const uint8_t CHARGE_TARGET = XPOWERS_AXP2101_CHG_VOL_4V1;

static XPowersPMU pmu;
static bool       pmuOk = false;
static int        batteryPct = -1;
static bool       charging   = false;
static volatile bool shuttingDown = false;

// Idle timer state (only touched from loop()).
static uint32_t idleSince      = 0;      // millis() of the last activity
static bool     idleScreenDone = false;  // screen already turned off this idle spell
static int      countdownSec   = -1;     // power-off countdown, -1 = none
static uint32_t seenTouches    = 0;      // uiTouchCount() at the last check
static bool     wasConnected   = false;
static bool     wasPaused      = false;

static bool pwrPressed() { return digitalRead(PIN_PWR_KEY) == HIGH; }

// Waits (bounded) for PWR to be released, so the PMU does not see the still-
// held key as a fresh power-on press, and deep sleep does not wake at once.
static void waitPwrRelease() {
  for (uint32_t t0 = millis(); pwrPressed() && millis() - t0 < RELEASE_WAIT_MS;) delay(10);
}

static void stopBle() {
  NimBLEServer* srv = NimBLEDevice::getServer();
  if (srv) {
    srv->advertiseOnDisconnect(false);  // don't re-advertise after we drop the link
    for (uint16_t h : srv->getPeerDevices()) srv->disconnect(h);
  }
  NimBLEDevice::stopAdvertising();
}

static void deepSleepUntilPwr() {
  waitPwrRelease();
  uiSetScreenOn(false);
  Serial.println("[PWR] Deep sleep; press PWR to wake");
  Serial.flush();
  esp_sleep_enable_ext0_wakeup(PIN_PWR_KEY, 1);  // wake when GPIO3 goes HIGH
  esp_deep_sleep_start();
}

[[noreturn]] static void powerOff() {
  shuttingDown = true;  // read by the BLE disconnect callback
  Serial.println("[PWR] Powering off");
  Serial.flush();
  uiShowMessage("Powering off");
  stopBle();
  waitPwrRelease();
  delay(500);

  if (pmuOk) {
    pmu.clearIrqStatus();
    pmu.shutdown();
    delay(1500);
    // Still running: the PMU did not cut the rails.
    Serial.println("[PWR] PMU shutdown did not cut power; using deep sleep");
  }
  deepSleepUntilPwr();
  for (;;) {}
}

void powerNoteActivity() {
  idleSince = millis();
  idleScreenDone = false;
  if (countdownSec >= 0) {
    countdownSec = -1;
    Serial.println("[PWR] Idle: power-off cancelled");
  }
}

void powerBegin() {
  idleSince = millis();
  pinMode(PIN_PWR_KEY, INPUT);         // external 10K pull-up + BSS138
  pinMode(PIN_BOOT_KEY, INPUT_PULLUP);

  // Wire is already running on these pins (touch started it); begin() with the
  // same pins leaves the bus as it is.
  pmuOk = pmu.begin(Wire, AXP2101_SLAVE_ADDRESS, PIN_I2C_SDA, PIN_I2C_SCL);
  if (!pmuOk) {
    Serial.println("[PWR] AXP2101 not found; PWR hold -> deep sleep");
    return;
  }
  pmu.disableIRQ(XPOWERS_AXP2101_ALL_IRQ);
  pmu.clearIrqStatus();
  pmu.setIrqLevelTime(XPOWERS_AXP2101_IRQ_TIME_2S);   // long-press IRQ after 2 s
  pmu.setPowerKeyPressOnTime(XPOWERS_POWERON_128MS);  // short press powers on
  // Long press = power off; short press = activity (restarts the idle timers).
  pmu.enableIRQ(XPOWERS_AXP2101_PKEY_LONG_IRQ | XPOWERS_AXP2101_PKEY_SHORT_IRQ);
  pmu.setChargeTargetVoltage(CHARGE_TARGET);
  // Battery: detection and voltage ADC. The built-in fuel gauge (percentage)
  // is on by default after reset; XPowersLib 0.3.3 has no call to toggle it.
  pmu.enableBattDetection();
  pmu.enableBattVoltageMeasure();
  Serial.printf("[PWR] AXP2101 ready: VBUS %s, battery %s, hard-off after %d s\n",
                pmu.isVbusIn() ? "in" : "out",
                pmu.isBatteryConnect() ? "connected" : "none",
                4 + 2 * pmu.getPowerKeyPressOffTime());
  if (pmu.isBatteryConnect())
    Serial.printf("[PWR] Battery %d%%, %u mV, %s\n", pmu.getBatteryPercent(),
                  pmu.getBattVoltage(), pmu.isCharging() ? "charging" : "not charging");
}

static void pollPwr() {
  uint32_t now = millis();
  if (pmuOk) {
    static uint32_t lastPoll = 0;
    if (now - lastPoll < PMU_POLL_MS) return;
    lastPoll = now;
    pmu.getIrqStatus();
    bool longPress = pmu.isPekeyLongPressIrq();
    bool shortPress = pmu.isPekeyShortPressIrq();
    pmu.clearIrqStatus();
    if (longPress) powerOff();
    if (shortPress) powerNoteActivity();
    return;
  }
  static uint32_t pressedSince = 0;
  if (!pwrPressed()) {
    pressedSince = 0;
  } else if (pressedSince == 0) {
    pressedSince = now ? now : 1;
    powerNoteActivity();
  } else if (now - pressedSince >= PWR_HOLD_MS) {
    powerOff();
  }
}

// BOOT: debounced; a short press toggles the screen on release.
static void pollBoot() {
  static bool     stable    = false;  // debounced "pressed"
  static bool     lastRaw   = false;
  static uint32_t rawSince  = 0;
  static uint32_t pressedAt = 0;
  static bool     cancelled = false;  // this press already cancelled a countdown

  uint32_t now = millis();
  bool raw = digitalRead(PIN_BOOT_KEY) == LOW;
  if (raw != lastRaw) {
    lastRaw = raw;
    rawSince = now;
    return;
  }
  if (raw == stable || now - rawSince < BOOT_DEBOUNCE_MS) return;
  stable = raw;
  if (stable) {
    pressedAt = now;
    // During the power-off countdown BOOT cancels it as soon as it goes down
    // (so a press in the last moment still counts), and its release doesn't
    // toggle the screen.
    cancelled = countdownSec >= 0;
    if (cancelled) powerNoteActivity();
  } else if (cancelled) {
    cancelled = false;
  } else if (now - pressedAt <= BOOT_SHORT_MAX_MS) {
    // A countdown that started while BOOT was held: just cancel it.
    if (countdownSec < 0) uiSetScreenOn(!uiIsScreenOn());
    powerNoteActivity();
  }
}

static void pollBattery() {
  static uint32_t lastPoll = 0;
  uint32_t now = millis();
  if (!pmuOk || (lastPoll != 0 && now - lastPoll < BATTERY_POLL_MS)) return;
  lastPoll = now ? now : 1;
  if (!pmu.isBatteryConnect()) {
    batteryPct = -1;
    charging = false;
    return;
  }
  int pct = pmu.getBatteryPercent();
  batteryPct = pct < 0 ? -1 : constrain(pct, 0, 100);
  charging = pmu.isCharging();
}

// Idle timers (SPEC 6.1). Runs after the buttons, so a press in this loop
// has already restarted them.
static void pollIdle(bool connected, bool paused) {
  uint32_t touches = uiTouchCount();
  if (touches != seenTouches) {
    seenTouches = touches;
    powerNoteActivity();
  }
  if (paused != wasPaused) {  // also catches the app's Start/Resume
    wasPaused = paused;
    powerNoteActivity();
    if (connected && !paused && !uiIsScreenOn()) {
      Serial.println("[PWR] Resumed: screen on");
      uiSetScreenOn(true);
    }
  }
  if (connected != wasConnected) {
    wasConnected = connected;
    powerNoteActivity();
    if (connected && !uiIsScreenOn()) {
      Serial.println("[PWR] Client connected: screen on");
      uiSetScreenOn(true);
    }
  }
  if (connected) {
    // Zwift connected: in use, never powers off. If paused, only the screen
    // turns off, so a static picture doesn't burn in (D-052).
    if (paused && !idleScreenDone &&
        millis() - idleSince >= CONNECTED_PAUSED_SCREEN_OFF_S * 1000UL) {
      idleScreenDone = true;
      if (uiIsScreenOn()) {
        Serial.println("[PWR] Connected and paused: screen off");
        uiSetScreenOn(false, true);  // a touch wakes it
      }
    }
    return;
  }

  const uint32_t screenOffMs = (paused ? PAUSED_SCREEN_OFF_S : IDLE_SCREEN_OFF_S) * 1000UL;
  const uint32_t powerOffMs  = (paused ? PAUSED_POWER_OFF_S : IDLE_POWER_OFF_S) * 1000UL;
  const uint32_t warnMs      = POWER_OFF_WARNING_S * 1000UL;
  const uint32_t idleMs      = millis() - idleSince;

  if (idleMs >= powerOffMs) {
    // A client may have connected after loop() sampled the count. Stop
    // advertising first so no new one can arrive, then look again: an
    // accepted connection wins and the board stays on.
    NimBLEDevice::stopAdvertising();
    NimBLEServer* srv = NimBLEDevice::getServer();
    if (srv && srv->getConnectedCount() > 0) {
      Serial.println("[PWR] Idle: power-off skipped, client just connected");
      return;  // next loop sees the connection and restarts the timers
    }
    Serial.println("[PWR] Idle: powering off");
    powerOff();
  }
  if (idleMs + warnMs >= powerOffMs) {
    int left = static_cast<int>((powerOffMs - idleMs + 999) / 1000);
    if (countdownSec < 0) {
      Serial.printf("[PWR] Idle: power-off in %d s\n", left);
      uiSetScreenOn(true);
    }
    countdownSec = left;
    return;
  }
  if (!idleScreenDone && idleMs >= screenOffMs) {
    idleScreenDone = true;
    if (uiIsScreenOn()) {
      Serial.println("[PWR] Idle: screen off");
      uiSetScreenOn(false, true);  // a touch wakes it
    }
  }
}

void powerLoop(bool bleConnected, bool paused) {
  pollPwr();
  pollBoot();
  pollBattery();
  pollIdle(bleConnected, paused);
}

int powerOffCountdownSec() { return countdownSec; }
int powerOffWarningSec() { return POWER_OFF_WARNING_S; }

int  powerBatteryPercent() { return batteryPct; }
bool powerIsCharging() { return charging; }
bool powerShuttingDown() { return shuttingDown; }

#endif  // ZWACK_PMU
