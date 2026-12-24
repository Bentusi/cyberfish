# PlatformIO post script: adds the `mergebin` target.
# Merges bootloader/partitions/boot_app0/firmware into a single factory image
# and regenerates the ESP Web Tools manifest for the web flasher (flasher/).
import json
import os

Import("env")

PROJECT_DIR = env.subst("$PROJECT_DIR")
BUILD_DIR = env.subst("$BUILD_DIR")
FIRMWARE_DIR = os.path.join(PROJECT_DIR, "flasher", "firmware")
MANIFEST_PATH = os.path.join(PROJECT_DIR, "flasher", "manifest.json")
MERGED_NAME = "cyberfish.factory.bin"


def _mergebin_action(source, target, env):
    platform = env.PioPlatform()
    fw_pkg = platform.get_package_dir("framework-arduinoespressif32")
    esptool_pkg = platform.get_package_dir("tool-esptoolpy")
    boot_app0 = os.path.join(fw_pkg, "tools", "partitions", "boot_app0.bin")
    esptool = os.path.join(esptool_pkg, "esptool.py")

    parts = [
        (0x1000, os.path.join(BUILD_DIR, "bootloader.bin")),
        (0x8000, os.path.join(BUILD_DIR, "partitions.bin")),
        (0xE000, boot_app0),
        (0x10000, os.path.join(BUILD_DIR, "firmware.bin")),
    ]
    for _, path in parts:
        if not os.path.isfile(path):
            raise SystemExit("missing build artifact: %s (run `pio run` first)" % path)

    os.makedirs(FIRMWARE_DIR, exist_ok=True)
    merged = os.path.join(FIRMWARE_DIR, MERGED_NAME)
    cmd = '"$PYTHONEXE" "%s" --chip esp32 merge_bin -o "%s" ' \
          "--flash_mode dio --flash_freq 40m --flash_size 4MB " % (esptool, merged)
    cmd += " ".join("0x%x \"%s\"" % (off, path) for off, path in parts)
    env.Execute(cmd)

    version = env.GetProjectOption("cyberfish_version", "0.0.0")
    manifest = {
        "$schema": "https://esphome.github.io/esp-web-tools/manifest.schema.json",
        "name": "Cyberfish",
        "version": version,
        "new_install_prompt_erase": True,
        "new_install_improv_wait_time": 0,
        "builds": [
            {
                "chipFamily": "ESP32",
                "parts": [{"path": "firmware/" + MERGED_NAME, "offset": 0}],
            }
        ],
    }
    with open(MANIFEST_PATH, "w", encoding="utf-8") as fh:
        json.dump(manifest, fh, indent=2, ensure_ascii=False)
        fh.write("\n")
    print("mergebin: wrote %s and %s" % (merged, MANIFEST_PATH))


env.AddCustomTarget(
    name="mergebin",
    dependencies=[
        "$BUILD_DIR/bootloader.bin",
        "$BUILD_DIR/partitions.bin",
        "$BUILD_DIR/firmware.bin",
    ],
    actions=[_mergebin_action],
    title="Merge flash image for the web flasher",
    description="flasher/firmware/cyberfish.factory.bin + flasher/manifest.json",
)
