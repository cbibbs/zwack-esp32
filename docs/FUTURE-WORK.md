# Future work ideas

Ideas from the 2026-12-11 DevOps review that aren't scheduled. None of these is
needed for the simulator to work. When one is picked up, log the outcome in
[DECISIONS.md](DECISIONS.md) and remove it from here.

Done from the same review: CI build of both environments (D-035), firmware
versioning from git tags (D-036) and tagged releases (D-037), the repo as the
single source of truth (D-038), and branch cleanup (D-039).

## Build reproducibility

- **Pin the platform and every library to exact versions.** `platformio.ini`
  says `platform = espressif32` with no version, and the libraries use `^`
  ranges, so a new upstream release can silently change the toolchain or a
  library API. That has happened once: XPowersLib 0.3.3 dropped
  `fuelGaugeControl` (commit e378663). The set built and verified on the board
  on 2026-12-11 is `espressif32@9.0.0`, `h2zero/NimBLE-Arduino@2.6.0`,
  `moononournation/GFX Library for Arduino@1.7.0`, `lewisxhe/SensorLib@0.3.4`
  and `lewisxhe/XPowersLib@0.3.3`. PlatformIO has no lockfile, so exact pins are
  the lockfile. Supersede D-004, which says "pin" but uses a range.
- **Upgrade on purpose.** Every few months run `pio pkg outdated`, bump the
  pins, let CI build both environments, flash and ride-test, then log a D-xxx
  row. Dependabot doesn't read `platformio.ini`, so there are no automatic
  update PRs.
- **Pin the GitHub Actions to commit SHAs** instead of `@v4`/`@v5` tags, so a
  moved tag can't change what runs in CI.

## CI extras

- Print `pio run -t size` in CI so flash and RAM growth show in the log (D-027
  tracks the ~10% flash use by hand).
- Clean up the build warnings, then treat warnings in `src/` as errors. The
  first CI run showed: `CORE_DEBUG_LEVEL` redefined (the platform already sets
  it, so `-DCORE_DEBUG_LEVEL=1` in `platformio.ini` clashes; use
  `build_unflags` or drop it) and `NimBLEService::start()` deprecated in
  NimBLE 2.6 (`src/main.cpp`, three calls that now do nothing).
- Move the workflow to the Node 24 releases of the GitHub actions
  (`checkout`, `setup-python`, `cache`, `upload-artifact`,
  `download-artifact`); runners already warn that Node 20 is deprecated.

## Repository settings

- **Stricter branch protection.** `main` blocks force-push and deletion and
  requires the Build checks (D-046). Requiring signed commits or reviews was
  left out: cloud-session commits are unsigned and the repo has one person.
- **One merge style.** PRs 1 to 3 used merge commits. Squash merges would give
  one commit per feature on `main`, which reads well in release notes. Either is
  fine; pick one.
- **A changelog.** Release notes are generated from PR titles today; a short
  `CHANGELOG.md` could add a line per version if that isn't enough.

## OTA updates: not recommended for now

The board is always on a USB-C cable to the Mac and flashes without pressing
BOOT, and D-025 rules out Wi-Fi. Wi-Fi OTA would add a network listener and
credentials for no practical gain. BLE OTA would add a writable firmware
characteristic to a device that nearby phones can connect to. The 16 MB
partition table (`default_16MB.csv`) already has two app slots, so OTA stays
possible later without repartitioning. If it comes back, record the decision.

## Runtime device name (D-041)

Christopher wants the BLE device name changeable at runtime, once everything
else is settled. A likely shape: a serial command (for example `n MyTrainer`)
that saves the name to NVS (`Preferences`) and restarts advertising, with
"ZwackESP32" as the default. The name must fit the primary advertisement:
flags, the 16-bit UUID list and the FTMS service data use 16 bytes, leaving
room for a name of up to 13 characters before it would need to move to the
scan response.

## Changeable idle timeouts (D-049)

The idle screen-off and power-off times (SPEC 6.1) are compile-time
constants, which Christopher chose "for now" on 2026-12-15. If they need
changing without a rebuild, the likely shape is a serial command that saves
them to NVS (`Preferences`), in line with D-025 (serial and touch only). A
settings screen would need a mockup first.

## Documentation fixes

- README "Build and flash": lead with `pipx install platformio` (brew was
  blocked on the Mac) and say which PlatformIO version CI uses.
- README upload example shows `/dev/cu.usbmodem101`; the board enumerates as
  `/dev/cu.usbmodem1101`.
- DECISIONS D-021 is still "Proposed" although it's implemented.
