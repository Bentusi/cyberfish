#!/usr/bin/env fish
# 下装固件到 CYD（经 newgrp uucp 拿串口权限）
cd (dirname (status filename))/..
set -l port (test (count $argv) -gt 0; and echo $argv[1]; or echo /dev/ttyUSB0)
printf '%s\n' "pio run -t upload --upload-port $port" | newgrp uucp
