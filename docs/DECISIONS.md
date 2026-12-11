# ZwackESP32 decision log

Each entry records what was decided, why, and when. Add new entries at the bottom with the next number; don't rewrite old ones. If a decision is reversed, add a new entry that supersedes it and mark the old one "Superseded by D-xxx".

See [SPEC.md](SPEC.md) for the resulting design.

## Decisions

| # | Decision | Reason | Date | Status |
|---|---|---|---|---|
| D-001 | Run the trainer on a separate ESP32 instead of zwack on the Mac | BLE has no loopback, so Zwift can't see a peripheral the same machine advertises; zwack (Node.js) can't run on an ESP32; two VMs with two BT adapters is overkill | 2026-12-11 | Active |
| D-002 | Arduino C++, not Rust | Easier to modify and flash | 2026-12-11 | Active |
| D-003 | NimBLE-Arduino as the BLE stack | Lower RAM than the stock ESP32 BLE Arduino library | 2026-12-11 | Active |
| D-004 | Pin NimBLE-Arduino to `^2.5.0` (2.x API) | 3.x (master) changes the `onWrite` callback signature; upgrading should be deliberate | 2026-12-11 | Active |
| D-005 | PlatformIO project, not an Arduino IDE sketch | CLI build and flash, reproducible config | 2026-12-11 | Active |
| D-006 | Implement FTMS + CPS + DIS | FTMS gives Zwift a controllable trainer (ERG, resistance, grade); CPS gives a power and cadence source that apps without FTMS also understand; DIS identifies the device | 2026-12-11 | Active |
| D-007 | Primary target is the Waveshare ESP32-S3-Touch-AMOLED-1.75C; keep `esp32dev` as a second env | That board is what Christopher has plugged in; the classic env keeps the original "generic ESP32" goal working | 2026-12-11 | Active (supersedes the original "generic WROOM" target) |
| D-008 | Use 16 MB of the board's 32 MB flash | The prebuilt Arduino core doesn't address flash above 16 MB; 16 MB is far more than the firmware needs | 2026-12-11 | Active |
| D-009 | QIO flash with OPI PSRAM (`qio_opi`), PSRAM enabled | Matches the ESP32-S3R8's 8 MB octal PSRAM | 2026-12-11 | Active |
| D-010 | Serial console over native USB CDC (`ARDUINO_USB_CDC_ON_BOOT=1`) | The board's USB-C goes straight to the S3's USB, with no UART bridge | 2026-12-11 | Active |
| D-011 | Grant FTMS control implicitly if an app writes without Request Control | Some apps skip it; refusing would break them, and Zwift is unaffected | 2026-12-11 | Active |
| D-012 | Accept Set Target Resistance as UINT8 or SINT16 | FTMS 1.0 says UINT8, some apps send SINT16 | 2026-12-11 | Active |
| D-013 | Default values 150 W, 80 rpm, 25 km/h, changed via serial commands `p`/`c`/`s`/`e`/`x`/`?`/`h` | Lets Christopher change power from the laptop while Zwift runs | 2026-12-11 | Active |
| D-014 | ERG-follow on by default: report the app's target power while in ERG mode | Mimics a real trainer holding the rider to the target; `e` turns it off to test over- or under-shooting | 2026-12-11 | Active |
| D-015 | Grade, wind and resistance don't change simulated power | Keep the simulator predictable; power is whatever the rider sets | 2026-12-11 | Active, confirmed by D-023 |
| D-016 | Notify FTMS and CPS data at 1 Hz; simulate crank/wheel revs every 50 ms | 1 Hz matches common trainers; the fine step keeps revolution event times accurate | 2026-12-11 | Active |
| D-017 | Keep advertising while connected | Lets a second client (nRF Connect, a phone app) connect alongside Zwift | 2026-12-11 | Active |
| D-018 | Use reference projects (fitsim, ESP32-FTMS-Bike, DirCon) for protocol behaviour only, no copied code | Christopher's instruction | 2026-12-11 | Active |
| D-019 | Four-step plan: S3 port, flash and serial check, Zwift ride test, then optional AMOLED/touch UI | Approved by Christopher | 2026-12-11 | Active |
| D-020 | Build thread owns steps 1 to 3; planning thread owns step 4; only one session builds or flashes at a time | Christopher asked for coordinated threads with no duplicated effort; one USB port | 2026-12-11 | Active |
| D-021 | Display/touch/PMU drivers go in separate `src/` files with small hooks into `setup()`/`loop()`, sharing `SimState sim` | Keeps the BLE core readable and avoids a second copy of simulator state | 2026-12-11 | Proposed |
| D-022 | Keep the spec and decision log in `docs/` next to the firmware | Decisions stay with the code they describe | 2026-12-11 | Active |
| D-023 | Grade and resistance will not change simulated power or speed | Christopher's answer to Q-003: keep the numbers predictable for testing | 2026-12-11 | Active |
| D-024 | Put the project in a private GitHub repo | Christopher's answer to Q-005; build thread pushes it after the flash so it doesn't collide with build work | 2026-12-11 | Active |
| D-025 | No control path beyond serial and the on-board touch UI (no Wi-Fi/HTTP, no phone app) | Christopher's answer to Q-006 | 2026-12-11 | Active |

## Open questions

| # | Question | Notes | Owner |
|---|---|---|---|
| Q-001 | Does the firmware compile, flash and pair as expected? | Waiting on the build thread's Remote Control run (step 2) and the Zwift test (step 3). The code was syntax-checked and its NimBLE calls checked against the 2.5.0 headers, but it hasn't been compiled yet | Build thread |
| Q-002 | Which platform and libraries for the display/touch UI? | Waveshare's examples use Arduino-ESP32 core 3.x with GFX_Library_for_Arduino (CO5300), SensorLib (CST9217) and XPowersLib (AXP2101). PlatformIO's stock `espressif32` ships core 2.x, so this may mean moving to the pioarduino platform, which could affect the NimBLE build | Planning thread |
| Q-003 | Should grade or resistance ever change the simulated power or speed? | Resolved 2026-12-11: no (D-023) | Christopher |
| Q-004 | Is 16 MB of flash enough long term, or is a 32 MB layout worth the effort? | Only matters if assets for the UI grow large; PSRAM is available for frame buffers | Planning thread |
| Q-005 | Should the project go into a GitHub repo? | Resolved 2026-12-11: yes, private repo (D-024) | Christopher |
| Q-006 | Is any other control path wanted (HTTP/Wi-Fi like fitsim, or a phone app)? | Resolved 2026-12-11: no (D-025) | Christopher |
| Q-007 | Should the device name or DIS strings be configurable at runtime? | Currently compile-time constants in `main.cpp` | Christopher |
