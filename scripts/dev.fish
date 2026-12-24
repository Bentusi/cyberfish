#!/usr/bin/env fish
# 一键：编译+烧录+串口验证（经 newgrp uucp 拿串口权限）
set -l dir (dirname (status filename))
printf '%s\n' "$dir/run-verify.sh $argv" | newgrp uucp
