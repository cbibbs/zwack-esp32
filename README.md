# ZwackESP32

<p align="center">
  <img src="docs/images/ui.png" width="380" alt="ZwackESP32 on-board display, main page: connection status, battery, ERG target, power with - / + buttons, cadence, grade, speed, and ERG / PAUSE toggles">
  <img src="docs/images/ui-cadence.png" width="380" alt="ZwackESP32 on-board display, cadence page: battery, power, cadence in rpm with - / + buttons and 70 / 80 / 90 presets">
</p>

ESP32 firmware that pretends to be a BLE smart trainer. Zwift (or TrainerRoad,
MyWhoosh, Rouvy, nRF Connect...) sees a device called **ZwackESP32** that it can
read power, cadence and speed from and send ERG / resistance / grade commands to.
No bike hardware needed: the values come from the USB serial console.

It's the same idea as the Node.js [zwack](https://github.com/paixaop/zwack)
project, but running on its own radio, so Zwift on your laptop can connect to it
(BLE has no loopback, so a laptop can't see a peripheral it is advertising itself).

## What it implements

| Service | UUID | Characteristics |
|---|---|---|
| Fitness Machine (FTMS) | `0x1826` | Feature `2ACC` (read), Indoor Bike Data `2AD2` (notify), Training Status `2AD3`, Supported Resistance Level Range `2AD6`, Supported Power Range `2AD8`, Control Point `2AD9` (write + indicate), Machine Status `2ADA` (notify) |
| Cycling Power (CPS) | `0x1818` | Measurement `2A63` (notify: power + wheel + crank revs), Feature `2A65`, Sensor Location `2A5D` |
| Device Information | `0x180A` | Manufacturer `2A29`, Model `2A24`, Firmware `2A26` |

* Indoor Bike Data carries instantaneous speed (0.01 km/h), cadence (0.5 rpm),
  resistance level and power (W).
* Cycling Power Measurement carries power plus cumulative crank and wheel
  revolutions with event times, which is how CPS conveys cadence and speed.
* Control Point accepts Request Control, Reset, Set Target Power (ERG),
  Set Target Resistance, Set Indoor Bike Simulation Parameters (grade, wind,
  Crr, Cw), Set Wheel Circumference, Start/Resume and Stop/Pause. Every write
  gets the `0x80` response indication and successful ones a Machine Status
  notification.
* The advertisement includes the FTMS Service Data (machine available, indoor
  bike type) so apps classify it as a trainer.
* Data is notified once per second.

## Hardware

Default target: **Waveshare ESP32-S3-Touch-AMOLED-1.75C** (ESP32-S3R8, 8 MB
octal PSRAM, 32 MB flash, native USB on the USB-C port). Plug it into the
laptop with a USB-C data cable; that one cable powers it, flashes it and carries
the serial console. The AMOLED display and touch screen show live values and
control power and cadence, the PWR and BOOT buttons power the board off and
toggle the screen, the board turns its screen off and powers itself off when
idle, and the AXP2101 power chip supplies the battery percentage
(see [On-board display and touch](#on-board-display-and-touch)). The IMU and
audio aren't used.

The project also builds for any classic ESP32 dev board (ESP32-WROOM-32 /
DevKitC) with the `esp32dev` environment: add `-e esp32dev` to the commands
below.

Board notes for the Waveshare:

* Serial runs over the S3's built-in USB (`ARDUINO_USB_CDC_ON_BOOT=1`), so the
  port shows up as `/dev/cu.usbmodem*` on macOS.
* Flash is configured as 16 MB (the prebuilt Arduino core doesn't address the
  upper 16 MB); plenty for this firmware.
* If an upload fails or the port disappears, hold **BOOT**, tap **PWR**/reset
  (or replug USB) while holding BOOT, release, and upload again. After flashing
  in that mode, press reset or replug to run the new firmware.

## Build and flash

Install the PlatformIO CLI if you don't have it (`brew install platformio` on
macOS, or `pipx install platformio`). Then, from this folder:

```bash
pio run                       # compile
pio run -t upload             # compile + flash (auto-detects the serial port)
pio device monitor            # open the serial console at 115200 baud
# or all at once:
pio run -t upload -t monitor
```

If upload can't find the board, pass the port explicitly, e.g.
`pio run -t upload --upload-port /dev/cu.usbmodem101`
(list ports with `pio device list`). On the native-USB S3 the serial port
re-enumerates on every reset, so the monitor may need a second to reconnect;
boot messages printed before that are lost (type `?` to see the status).

The first build downloads the ESP32 toolchain and NimBLE-Arduino 2.x; that can
take a few minutes.

This GitHub repository is the only source of truth for the firmware. Build and
flash from an up-to-date `main` (`git checkout main && git pull`) unless you are
deliberately testing a branch.

## Versions and releases

The firmware version comes from git tags: `scripts/version.py` runs before
every build and turns `git describe` into the version string, so a build of tag
`v0.2.0` reports `0.2.0`, three commits later it reports `0.2.0-3-gabc1234`,
and uncommitted changes add `-dirty`. The version is printed at boot and is the
Firmware Revision that Zwift and nRF Connect read from Device Information.

GitHub Actions (`.github/workflows/build.yml`) builds both environments on every
push to `main` and every pull request, so a change that breaks `esp32dev` shows
up as a failed check on the PR.

To cut a release, tag `main` and push the tag:

```bash
git checkout main && git pull
git tag -s v0.3.0 -m "v0.3.0"      # -s signs the tag, like the commits
git push origin v0.3.0
```

The workflow then publishes a GitHub Release with, for each board, a single
merged image plus the separate app, bootloader and partition images and their
SHA-256 sums. To flash a merged image without PlatformIO
(`pipx install esptool`):

```bash
esptool.py --chip esp32s3 --port /dev/cu.usbmodem1101 write_flash 0x0 \
  zwack-esp32-v0.3.0-waveshare_s3_amoled_175c-merged.bin
```

Use `--chip esp32` and the `esp32dev` image for a classic ESP32 board. The same
merged image can be built locally with `pio run -t mergebin`.

## Changing power, cadence and speed

Open the monitor (`pio device monitor`) and type a command followed by Enter:

| Command | Effect |
|---|---|
| `p 250` or just `250` | Set power to 250 W |
| `c 90` | Set cadence to 90 rpm |
| `s 32.5` | Set speed to 32.5 km/h |
| `e` | Toggle ERG-follow (default **on**) |
| `x` | Toggle pause: report 0 W / 0 rpm / 0 km/h, like you stopped pedalling |
| `?` | Print current status |
| `h` | Help |

Defaults at boot: 150 W, 80 rpm, 25 km/h. A status line is also printed every
10 seconds, and every Control Point command Zwift sends is logged, e.g.

```
[FTMS] Control requested -> granted
[FTMS] Sim: grade 3.50%  wind 0.000 m/s  Crr 0.0040  Cw 0.51
[FTMS] ERG target power: 200 W
```

**ERG-follow.** When Zwift is in ERG mode (structured workout) it sends a target
power. A real trainer makes you hit that power, so with ERG-follow on the
simulator reports the target instead of your `p` value. Turn it off with `e`
if you want to test what Zwift does when the rider over- or under-shoots.
Leaving ERG (free ride / sim mode, or a resistance command) goes back to the
manual power.

Grade from sim mode is logged but doesn't change the reported power; you set
the power yourself.

## On-board display and touch

On the Waveshare ESP32-S3-Touch-AMOLED-1.75C the round AMOLED screen shows the
simulator's state and lets you control it without a laptop. It has two pages:
swipe left for the cadence page and right to go back. Two dots at the bottom
show which page is up.

Main page:

* **Top:** connection status (`ADVERTISING` / `CONNECTED`), the battery
  charge in percent with a battery icon (green; orange below 30 %, red below
  15 %, cyan with a bolt while charging; `USB` when no battery is fitted), and,
  once Zwift has sent one, the ERG target power.
* **Centre:** the power being reported, in large digits: orange when it's
  following the ERG target, red when paused.
* **Below that:** cadence, grade and speed.
* **− / +** (left and right): change the manual power in 10 W steps; hold to
  repeat.
* **ERG** and **PAUSE**: toggle ERG-follow and pause, the same as `e` and `x`
  in the console.

Cadence page:

* **Centre:** the cadence you've set, in large digits (red, with `PAUSED`,
  while paused, when Zwift gets 0 rpm).
* **− / +:** move the cadence to the next multiple of 5 rpm; hold to repeat.
* **70 / 80 / 90:** set the cadence straight to that value (the one in use is
  highlighted). The same as `c 70` etc. in the console.

Buttons on the screen act when you lift your finger (− / + also repeat while
held), so a swipe that starts on a button doesn't press it.

Physical buttons:

* **Buttons:** hold **PWR** for 2 s to power off (a short PWR press turns it
  back on); a short press of **BOOT** turns the screen off and on (touch is
  ignored while it's off).

Idle screen-off and power-off:

| | Screen off after | Power off after |
|---|---|---|
| Zwift not connected, not paused | 2 min | 10 min |
| Zwift not connected, paused (**PAUSE** or `x`) | 30 s | 3 min |
| Zwift connected, paused | 2 min | never |
| Zwift connected, riding | never | never |

* Any touch, a **BOOT** or short **PWR** press, any console command (including
  a pacing script's) and Zwift connecting or disconnecting restart both timers.
* When the screen has gone dark by itself, a tap turns it back on. That tap
  only wakes it; it doesn't press the button under your finger. Zwift
  connecting also turns it back on.
* For the last 30 s before power-off the screen shows `POWERING OFF` with a
  countdown and an orange ring that drains around the edge. Tap anywhere (or
  press BOOT) to stay on.
* It powers off on USB too. Tap **PWR** to turn it back on; until then its
  serial port is gone, so tap PWR before flashing or starting a pacing script.
* Battery charging stops at 4.1 V instead of 4.2 V (about 85 to 90 % of full)
  so the battery ages more slowly while it lives on USB. The percentage may not
  reach 100.
* The times are constants at the top of `src/power.cpp`.

Burn-in protection for the AMOLED:

* While Zwift is connected the screen dims to about 25 % after a minute
  without a touch. A touch, a new ERG target, pausing or resuming brings it
  back to full brightness.
* The whole picture moves a few pixels once a minute, so nothing sits on the
  same pixels for hours.
* Buttons are rings, never solid: an active toggle (ERG, GO, a cadence
  preset) is a coloured ring with a coloured label. Parts that never change
  (`CONNECTED`, the battery, the - / + rings, the page dots) are drawn dim;
  live numbers stay bright.
* Resuming while connected (GO, `x` or Zwift) turns a paused-dark screen back
  on.

Taps go through the same command handler as the serial console, so the
console and the screen always agree. The UI is built only in the
`waveshare_s3_amoled_175c` environment (`-DZWACK_UI`, plus the GFX Library for
Arduino and SensorLib dependencies); `esp32dev` builds without it and is
unaffected.

## Pairing with Zwift

1. Flash the board and keep it powered (USB from the laptop is fine).
2. Turn off any real trainer/power meter nearby so Zwift doesn't grab it.
3. In Zwift's **Paired Devices** screen:
   * **Power Source** → select **ZwackESP32**
   * **Controllable** → select **ZwackESP32** (this enables ERG and grade feedback)
   * **Cadence** → select **ZwackESP32**
   * Speed is not needed when a power source is paired (Zwift computes speed from power).

When Zwift connects, the monitor shows `[BLE] Connected` and
`[FTMS] Control requested -> granted`. Ride, and change power with `p` to see
your avatar speed up and slow down.

Tip: to check the device without Zwift, use nRF Connect (iOS/Android/desktop):
it should list FTMS, Cycling Power and Device Information, and enabling
notifications on Indoor Bike Data shows the values ticking.

## Troubleshooting

* **Zwift doesn't see it:** make sure no phone/tablet is already connected to it,
  then reset the board. On macOS, Zwift needs Bluetooth permission in
  System Settings → Privacy & Security → Bluetooth.
* **Connected but power stays 0:** check `?` isn't showing `paused yes`.
* **ERG won't let you change power:** that's ERG-follow; type `e`.
* **Serial port gone, or the screen is dark:** the board turned its screen off
  or powered itself off after sitting idle with Zwift disconnected. Tap the
  screen, or tap **PWR** if it powered off.

## Project layout

```
platformio.ini   Waveshare S3 (default) + esp32dev environments, NimBLE dependency, monitor settings
src/main.cpp     BLE services, Control Point handling, simulation, serial console
src/ui.h, ui.cpp  On-board AMOLED display + touch UI (Waveshare env only)
src/power.h, power.cpp  PWR-button power-off, battery % and charge limit (AXP2101), BOOT screen toggle, idle screen-off and power-off (Waveshare env only)
docs/images/ui.png      Main-page image used at the top of this README
docs/images/ui-cadence.png  Cadence-page image next to it
docs/SPEC.md, DECISIONS.md   Specification and decision log
LICENSE                 MIT license
CLAUDE.md               Spec-first workflow rules for people and AI sessions
docs/FUTURE-WORK.md     Ideas not scheduled yet (build, release and repo housekeeping)
scripts/version.py      Stamps the firmware version from git tags (pre-build)
scripts/merge_bin.py    `mergebin` target: one flashable image for releases
.github/workflows/build.yml  CI build of both environments; releases on vX.Y.Z tags
.github/workflows/docs-check.yml  Fails a PR that changes code without updating SPEC/DECISIONS
.github/pull_request_template.md  Spec and docs checklist for every PR
```

Tunables (device name, notify interval, power/resistance ranges, wheel
circumference) are constants at the top of `src/main.cpp`.

## Acknowledgements

ZwackESP32 is written from scratch, so it isn't a GitHub fork of any of these
projects and contains none of their code. It owes its idea and much of its
protocol understanding to them:

* [paixaop/zwack](https://github.com/paixaop/zwack): the original Node.js BLE
  trainer simulator this project is named after and ports to the ESP32.
* [michidk/fitsim](https://github.com/michidk/fitsim): Rust/embassy FTMS + CPS
  simulator, used as a protocol reference.
* [Rafaday/ESP32-FTMS-Bike](https://github.com/Rafaday/ESP32-FTMS-Bike):
  Arduino FTMS bike, used as a protocol reference.
* [Berg0162/DirCon](https://github.com/Berg0162/DirCon): NimBLE-Arduino CPS +
  CSC + FTMS with a simulator mode, used as a protocol reference.

### AI disclosure

The firmware, the docs and the CI setup were written with Claude, an AI model
from Anthropic, through Claude Code. Christopher Bibbs directed the work, made
the design decisions (see [docs/DECISIONS.md](docs/DECISIONS.md)), and tested
it on the hardware with Zwift. GitHub has no official "written with AI" flag,
so this note is the disclosure. Most commits also show it: they are either
authored by "Claude" or carry a `Co-Authored-By: Claude` trailer, which GitHub
shows as a co-author.

The specifications themselves are the Bluetooth SIG Fitness Machine Service 1.0,
Cycling Power Service 1.1 and Device Information Service.

## License

MIT, see [LICENSE](LICENSE). Use it, change it, share it; just keep the
copyright notice.
