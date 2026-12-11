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
| D-017 | Keep advertising while connected | Lets a second client (nRF Connect, a phone app) connect alongside Zwift | 2026-12-11 | Superseded by D-034 |
| D-018 | Use reference projects (fitsim, ESP32-FTMS-Bike, DirCon) for protocol behaviour only, no copied code | Christopher's instruction | 2026-12-11 | Active |
| D-019 | Four-step plan: S3 port, flash and serial check, Zwift ride test, then optional AMOLED/touch UI | Approved by Christopher | 2026-12-11 | Active |
| D-020 | Build thread owns steps 1 to 3; planning thread owns step 4; only one session builds or flashes at a time | Christopher asked for coordinated threads with no duplicated effort; one USB port | 2026-12-11 | Active |
| D-021 | Display/touch/PMU drivers go in separate `src/` files with small hooks into `setup()`/`loop()`, sharing `SimState sim` | Keeps the BLE core readable and avoids a second copy of simulator state | 2026-12-11 | Proposed |
| D-022 | Keep the spec and decision log in `docs/` next to the firmware | Decisions stay with the code they describe | 2026-12-11 | Active |
| D-023 | Grade and resistance will not change simulated power or speed | Christopher's answer to Q-003: keep the numbers predictable for testing | 2026-12-11 | Active |
| D-024 | Put the project in a private GitHub repo | Christopher's answer to Q-005. Repo: https://github.com/cbibbs/zwack-esp32 (private), initial commit 1f4da45 | 2026-12-11 | Active |
| D-025 | No control path beyond serial and the on-board touch UI (no Wi-Fi/HTTP, no phone app) | Christopher's answer to Q-006 | 2026-12-11 | Active |
| D-026 | Stay on the stock `espressif32` platform (9.0.0) for the display UI; no pioarduino | It already resolves to Arduino-ESP32 core 4.0.0, GFX Library for Arduino 1.7.0, SensorLib 0.3.4 and NimBLE-Arduino 2.6.0 (within `^2.5.0`), and `esp32dev` still builds. Answers Q-002 | 2026-12-11 | Active |
| D-027 | Keep the 16 MB flash layout | With the UI the S3 build is 656 KB, about 10% of the 6.25 MB app partition, and there are no image assets. Answers Q-004; confirms D-008 | 2026-12-11 | Active |
| D-028 | UI code lands on a `display-ui` branch after Christopher checks the screen and touch | Review on the real hardware before it joins the main branch | 2026-12-11 | Active |
| D-029 | UI lives in `src/ui.h`/`src/ui.cpp`, compiled only with `-DZWACK_UI`; touch actions go through `handleCommand` as console commands | One code path for serial and touch control, and the BLE core builds without the UI | 2026-12-11 | Active |
| D-030 | Physical buttons: hold PWR 2 s = power off via AXP2101 (PKEY long-press IRQ polled over I2C; deep-sleep fallback, ext0 on GPIO3), short PWR = power on; BOOT short press = screen on/off, touch ignored while off. Code in `src/power.h`/`src/power.cpp`, compiled only with `-DZWACK_PMU` | Chosen by Christopher 2026-12-10. PWR drives both AXP2101 PWRON and GPIO3 (inverted, HIGH while pressed); the AXP2101 IRQ pin isn't wired to the ESP32, and its own long-press off can't go below 4 s. Tested 2026-12-11 with USB connected: the USB port dropped about 1.1 s after "[PWR] Powering off" (a real power cut, no deep-sleep fallback) and the board stayed off until a short PWR press brought it back (a manual press, booted about 1.6 s after power-off), so power-off works with USB connected. Christopher confirmed all button tests passed. BOOT toggling tested cleanly | 2026-12-11 | Active |
| D-031 | Show battery % on the screen just under the connection status, same text size as rpm/km/h, with a coloured battery icon; read from the AXP2101 fuel gauge (`getBatteryPercent()`, polled every 5 s), no extra hardware | Asked for by Christopher 2026-12-11; he approved the mockup before the firmware change. The PMU is already on the I2C bus for the PWR button (D-030) | 2026-12-11 | Active |
| D-032 | README opens with an image of the screen, `docs/images/ui.png`, a pixel-faithful render of the `ui.cpp` layout (same 6x8 font, positions and colours) rather than a photo | Christopher wants GitHub visitors to see what was built; a render is sharp and easy to redo when the layout changes. Can be swapped for a photo of the board later | 2026-12-11 | Active |
| D-033 | Cadence control on a second touch page reached by a sideways swipe (page dots, - / + in 5 rpm steps, 70/80/90 presets); no speed control on the screen; touch buttons act on release | Christopher asked for it 2026-12-11 because the main page has no room for more buttons, and approved the mockup before the firmware change. Zwift ignores trainer speed (it derives speed from power), so a speed control would do nothing there. Acting on release stops a swipe from pressing the button it starts on | 2026-12-11 | Active |
| D-034 | One BLE client at a time and FTMS control tied to one connection: advertising is no longer restarted on connect, and after a disconnect it restarts (from the BLE disconnect callback) only when no client is left and the board isn't powering off, and an extra connection is dropped if one slips in. Enforced in app code: the prebuilt NimBLE stack is compiled for 3 connections, so `-DCONFIG_BT_NIMBLE_MAX_CONNECTIONS=1` has no effect. The connection that sends Request Control (or writes first) owns control; Control Point writes from any other connection get Control Not Permitted (0x05). Control is released when that connection drops. Supersedes D-017 | Security review 2026-12-11: any nearby device could connect alongside Zwift, set an ERG target up to 2000 W that Zwift then records (ERG-follow is on by default), or fill the connection slots so Zwift can't connect. Christopher asked to fix it. Trade-off: nRF Connect can no longer watch alongside Zwift | 2026-12-11 | Active |
| D-035 | Build both environments in GitHub Actions on every push to `main`, every pull request and every `v*` tag, with PlatformIO Core 6.2.0 (same as the Mac) | Nothing checked that `esp32dev` still builds; a failed check on the PR now catches it. A private repo on the free plan has 2,000 Actions minutes a month and a cached build takes a few | 2026-12-11 | Active |
| D-036 | Firmware version comes from git tags (`vMAJOR.MINOR.PATCH`) via `scripts/version.py`, replacing the hard-coded `0.1.0`; untagged builds report `0.0.0-dev` | The Device Information Firmware Revision never changed, so Zwift and nRF Connect couldn't tell builds apart | 2026-12-11 | Active |
| D-037 | A pushed `v*` tag publishes a GitHub Release with, per board, a merged single image (flash at 0x0 with esptool), the app, bootloader and partition images, and SHA-256 sums; first release is v0.2.0 (display, buttons, battery, cadence page) | A known-good image to reflash without PlatformIO, and a record of what each version contained | 2026-12-11 | Active |
| D-038 | The GitHub repo is the only source of truth; the old firmware copies in the project's shared files were removed. Build and flash from an up-to-date `main` unless deliberately testing a branch | The shared-file copies had drifted from `main` (missing the UI and power code) and could be built by mistake | 2026-12-11 | Active |
| D-039 | Delete merged branches and have GitHub delete head branches automatically on merge | Merged branches had piled up after four PRs | 2026-12-11 | Active |
| D-040 | Ideas from the DevOps review that weren't done now (exact version pins, branch protection, OTA, doc fixes and more) are kept in `docs/FUTURE-WORK.md` | Christopher asked for them as a list of future work, not changes now | 2026-12-11 | Active |
| D-041 | Make the BLE device name changeable at runtime, as a nice-to-have once everything else is settled | Christopher's answer to Q-007. Tracked in `docs/FUTURE-WORK.md` | 2026-12-11 | Deferred |

