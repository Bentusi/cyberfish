#!/usr/bin/env fish
# 一键：编译+烧录+串口验证（经 newgrp uucp 拿串口权限）
printf '%s\n' (dirname (status filename))/run-verify.sh | newgrp uucp
