# PlatformIO post script: adds a `mergebin` target that writes
# .pio/build/<env>/firmware-merged.bin, a single image containing the
# bootloader, partition table, boot_app0 and the app. Flash it at offset 0x0
# with esptool, no PlatformIO needed (see README, "Releases").
#
#   pio run -e <env> -t mergebin

Import("env")  # noqa: F821  (provided by PlatformIO/SCons)


def merge_bin(source, target, env):
    # FLASH_EXTRA_IMAGES holds (offset, path) pairs for bootloader,
    # partitions and boot_app0; the app goes at ESP32_APP_OFFSET.
    images = env.Flatten(env.get("FLASH_EXTRA_IMAGES", [])) + [
        "$ESP32_APP_OFFSET",
        "$BUILD_DIR/${PROGNAME}.bin",
    ]
    # $OBJCOPY is esptool on the espressif32 platform: a Python script in
    # older tool-esptool packages, a native executable in newer ones.
    esptool = env.subst("$OBJCOPY")
    runner = ["$PYTHONEXE"] if esptool.endswith(".py") else []
    cmd = runner + [
        esptool,
        "--chip",
        env.BoardConfig().get("build.mcu"),
        "merge_bin",
        "-o",
        "$BUILD_DIR/${PROGNAME}-merged.bin",
    ] + images
    if env.Execute(" ".join('"%s"' % env.subst(str(c)) for c in cmd)):
        env.Exit(1)  # fail the build, not just print the error


env.AddCustomTarget(  # noqa: F821
    name="mergebin",
    dependencies="$BUILD_DIR/${PROGNAME}.bin",
    actions=merge_bin,
    title="Merge bin",
    description="Write a single flashable image (firmware-merged.bin)",
)