## Open questions

| # | Question | Notes | Owner |
|---|---|---|---|
| Q-001 | Does the firmware compile, flash and pair as expected? | Resolved 2026-12-11: both envs compile with no changes (PlatformIO 6.2.0, Arduino-ESP32 core 4.0.0 on espressif32 9.0.0, see D-026; S3 env 10.5% RAM, 8.6% flash), it flashed over /dev/cu.usbmodem1101, and the serial commands work. Known harmless warnings: `NimBLEService::start()` is deprecated (a no-op in NimBLE 2.x) and `CORE_DEBUG_LEVEL` is redefined. Christopher confirmed Zwift detects and rides with the simulated trainer (step 3). ERG mode verified in Zwift by Christopher 2026-12-11 (acceptance criterion 6). Grade behaviour in free ride (criterion 7) not yet explicitly checked | Build thread |
| Q-002 | Which platform and libraries for the display/touch UI? | Resolved 2026-12-11: stock espressif32 9.0.0, no pioarduino (D-026) | Planning thread |
| Q-003 | Should grade or resistance ever change the simulated power or speed? | Resolved 2026-12-11: no (D-023) | Christopher |
| Q-004 | Is 16 MB of flash enough long term, or is a 32 MB layout worth the effort? | Resolved 2026-12-11: keep 16 MB (D-027) | Planning thread |
| Q-005 | Should the project go into a GitHub repo? | Resolved 2026-12-11: yes, private repo (D-024) | Christopher |
| Q-006 | Is any other control path wanted (HTTP/Wi-Fi like fitsim, or a phone app)? | Resolved 2026-12-11: no (D-025) | Christopher |
| Q-007 | Should the device name or DIS strings be configurable at runtime? | Resolved 2026-12-11: yes for the device name, later (D-041) | Christopher |
