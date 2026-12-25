# Cyberfish — 赛博霓虹描边水族箱（CYD）

[![⚡ 网页烧录 Web Flasher](https://img.shields.io/badge/⚡_网页烧录-Web_Flasher-00e5ff?style=for-the-badge&logo=espressif&logoColor=00e5ff&labelColor=0a1a2a)](https://bentusi.github.io/cyberfish/)
[![firmware v1.0](https://img.shields.io/badge/firmware-v1.0-ff00c8?style=for-the-badge&labelColor=0a1a2a)](https://bentusi.github.io/cyberfish/manifest.json)

![Cyberfish 真机画面](docs/cyberfish-live.jpg)
*真机实拍：串口导出的运行中帧画面（翻车鱼从左侧入画，水母、海带、珊瑚、海葵、鱼群同屏）*

一块 CYD 小屏幕（ESP32 触摸屏）+ 一根 USB 电源线 = 一盏**长亮的桌面霓虹海缸**：
翻车鱼、海马、水母、螃蟹在黑色深海里缓慢巡游，霓虹描边带光晕；水面浮着时钟，
连上 Wi-Fi 自动对时，点一下水面就能撒鱼食。

## 这版改了什么

相比原项目 [POWER-PILL/ASCII-Aquarium](https://github.com/POWER-PILL/ASCII-Aquarium) v2.39：

- **全部生物重画**：从 ASCII 字符升级为 cyberpunk 霓虹描边矢量——细线芯 + 晕光 + 伪 3D 后层，
  青/品红/紫外/酸绿撞色，动画整体放慢调柔。
- **新访客：翻车鱼（Mola mola）**——横长银青身体、上下两片后掠高帆鳍、皱褶尾板。
- **中文界面**：设置、生物、时钟、网络等全部面板支持中英切换。
- **网页烧录**：打开浏览器就能刷固件，不用装任何开发环境。
- 原功能全保留：触摸设置、Wi-Fi/NTP 时钟、SD 卡截图、背光/氛围灯、自动喂食、
  访客调度、克苏鲁彩蛋。

## 快速上手（三步）

1. 用**桌面版 Chrome 或 Edge** 打开烧录页（点上方 ⚡ 徽章，或访问
   `https://bentusi.github.io/cyberfish/`）。iPhone / Safari / Firefox 不支持。
2. 用 USB 数据线把 CYD 插到电脑，点页面上的烧录按钮并选择串口。
   若一直连不上：按住板上 **BOOT** 键同时插线，刷完按 **RST** 复位。
3. 等待约一分钟，刷完即开缸。

## 日常怎么玩

- **点屏幕任意一角**打开隐藏工具条：`R` 重新造缸，`L/M/C/U/J/Q` 手动召唤
  叶海龙 / 翻车鱼 / 螃蟹 / Cthulhu / 水母 / 鱿鱼，顶排 `D/B/P/W/S` 为调试 / 背光 / 截图 / 网络 / 设置。
- **Settings → Network**：连 Wi-Fi，时钟自动 NTP 对时（可选 24h、时区、样式、颜色）。
- **Settings → Tank / Reef**：鱼群数量、霓虹晕光档位、背光与氛围灯、作息定时、海葵摆速、珊瑚尺寸。
- **点水面撒食**（或开自动喂食），鱼群会散开抢食。
- 插 SD 卡可按 **P** 截图存 BMP。

> 注意：上游仓库未附带开源许可证（GitHub API `license: None`）。本衍生仅供个人使用，
> 再分发前需与原作者 POWER-PILL 确认授权。

## 硬件

- **单固件自动识别双板**（`pio run` 一个环境通吃，开机读 RDDID 判别）：
  - ESP32-2432S028R 老板：ILI9341，RDDID 命中 → 原路径不动。
  - ESP32-2432S028（无 R，TPM408-2.8 屏）：丝印标 ILI9341，实为 ST7789 行为（RDDID 读回 0/垃圾）。
    检测失败即运行时补发 ST7789 电源/γ 序列 + MADCTL 0x60（Flip 开=0xA0）+ 关反色，
    两板均已实机验证。日志一行 `AQ panel RDDID=.. mode=..` 可核对判定。
- 其他板型分支（ST7796U35）代码保留但未验证。

## 网页烧录实现说明（开发者）

`flasher/` 目录 + `.github/workflows/flasher.yml`：推送到 master 后 CI 自动编译，
`pio run -t mergebin` 生成 4MB 整片 factory 镜像与 ESP Web Tools manifest，
再把 `flasher/` 发布到 GitHub Pages。需在仓库 Settings → Pages 把 Source 选为
**GitHub Actions**。页面仅支持 Chrome / Edge / Opera（Web Serial），iOS 不可用；
CYD 部分批次无自动复位电路，握手失败时按住 BOOT 插 USB 再烧。
本地预览：`pio run -t mergebin && python3 -m http.server -d flasher 8080`
（localhost 视为安全上下文，Web Serial 可用）。
发版时同步 `platformio.ini` 的 `cyberfish_version`（manifest 展示用）。

## 构建 / 烧录 / 自动验证

```sh
pio run                                   # 编译
pio run -t upload --upload-port /dev/ttyUSB0   # 烧录
scripts/dev.fish                          # 编译+烧录+串口断言一条龙
```

`scripts/verify.py`（经 `scripts/run-verify.sh` 以 `newgrp uucp` 提权串口）自动完成：
编译 → 烧录 → DTR/RTS 复位 → 采集 15s 串口 → 断言：

- `AQ boot ok`（setup 完成）
- ≥2 条 `AQ beat fps=.. fish=..`（每 5s 心跳，渲染循环存活）
- fps > 3（无卡死）；复位标记 ≤1（无 reboot loop）；无 Guru Meditation/panic

常用旗标：`--skip-build`、`--skip-upload`、`--manual-reset`（无自动复位电路的板子）。

调试彩蛋：串口发一个 `K`，固件会把当前 320×240 画布按 RGB565（大端）原样回吐
（`AQSHOT 320 240 16 … AQSHOT END`），PC 端可直接转存为真机截图。

## 渲染架构

- 逻辑与渲染解耦：`updateFish` 等 boids 逻辑全部沿用原项目（px/s、dt 驱动）。
- 描边生物在 `drawSceneLayers` 的 16bit sprite 画布上直接以 `drawLine`/`drawCircle` 三层
  （外晕/芯线/高光）绘制；`neon_render.h`（渲染器）、`neon_geometry.h`（顶点表，flash 常量）、
  `neon_palette.h`（RGB565 撞色表）。
- 假 3D：身体主轮廓 + 平移 (+3,+2) 的暗色后层；深度亮度沿用原三档 `depthBrightness`。
- 生态编排（上电随机）：boids 同种群游；默认 24 条 = 一群 5-8 条同种小鱼 + 其余鱼种各
  1-2（Settings 里调过数量则以你的存档为准）；常驻 1 水母、2 海马、1 螃蟹（到边回身，
  不出缸）。鱼群沿椭圆巡游路线绕缸缓巡（约 1 分钟/圈量级），受食时优先脱离队形。
- 缸底地形：上电随机生成起伏沙床（三重正弦叠加+平滑）、7 块内半环多边形岩石（带受光棱）、
  28 颗砂砾；珊瑚（4-6 株，分形树/扇形/管束/鹿角四型，高处地势配更高株型）与海葵（2-3 丛，
  双层触手）按地形高度扎根、槽位抖动布局互不重叠；螃蟹贴地势爬行。Settings→Reef 页
  作用于海葵摆速/珊瑚尺寸。
- 食物：默认实心圆团（带高光点），随被啄次数缩小。
- 叶海龙：轮廓改为从参考线稿骨架提取的 625 段折线表（neon_geometry.h，含全部
  条纹叶瓣与触须），宝石红描边，尾权摆动/起伏沿用原动画，眼珠单独高亮。
- 水母：8 条长短不一的渐变色触须（22-52px）+ 双壳线框钟罩 + 2 条淡紫口腕。
- 翻车鱼（Mola mola）：轮廓改为从参考素描提取的四段曲线表（neon_geometry.h：
  体弧/背帆/臀帆/尾板带，另含扇形胸鳍与眼位）——钝额喙口、高尖三角帆带鳍条、
  程序化扇贝皱褶尾板、体侧闪烁斑点；背/臀帆随 rock 摆动，尾板随 pulse 抖动。
- 抢食：食物以下沉速度 1/10 缓漂；鱼群围食切向 darting，每颗被啄 10 次（300ms 冷却、
  星形随余量缩小、啄击瞬间闪光）后消失。
- 气泡：半径 1.0-5.5px 随机（大泡上浮快、小泡摆动大），双层霓虹圆环。
- 游动波：顶点 y 偏移 `sin(t·2.6 + phase + x·0.55)`，尾部权重、头部静止。
- Neon Glow 三档（Off/Lite/Full）在 Settings → Tank 页调节，存 Preferences(`cyberfish`)；
  帧率连续低于 12fps 时自动降一档并在串口打印 `AQ glow auto -> ..`。
