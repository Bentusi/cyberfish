# Cyberfish — 赛博霓虹描边水族箱（CYD）

基于 [POWER-PILL/ASCII-Aquarium](https://github.com/POWER-PILL/ASCII-Aquarium) v2.39 的衍生项目：
保留全部系统功能（触摸设置、Wi-Fi/NTP 时钟、SD 截图、HUD、背光/环境灯、喂食、访客调度、
Cthulhu 彩蛋），把所有生物从 ASCII 字符重绘为 **cyberpunk 伪3D霓虹描边矢量艺术**——
细线芯 + 偏移晕光 + 后层错位轮廓，青/品红/紫外/酸绿撞色配对，动画整体调慢调柔（空灵、缓慢、优雅）。

> 注意：上游仓库未附带开源许可证（GitHub API `license: None`）。本衍生仅供个人使用，
> 再分发前需与原作者 POWER-PILL 确认授权。

## 硬件

- ESP32-2432S028R "Cheap Yellow Display"（ILI9341 320x240 + XPT2046 触摸，CH340 USB 串口）
- 其他板型分支（ST7796U35）代码保留但未验证。

## 网页烧录（GitHub Pages）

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
- 海马：整体轮廓表重绘（马头冠+管状吻+拱背+鼓腹+内卷尾一条闭合剪影线），配体环刻线、
  三叶拍动背鳍、胸鳍与双眼冠刺，随深度加权摆动。
- 水母：8 条长短不一的渐变色触须（22-52px）+ 双壳线框钟罩 + 2 条淡紫口腕。
- 翻车鱼（Mola mola）：21.5×14.5 横长银青椭圆体（后缘垂直截平）+ 上下两片后掠鲨式高帆鳍
  （顶点高出体缘约 17px，带 3 根鳍条、随 rock 摆动）+ 11 点波浪皱褶尾板（clavus）+
  喙状小口、高位小眼、鳃裂、胸鳍与闪烁色斑。
- 抢食：食物以下沉速度 1/10 缓漂；鱼群围食切向 darting，每颗被啄 10 次（300ms 冷却、
  星形随余量缩小、啄击瞬间闪光）后消失。
- 气泡：半径 1.0-5.5px 随机（大泡上浮快、小泡摆动大），双层霓虹圆环。
- 游动波：顶点 y 偏移 `sin(t·2.6 + phase + x·0.55)`，尾部权重、头部静止。
- Neon Glow 三档（Off/Lite/Full）在 Settings → Tank 页调节，存 Preferences(`cyberfish`)；
  帧率连续低于 12fps 时自动降一档并在串口打印 `AQ glow auto -> ..`。

## HUD 快捷测试

屏内隐藏 HUD 按钮（点四角区域打开）：L（叶海龙）/M（翻车鱼）/C（螃蟹）/U（Cthulhu）/J（水母）/Q（鱿鱼）
可手动生成各类访客，方便肉眼检查矢量造型；顶排 D/B/P/W/S 为调试/背光/截图/网络/设置；
SD 截图（BMP）可导出帧画面。
