#!/usr/bin/env python3
"""Cyberfish 自动验证：编译 -> 烧录 -> 复位 -> 抓串口 -> 断言启动与心跳。

用 PlatformIO 自带 python 运行（含 pyserial）：
  /home/wei/.local/share/uv/tools/platformio/bin/python scripts/verify.py
"""
import argparse
import os
import re
import subprocess
import sys
import time

try:
    import serial
except ImportError:
    print("need pyserial; run with PlatformIO's python interpreter", file=sys.stderr)
    sys.exit(2)

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

FAIL_BOOT, FAIL_HEARTBEAT, FAIL_PANIC, FAIL_REBOOT = 3, 4, 5, 6


def run_step(desc, argv):
    print(f"== {desc}: {' '.join(argv)}")
    p = subprocess.run(argv, cwd=ROOT, capture_output=True, text=True)
    out = p.stdout + p.stderr
    if p.returncode != 0:
        print(out[-4000:])
        print(f"!! {desc} FAILED (rc={p.returncode})", file=sys.stderr)
        sys.exit(1)
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", default="/dev/ttyUSB0")
    ap.add_argument("-e", "--environment", default=None)
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--seconds", type=int, default=15)
    ap.add_argument("--skip-build", action="store_true")
    ap.add_argument("--skip-upload", action="store_true")
    ap.add_argument("--manual-reset", action="store_true",
                    help="board has no auto-reset circuit; press RST when prompted")
    args = ap.parse_args()

    if not args.skip_build:
        print(run_step("build", ["pio", "run"] + (["-e", args.environment] if args.environment else []))[-600:])
    if not args.skip_upload:
        run_step("upload", ["pio", "run"] + (["-e", args.environment] if args.environment else []) + ["-t", "upload", "--upload-port", args.port])

    time.sleep(1.0)
    ser = serial.Serial(args.port, args.baud, timeout=0.2)
    if args.manual_reset:
        input(">> 现在按一下板卡 RST 键，然后回车开始采集 ... ")
    else:
        # classic ESP32 auto-reset: pulse RTS (EN) while DTR (GPIO0) stays low
        ser.dtr = False
        ser.rts = True
        time.sleep(0.15)
        ser.rts = False
    ser.reset_input_buffer()

    deadline = time.time() + args.seconds
    buf = ""
    while time.time() < deadline:
        buf += ser.read(ser.in_waiting or 1).decode(errors="replace")
    ser.close()

    print("-" * 60)
    print(buf.strip() or "(empty — no serial output)")
    print("-" * 60)

    errors = []
    if "AQ boot ok" not in buf:
        errors.append((FAIL_BOOT, "missing 'AQ boot ok'"))
    beats = re.findall(r"AQ beat fps=([\d.]+)", buf)
    if len(beats) < 2:
        errors.append((FAIL_HEARTBEAT, f"only {len(beats)} heartbeat(s), expected >=2"))
    elif max(float(b) for b in beats) <= 3.0:
        errors.append((FAIL_HEARTBEAT, f"fps too low: {beats}"))
    resets = len(re.findall(r"rst:|ESP-ROM", buf))
    if resets > 1:
        errors.append((FAIL_REBOOT, f"possible boot loop, reset markers={resets}"))
    panic = re.search(r"Guru Meditation|abort\(\)|Backtrace|Rebooting", buf)
    if panic:
        errors.append((FAIL_PANIC, f"panic marker found: {panic.group(0)}"))

    if errors:
        for code, msg in errors:
            print(f"FAIL[{code}]: {msg}", file=sys.stderr)
        sys.exit(errors[0][0])

    print(f"PASS: boot ok, {len(beats)} beats, fps={beats}, reset markers={resets}")


if __name__ == "__main__":
    main()
