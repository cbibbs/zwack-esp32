# ZwackESP32 specification

Status: current as of 2026-12-11. Owner: Christopher. License: MIT (D-045).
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

The Waveshare board also has a CO5300 466x466 AMOLED with QSPI, a CST9217 touch controller, an AXP2101 PMU, a QMI8658 IMU and audio. The display, touch, the PWR and BOOT buttons and the AXP2101 (power-off and battery gauge) are used (section 6). The IMU and audio aren't. Pin assignments are in `src/ui.cpp` and `src/power.cpp`.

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
- Physical buttons (D-030): hold PWR 2 s to power off through the AXP2101 (short PWR press powers on); a short BOOT press turns the screen off and on, and touch is ignored while it's off. Lives in `src/power.h`/`src/power.cpp`, compiled only with `-DZWACK_PMU`.
- Battery (D-031): the battery charge in percent shows just under the connection status, in the same text size as rpm and km/h, with a battery icon (green; orange below 30 %, red below 15 %, cyan with a bolt while charging; grey `USB` when no battery is connected). It comes from the AXP2101's built-in fuel gauge, read every 5 s in `power.cpp` (`powerBatteryPercent()`, `powerIsCharging()`). The ERG target line moved down to y = 124 to make room.
- The README shows an image of the screen (`docs/images/ui.png`, D-032), and of the cadence page (`docs/images/ui-cadence.png`).
- Cadence page (D-033): a second page, reached by swiping left (right goes back), with page dots at y = 446 on both pages. It shows CADENCE, battery, the reported power, the set cadence (`sim.cadenceRpm`, passed as `UiState.cadenceSetRpm`) in large cyan digits (red with `PAUSED` while paused), - / + that snap to the next multiple of 5 rpm (0-250, hold to repeat), and 70 / 80 / 90 presets. All send `c <rpm>` through `handleCommand`. Speed is not adjustable on the screen: Zwift computes speed from power, so it would change nothing there (`s` in the console still works). Touch buttons fire on release (or after 450 ms held for - / +) so a swipe starting on a button doesn't press it; a swipe is at least 70 px sideways and more than twice the vertical travel.

## 7. Acceptance criteria

1. `pio run` builds both `waveshare_s3_amoled_175c` and `esp32dev` with no errors.
2. `pio run -t upload` flashes the Waveshare board over USB-C from the Mac.
3. The serial console answers `?` with the current state after boot.
4. nRF Connect sees "ZwackESP32" with FTMS, CPS and DIS, and Indoor Bike Data notifications tick at 1 Hz.
5. Zwift pairs it as Power Source, Controllable and Cadence. Changing `p` changes avatar speed within a couple of seconds.
6. In a Zwift ERG workout, the reported power follows the target with ERG-follow on, and the manual value with it off.
7. In free ride, grade changes arrive and are logged. (All of 1 to 8 verified on 2026-12-11.)
8. (Step 4) The display shows live values and touch changes power, without breaking 1 to 7.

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
