# PlatformIO pre-build script: stamps the firmware version from git.
#
# The version comes from the nearest release tag (vMAJOR.MINOR.PATCH):
#   on a tag            -> 0.2.0
#   commits after a tag -> 0.2.0-3-gabc1234
#   uncommitted changes -> ...-dirty
#   no tag or no git    -> 0.0.0-dev[+gabc1234]
# Set ZWACK_VERSION in the environment to override it.
# The value becomes the ZWACK_VERSION macro, used by FIRMWARE_VERSION in
# src/main.cpp (boot banner and the BLE Device Information firmware revision).

import os
import subprocess

Import("env")  # noqa: F821  (provided by PlatformIO/SCons)


def git_version(project_dir):
    try:
        out = subprocess.check_output(
            ["git", "describe", "--tags", "--always", "--dirty", "--match", "v[0-9]*"],
            cwd=project_dir,
            stderr=subprocess.DEVNULL,
            text=True,
        ).strip()
    except (OSError, subprocess.CalledProcessError):
        return "0.0.0-dev"
    if out.startswith("v"):
        return out[1:]
    return "0.0.0-dev+g" + out  # no release tag reachable yet


version = os.environ.get("ZWACK_VERSION") or git_version(env.subst("$PROJECT_DIR"))  # noqa: F821
print("ZwackESP32 firmware version: " + version)
env.Append(CPPDEFINES=[("ZWACK_VERSION", env.StringifyMacro(version))])  # noqa: F821
