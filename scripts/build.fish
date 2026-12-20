#!/usr/bin/env fish
# 构建固件（编译，不烧录）
cd (dirname (status filename))/..
pio run $argv
