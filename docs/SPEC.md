# ZwackESP32 specification

Status: current as of 2026-12-21. Owner: Christopher. License: MIT (D-045).
Companion files: [DECISIONS.md](DECISIONS.md) (decision log and open questions), [../README.md](../README.md) (how to build, flash, use).

This document records what ZwackESP32 is for, what it must do, and what we have decided about how it does it. It leads the code: every change updates this spec first, then the code, then the README (D-044, see `CLAUDE.md`). If the code and this document ever disagree, that is a bug; fix it in the same pull request.

## 1. Purpose

ZwackESP32 is ESP32 firmware that pretends to be a BLE smart trainer. Zwift, running on Christopher's Mac, should see it as a controllable power source with no real bike hardware attached.

It is the same idea as the Node.js [zwack](https://github.com/paixaop/zwack) project, moved onto its own radio. Zwack can't run on an ESP32, and a laptop can't discover a BLE peripheral that it is advertising itself (BLE has no loopback on any OS). A separate board with its own radio solves that. Two VMs with two Bluetooth adapters would also work, but that was judged overkill.

### Primary use

Test Zwift (and other training apps) against a trainer whose numbers you control: change power, cadence and speed from the laptop while riding in Zwift, and watch how Zwift responds to ERG targets and grade changes.

### Non-goals (for now)

- Real sensor input (crank sensors, power meters, potentiometers).
- Physics: power does not change with grade or resistance unless the rider changes it (D-023).
- Heart rate, CSC-only sensors, ANT+.
- Any control path besides the serial console and the on-board touch UI, such as Wi-Fi/HTTP or a phone app (D-025).
- Shipping as a product; this is a personal test tool.

## 2. Hardware

| | Primary target | Secondary target |
|---|---|---|
| Board | Waveshare ESP32-S3-Touch-AMOLED-1.75C | Any classic ESP32 dev board (WROOM-32 / DevKitC) |
| SoC | ESP32-S3R8 | ESP32 |
| Memory | 8 MB octal PSRAM, 32 MB flash (16 MB used, see D-008) | 520 KB SRAM, 4 MB flash |
| Host link | Native USB on the USB-C port (USB CDC serial) | USB-UART bridge |
| PlatformIO env | `waveshare_s3_amoled_175c` (default) | `esp32dev` |

The Waveshare board also has a CO5300 466x466 AMOLED with QSPI, a CST9217 touch controller, an AXP2101 PMU, a QMI8658 IMU and audio. The display, touch, the PWR and BOOT buttons and the AXP2101 (power-off, battery gauge and charge limit) are used (section 6). The IMU and audio aren't. Pin assignments are in `src/ui.cpp` and `src/power.cpp`.

The board is plugged into the Mac by one USB-C cable, which powers it, flashes it and carries the serial console.

## 3. Software stack

- PlatformIO project (`platformio.ini` + `src/`), not an Arduino IDE sketch.
- Arduino framework on the `espressif32` platform 9.0.0, which resolves to Arduino-ESP32 core 4.0.0 (D-026).
- NimBLE-Arduino `^2.5.0` (2.x callback API; currently resolves to 2.6.0). NimBLE 3.x changes the `onWrite` signature, so upgrading is a deliberate change.
- Peripheral role only; central and observer roles are compiled out.
- Arduino C++, not Rust.

## 4. BLE interface

Advertised name: **ZwackESP32**. The primary advertisement carries the name, the FTMS and CPS service UUIDs, and FTMS Service Data (machine available, indoor bike type) so apps classify it as a trainer. It accepts one client at a time: advertising stops while a client is connected and restarts when it disconnects. FTMS control belongs to the connection that requested it (or wrote first); Control Point writes from any other connection get Control Not Permitted (0x05). See D-034.

### 4.1 Fitness Machine Service (FTMS), 0x1826

| Characteristic | UUID | Properties | Content |
|---|---|---|---|
| Fitness Machine Feature | 0x2ACC | read | Cadence, resistance level, power; targets: resistance, power, indoor bike simulation, wheel circumference |
| Indoor Bike Data | 0x2AD2 | notify, 1 Hz | Speed (0.01 km/h), cadence (0.5 rpm), resistance level, power (W) |
| Training Status | 0x2AD3 | read/notify | Idle |
| Supported Resistance Level Range | 0x2AD6 | read | 0.0 to 100.0, step 1.0 |
| Supported Power Range | 0x2AD8 | read | Constants in `main.cpp`, step 1 W |
| Fitness Machine Control Point | 0x2AD9 | write, indicate | See 4.2 |
| Fitness Machine Status | 0x2ADA | notify | Sent after each successful control command |

### 4.2 Control Point behaviour

| Op code | Command | Behaviour |
|---|---|---|
| 0x00 | Request Control | Granted |
| 0x01 | Reset | Clears targets and simulation parameters |
| 0x04 | Set Target Resistance | Stores level, leaves ERG mode. Accepts UINT8 (spec) or SINT16 (some apps) |
| 0x05 | Set Target Power | Enters ERG mode with that target |
| 0x07 | Start/Resume | Acknowledged |
| 0x08 | Stop/Pause | Acknowledged |
| 0x11 | Set Indoor Bike Simulation Parameters | Stores grade, wind, Crr, Cw; leaves ERG mode; logs only on change |
| 0x12 | Set Wheel Circumference | Stored |
| other | | Response "Op Code not supported" |

Every write gets the 0x80 response indication. Control is granted implicitly if an app writes without requesting control first (D-011).

### 4.3 Cycling Power Service (CPS), 0x1818

| Characteristic | UUID | Content |
|---|---|---|
| Cycling Power Measurement | 0x2A63 | notify, 1 Hz: instantaneous power, cumulative wheel revs + last wheel event (1/2048 s), cumulative crank revs + last crank event (1/1024 s) |
| Cycling Power Feature | 0x2A65 | Wheel and crank revolution data supported |
| Sensor Location | 0x2A5D | Rear hub |

Crank and wheel counters are simulated every 50 ms from cadence and speed, with event times back-dated to the moment each revolution completes, so apps derive a steady cadence and speed. Wheel circumference defaults to 2.096 m (700x23c).

### 4.4 Device Information Service (DIS), 0x180A

Manufacturer name (0x2A29), model number (0x2A24), firmware revision (0x2A26).

## 5. Simulation and control

### 5.1 Values

| Value | Default | Serial command |
|---|---|---|
| Power | 150 W | `p 250` or bare `250` |
| Cadence | 80 rpm | `c 90` |
| Speed | 25 km/h | `s 32.5` |
| ERG-follow | on | `e` toggles |
| Pause | off | `x` toggles (reports 0 W / 0 rpm / 0 km/h) |
| Status / help | | `?` / `h` |

The console runs at 115200 baud over USB CDC. A status line prints every 10 seconds and every Control Point command is logged.

### 5.2 Reported power

1. Paused: 0 W.
2. ERG-follow on and the app has set a target power: report the target, like a real trainer that holds you to it.
3. Otherwise: report the manual power.

Entering sim mode (grade) or setting a resistance leaves ERG mode and returns to manual power. Grade, wind and resistance are stored and logged but do not change power (non-goal in section 1).

## 6. On-board display, touch and buttons

Step 4 of the plan. Built, merged to `main` and checked on the board by Christopher.

- Show live watts, cadence, ERG target and grade on the AMOLED.
- Touch controls to adjust power, so the serial console is optional.
- The UI lives in `src/ui.h` and `src/ui.cpp`, compiled only when `-DZWACK_UI` is set, with small hooks into `setup()` and `loop()`. It reads the shared simulator state (`SimState sim`, `currentPowerW()`), and touch actions are sent as console commands through `handleCommand`, so serial and touch share one code path (D-029).
- Touch pins match Waveshare's configuration; the CST9217 needs `setMirrorXY(true, true)` to line up with the display.
- Libraries: GFX Library for Arduino 1.7.0 (CO5300 display) and SensorLib 0.3.4 (touch), on the stock platform (D-026). It was reviewed on the board before merging (D-028).
- Physical buttons (D-030): hold PWR 2 s to power off through the AXP2101 (short PWR press powers on); a short BOOT press turns the screen off and on, and touch is ignored while it's off. The screen also turns off, and the board powers off, by itself when idle (section 6.1). Lives in `src/power.h`/`src/power.cpp`, compiled only with `-DZWACK_PMU`.
- Battery (D-031): the battery charge in percent shows just under the connection status, in the same text size as rpm and km/h, with a battery icon (green; orange below 30 %, red below 15 %, cyan with a bolt while charging; grey `USB` when no battery is connected). It comes from the AXP2101's built-in fuel gauge, read every 5 s in `power.cpp` (`powerBatteryPercent()`, `powerIsCharging()`). The ERG target line moved down to y = 124 to make room.
- The README shows an image of the screen (`docs/images/ui.png`, D-032), and of the cadence page (`docs/images/ui-cadence.png`).
- Cadence page (D-033): a second page, reached by swiping left (right goes back), with page dots at y = 446 on both pages. It shows CADENCE, battery, the reported power, the set cadence (`sim.cadenceRpm`, passed as `UiState.cadenceSetRpm`) in large cyan digits (red with `PAUSED` while paused), - / + that snap to the next multiple of 5 rpm (0-250, hold to repeat), and 70 / 80 / 90 presets. All send `c <rpm>` through `handleCommand`. Speed is not adjustable on the screen: Zwift computes speed from power, so it would change nothing there (`s` in the console still works). Touch buttons fire on release (or after 450 ms held for - / +) so a swipe starting on a button doesn't press it; a swipe is at least 70 px sideways and more than twice the vertical travel.

### 6.1 Idle screen-off and auto power-off

Asked for by Christopher on 2026-12-15 (D-049). The board turns its screen off, and later powers itself off, when nobody is using it. This applies only to the Waveshare env (`-DZWACK_PMU`). On `esp32dev` there is no screen or PMU, so nothing changes.

**Idle profiles.** The power-off timer runs only while no BLE client (Zwift) is connected. While Zwift is connected, the board counts as in use and never powers off, because Zwift sends commands only when something changes (an ERG target or a grade), so they can be minutes apart in a normal ride.

| Profile | When | Screen off after | Power off after |
|---|---|---|---|
| Not connected | No BLE client, not paused | 2 min | 10 min |
| Paused | No BLE client and paused (the PAUSE button or `x`) | 30 s | 3 min |
| Connected and paused | Zwift connected, paused | 2 min | never |

The paused profile is shorter because pressing PAUSE means the rider is done for a while. Connected and paused only turns the screen off (burn-in, below); resuming (`x`, the GO button, or the app's Start/Resume) turns it back on. The times are compile-time constants in `src/power.cpp` (no settings screen or serial command), each overridable with a `-D` build flag for testing.

**What counts as activity.** Each of these restarts both timers, measured from the latest one:

- Boot.
- Any touch on the screen, including a tap on a dark screen and a swipe.
- A BOOT press, or a short PWR press.
- Any serial console command, including commands from a pacing script on the Mac, and every touch button (they go through the same `handleCommand`).
- A BLE client connecting or disconnecting. The disconnect matters: without it, a long ride with no touches would end in an immediate power-off when Zwift disconnects.

A change of profile (pausing or resuming) is a command, so it also restarts the timers.

**Screen off.** When the screen-off time passes, the screen turns off the same way BOOT turns it off (panel asleep, nothing redrawn). The difference is that a touch wakes it. That waking touch is only a wake: it doesn't press the button under the finger and doesn't turn the page. A screen turned off with BOOT still ignores touch (D-030), but the idle timers keep running and the power-off warning still turns it on.

**Wake on connect.** If a BLE client connects while the screen is off (for either reason), the screen turns on at once, before power-off.

**Power-off warning.** For the last 30 s before power-off, the screen turns on (even if it was off) and shows a full-screen countdown instead of the normal page: `POWERING OFF` in orange, the seconds left in large digits, `tap to stay on`, and an orange ring around the edge of the round display that drains as time runs out (mockup A, chosen by Christopher, D-050). Any activity cancels it: a touch anywhere (the touch is not passed to the buttons underneath), BOOT (as soon as it is pressed, and its release then doesn't toggle the screen), a PWR tap, a serial command or a BLE connection. At the deadline, advertising stops and the client count is checked once more, so a connection accepted in the last moment keeps the board on. After a cancel the normal page comes back and the timers start again.

**Power off.** When the power-off time passes, the board powers off exactly as a 2 s PWR hold does (D-030): `Powering off` on the screen, BLE stopped, then AXP2101 shutdown. A short PWR press turns it back on. This applies on USB too: the AXP2101 cuts the rails even with USB connected. While the board is off, its USB serial port disappears from the Mac, so flashing or a pacing script needs a PWR tap first. The AXP2101 keeps charging the battery from USB while the board is off.

**Battery on USB.** The board usually sits on the Mac's USB cable for days, so the battery would sit at 100 %, which ages a Li-ion cell fastest. The AXP2101 charge target voltage is set to 4.1 V instead of the default 4.2 V at every boot (`setChargeTargetVoltage`). That stops charging at roughly 85 to 90 % of full capacity, which gives a little less runtime on battery and much less ageing. The on-screen percentage comes from the AXP2101 fuel gauge, which may read below 100 % when charging stops (D-051).

**Burn-in protection** (D-052). AMOLED pixels wear with time and brightness, so anything drawn in the same place for hours (the status text, battery icon, - / + rings, ERG and PAUSE pills) can leave a ghost. Besides the screen-off above:

- *Dim when untouched.* While a client is connected, the screen drops to about 25 % brightness (45 of 255, full is 180) after 60 s with no touch. A touch, a BOOT press that turns the screen on, a new or changed ERG target, a connect, a pause or a resume bring it back to full at once. The touch that brightens it also acts as usual, because the page is still readable when dim.
- *Quiet static parts* (D-055, mockup B chosen by Christopher). Toggle pills are never solid: an active pill (ERG on, GO while paused, the current cadence preset) is a 3 px ring with its label in the pill's colour (orange, red, cyan), and an inactive pill is a 2 px dim grey ring with a grey label. The parts that never change are drawn dim: `CONNECTED` in dark green (`0x0400`), the `CADENCE` title in dark cyan (`0x0410`), the battery outline and percentage in grey (the coloured charge fill is unchanged), the - / + rings in dim grey (`0x4208`) with grey symbols, and the page dots in grey (current) and dim grey (other). Live values (power, ERG target, cadence, grade, speed) keep their bright colours. This lights about a quarter of the pixels the solid ERG pill did, and the pill's interior is exactly what pixel shift can't help.
- *Pixel shift.* The whole picture moves to the next of nine positions, 3 px apart (offsets -3, 0 and +3 in x and y), once a minute, on every page and the countdown. Edges that would leave the panel are cut off (the round panel's corners aren't visible anyway) and the uncovered strip is black. Touch targets don't move; they are larger than the shift.

**Serial log.** Each step is logged: `[PWR] Idle: screen off`, `[PWR] Idle: power-off in 30 s`, `[PWR] Idle: power-off cancelled`, `[PWR] Idle: powering off`, and `[UI] Screen on` when a touch or connection wakes it.

## 7. Acceptance criteria

1. `pio run` builds both `waveshare_s3_amoled_175c` and `esp32dev` with no errors.
2. `pio run -t upload` flashes the Waveshare board over USB-C from the Mac.
3. The serial console answers `?` with the current state after boot.
4. nRF Connect sees "ZwackESP32" with FTMS, CPS and DIS, and Indoor Bike Data notifications tick at 1 Hz.
5. Zwift pairs it as Power Source, Controllable and Cadence. Changing `p` changes avatar speed within a couple of seconds.
6. In a Zwift ERG workout, the reported power follows the target with ERG-follow on, and the manual value with it off.
7. In free ride, grade changes arrive and are logged. (All of 1 to 8 verified on 2026-12-11.)
8. (Step 4) The display shows live values and touch changes power, without breaking 1 to 7.
9. (Idle, section 6.1) With Zwift disconnected and not paused, the screen turns off after 2 min and the board powers off after 10 min, with the countdown for the last 30 s; paused, after 30 s and 3 min. A tap on the dark screen wakes it without pressing a button, Zwift connecting wakes it, and any touch cancels the countdown. While Zwift is connected it never powers off; the screen dims after 1 min without a touch and turns off after 2 min if paused. The picture shifts by a few pixels once a minute. (Verified on the board by Christopher on 2026-12-20 with shortened timers, D-053.)

## 8. Plan and ownership

| Step | Work | Owner | Status (2026-12-11) |
|---|---|---|---|
| 1 | Port to Waveshare ESP32-S3 board | Build thread | Done |
| 2 | Compile, flash, serial check on the Mac | Build thread | Done |
| 3 | Zwift pairing and ride test | Build thread | Done: Zwift detects and rides with it |
| 4 | AMOLED display and touch UI | Planning thread | Done: merged and checked on the board |
| - | This spec and decision log | Spec thread | Written; kept up to date by every thread |

Only one session builds or flashes at a time, because there is one USB port. The public GitHub repo [cbibbs/zwack-esp32](https://github.com/cbibbs/zwack-esp32) is the source of truth (D-038, D-045), released under the MIT license, with `main` protected from force-push and deletion and gated on the Build checks (D-046); the Mac's working copy is at `~/development/zwack-esp32`.

## 9. References

- Bluetooth SIG Fitness Machine Service 1.0, Cycling Power Service 1.1, Device Information Service.
- Protocol references, studied for behaviour only and not copied: [michidk/fitsim](https://github.com/michidk/fitsim), [Rafaday/ESP32-FTMS-Bike](https://github.com/Rafaday/ESP32-FTMS-Bike), [Berg0162/DirCon](https://github.com/Berg0162/DirCon).
