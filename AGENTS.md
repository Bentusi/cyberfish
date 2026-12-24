# AGENTS.md

This file provides guidance to the AI agent when working with code in this repository.

## 项目性质

CYD 板（ESP32-2432S028R，ILI9341 320x240 + XPT2046 触摸）的赛博霓虹矢量水族箱固件，
fork 自 POWER-PILL/ASCII-Aquarium v2.39（上游无 LICENSE，保持 README 署名，勿再分发）。

## 构建 / 烧录 / 验证

- 编译：`pio run` 单环境 `cyd` 通吃两块板：开机 `detectAndFixPanel()` 读 RDDID，非 ILI9341 即按
  TPM408/ST7789 屏运行时补发电源/γ + MADCTL 0x60/0xA0(Flip) + 关反色（`applyDisplayOrientation` 内）。
  勿改回按编译宏分环境的方案：PlatformIO 6.2 的 extends+${} 宏合并顺序不可靠，颜色/引脚会翻车。
- 烧录+自动验证（首选）：`scripts/dev.fish` —— 当前会话进程常缺 `uucp` 组，脚本内部用
  `newgrp uucp` 提权打开 `/dev/ttyUSB0`；不要直接 `pio run -t upload`（会 Permission denied）。
- `scripts/verify.py` 断言：`AQ boot ok` + ≥2 条 `AQ beat fps=..` + 无 reboot/panic。
  必须用 PlatformIO 自带 python 运行（自带 pyserial）：
  `/home/wei/.local/share/uv/tools/platformio/bin/python`。
- 屏幕画面无法自动验证；视觉改动只能靠串口心跳 + 用户目检。

## 固件架构（关键约束）

- 主体是单文件 `src/cyberfish.cpp`（~8000 行，由 .ino 移植）。**不要改回 .ino**：
  PlatformIO 的 .ino 原型生成对本文件会崩。
- 文件头部有 `// ==== auto-generated forward declarations ====` 标记块（~360 条原型）。
  新增顶层函数若在定义前被调用，必须把原型加进该块；新增类型被原型块签名引用时，
  类型定义要移到块之前。
- TFT_eSPI 不走库的 User_Setup.h，全部引脚/字体宏在 `platformio.ini` 的 `build_flags`
  （`-DUSER_SETUP_LOADED`）；改显示配置要改那里。
- 所有绘制发生在 16bit `TFT_eSprite canvas` 上，一次 `pushSprite` 提交；不要新增 sprite
  双缓冲（RAM 已紧张）。生物顶点表用 `const` 数组进 flash（`src/neon_geometry.h`）。
- 函数名有历史包袱：`drawSnail` 实际画螃蟹、`drawSeaweed` 实际画地形+珊瑚+海葵+海带、
  `snail` 全局即螃蟹——按语义注释为准，勿按名字推断。
- 海马/鱼等小尺寸生物强制晕光 ≤ Lite（见 drawSeahorseOne 顶部），加描边细节前先想会不会糊。
- Preferences 命名空间 `cyberfish`，`ver>=16` 版本闸控旧存档迁移。
- 上电/每 5 分钟/HUD R 按钮都会 `initReef()+respawnFishPopulation()+initResidents()`
  全量随机重置；随机必须走 `reefRand01()` LCG 种子，保证同帧稳定不闪烁。
