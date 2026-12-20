#!/bin/sh
# 在 uucp 组内运行验证流水线（当前登录会话未含 uucp 时的桥接）
cd "$(dirname "$0")/.." || exit 2
/home/wei/.local/share/uv/tools/platformio/bin/python scripts/verify.py "$@"
rc=$?
echo "verify exit=$rc"
exit $rc
