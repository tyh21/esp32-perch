# esp32-perch｜ESP32 鸟叫合成器

> 用一块微雪 ESP32-S3 开发板，实时合成 **2423 种鸟叫**。
> 不直接播放录音，而是根据鸟类鸣管物理模型生成声音，并配有完整中文界面。

[观看 Demo](#demo-演示) · [功能亮点](#功能亮点) · [工作原理](#工作原理) · [快速开始](#快速开始) · [构建与验证](#构建与验证)

## Demo 演示

[![esp32-perch 实机演示](docs/demo-poster.jpg)](docs/demo.mp4)

**[点击封面观看 Demo（约 14 秒，含声音）](docs/demo.mp4)**

视频展示了设备实时合成鸟叫、中文界面和触摸操作。演示声音来自设备实时合成，不是预置的鸟叫录音。

## 功能亮点

- **2423 种鸟类**：包含 12724 个音节和 2442 首鸣唱，全部鸟名已中文化。
- **群鸟合唱与单鸟模式**：开局自动轮换多种鸟类，也可以逐个选择想听的品种。
- **自动轮播**：每种鸟鸣至少停留 1 分钟，到点后等这一轮唱完再切下一种。
- **断点续播**：播放位置记在 NVS 里，重新上电从上次那一只继续，不必从头逛。
- **定时播放**：RTC + SNTP 对时，每天两个时段（例如 07:00 和 18:00）自动开始唱、唱够时长自动停。
- **屏幕设定时**：3.5B 长按屏幕打开设置页，不连电脑就能改开始时间与时长。
- **合唱 / 独奏**：单鸟位置支持四只鸟相互应答，或一只鸟连续鸣唱。
- **中文界面**：标题、鸟名、音量、模式、暂停及关机提示均为简体中文。
- **动态可视化**：星图轨迹随鸣叫包络变化，镜头跟随当前发声的鸟。
- **本地合成**：声音不依赖网络，设备中不存放鸟叫音频样本。
- **中文烧录页**：通过 Web Serial 安装固件，自动识别目标开发板。
- **自动关机**：暂停约 60 秒后关闭音频、屏幕和电源。

## 工作原理

Lyrebird 不是一台录音播放器，而是一台物理建模合成器。

1. 上游项目分析真实鸟叫，提取音高、时长、起音、声音强弱变化、颤音等参数。
2. 原始录音只用于分析，不作为音频样本打包进设备。
3. ESP32 使用 **Mindlin–Laje 鸟类鸣管振荡器**和音高跟踪声道模型，实时计算每一个音符。
4. 调度器按照不同鸟类的鸣叫序列组织合唱、应答和独奏，并为每只鸟加入细微的音高、节奏和响度差异。

设备中的 TF 卡用于存放**中文字体及其许可证**，不用于存放鸟叫音频。

本项目移植自 [sha5b/M5Stack-Lyrebird](https://github.com/sha5b/M5Stack-Lyrebird)，
上游基线为 `9e213a6a8a26f7b67444b732f2d28b52a0f24a46`。本仓库针对
**Waveshare ESP32-S3-Touch-AMOLED-2.16** 重新适配显示、触摸、音频和电源驱动，
不包含 M5Stack Fire、CoreS3 或 M5Unified。

## 硬件

| 部件 | 型号 / 参数 |
| --- | --- |
| 主控 | ESP32-S3R8，240 MHz，8 MB 八线 PSRAM，16 MB 闪存 |
| 屏幕 | 2.16 英寸 CO5300 AMOLED，480 × 480，QSPI |
| 触摸 | CST9220 电容触摸，I²C |
| 音频 | ES8311 编解码器与扬声器功放，I²S / I²C |
| 电源 | AXP2101 电源管理 |
| 存储 | TF 卡，保存中文字体及许可证 |

TF 使用 SPI2（SCK 2、MISO 3、MOSI 1、CS 41），AMOLED 使用 SPI3。

## 已支持的开发板

同一份源码通过 PlatformIO 的 env 切换板型，引脚与能力差异集中在
`include/board_config.h` 的一份编译分支里。

| env | 开发板 | 屏幕 | 触摸 | 存储 |
| --- | --- | --- | --- | --- |
| `waveshare-amoled-2-16` | ESP32-S3-Touch-AMOLED-2.16 | CO5300 480×480 QSPI | CST9220 | TF，SPI2 |
| `waveshare-lcd-1-85c` | ESP32-S3-Touch-LCD-1.85C | ST77916 360×360 QSPI | CST816 | SDMMC 1-bit |
| `waveshare-lcd-3-5b` | ESP32-S3-Touch-LCD-3.5B | AXS15231B 480×320 QSPI | AXS15231B（双点） | SDMMC 1-bit |
| `waveshare-rlcd-4-2` | ESP32-S3-RLCD-4.2 | ST7305 400×300 单色 SPI | 无（KEY / BOOT 键） | 无（未接线） |
| `handheld-14h` | ESP32-S3 手持板 14-handheld | ST7789 320×240 SPI | FT5x06（双点） | SDMMC 1-bit |

### ESP32-S3-RLCD-4.2

| 部件 | 型号 / 参数 |
| --- | --- |
| 屏幕 | 4.2 吋全反射式单色屏（Sitronix ST7305），300×400 原生、横向 400×300，1 bpp 黑白，**没有背光**，靠环境光成像 |
| 触摸 | 无（触摸版另有 CST836U，本工程未启用） |
| 音频 | ES8311 编解码器 + ES7210 双麦，I²S，功放使能 46 |
| 电源 | 无 PMIC（18650 由分立电路管理） |
| 按键 | 板载 KEY（GPIO18）与 BOOT（GPIO0） |

**显示方案：整屏 RGB565 画布 + 抖动压成 1 bpp 后整帧推送。**
这块屏只有黑白两级，控制器也不是常见的那几款：GRAM 按 12 像素一个列单位、
2 行一个行单位组织，写进去的字节是「2 列 × 4 行 8 个像素压成 1 字节」的特殊排布，
和 `draw16bitRGBBitmap` 的 RGB565 完全不是一回事。

驱动 `src/st7305_panel.cpp` 照抄厂商固件（`10_FactoryProgram` 的 `display_bsp.cpp`
与同名 BSP 工程）的初始化命令表、复位时序和整帧写入方式；UI 仍然画在 PSRAM 的
400×300 RGB565 整屏画布上，推屏前再用 8×8 Bayer 有序抖动压成 1 bit，
按厂商排布打包成 15000 字节，一次 `0x2C` 写完。

| 引脚 | 功能 |
| --- | --- |
| GPIO11 / GPIO12 | SCK / MOSI（SPI，5 MHz） |
| GPIO5 | D/C（低=命令，高=数据） |
| GPIO40 | CS |
| GPIO41 | RST（50 ms 高 → 20 ms 低 → 50 ms 高） |
| GPIO6 | TE（本工程未使用） |

| 区域 | 内容 |
| --- | --- |
| y 0–76 | 鸟名（size 3）+ 右上角音量百分比，第二行左侧槽位/状态、右侧声音数/DSP |
| y 76–82 | 通栏音量条 |
| y 86–224 | 星图带（388×138） |
| y 232–300 | 三格卡片条（上一只 / 无触摸 / 下一只），68 px |

**这块屏的界面只用纯黑/纯白。** 1 bpp 面板没有中间灰，原来的深蓝灰表头
（`0x18E3`）会被有序抖动打散成点阵，看着像坏屏，所以这块板单独一套配色：
背景压黑、文字/线条/星点亮起。星图那种"暗背景 + 稀疏亮点"正好是单色屏
最合适的观感。

**中文字体不在固件里。** `NotoSansSC.ttf` 有 17.7 MB，而 app 分区只有 3 MB，
塞不进去。板载 microSD 走 SDMMC（CLK 38 / CMD 21 / D0 39），把
`assets/fonts/NotoSansSC.ttf` 拷到卡根目录，开机会自动加载；没放字体时界面
退回英文标签（串口心跳里的 `font=0`）。

按键只有两个，所以操作方式也跟着变：

| 按键 | 作用 |
| --- | --- |
| KEY（GPIO18）短按 | 上一只鸟 |
| KEY（GPIO18）长按 | 减音量 |
| BOOT（GPIO0）短按 | 下一只鸟 |
| BOOT（GPIO0）长按 | 增音量 |

触摸版的第三个热区（模式 / 暂停）在这块板上没有物理键，模式切换暂时只能用串口
`sched` / `settings` 命令。屏幕没有背光，所以「亮度」不可调，界面里的音量条与
背光无关。

### ESP32-S3-Touch-LCD-3.5B

| 部件 | 型号 / 参数 |
| --- | --- |
| 屏幕 | AXS15231B，原生 320×480，控制器固定 rotation 0，UI 在 320×480 PSRAM 整屏画布上合成后整帧推送，32 MHz QSPI（SPI2） |
| 触摸 | AXS15231B 触控（I²C 0x3B），最多同时上报两点 |
| 音频 | ES8311 编解码器，I²S，板载无独立功放使能脚 |
| 电源 | AXP2101 |
| 扩展 | TCA9554 IO 扩展（EXIO1 承担屏幕与触摸复位），SD 卡走 SDMMC |

屏幕背光由 LEDC 提供 PWM 调光（5 kHz、10 位）。复位序列按官方固件只驱动
TCA9554 的 EXIO1，不触碰其余引脚，避免把用途未知的 EXIO0 拉低。

上电顺序必须是 AXP2101 先建立 ALDO1（3.3 V，供屏幕与触摸）→ TCA9554 发复位
→ 面板初始化；顺序颠倒会出现背光亮但无图像。

**显示方案：控制器 rot0 + 竖屏 + 整屏画布整帧推送。** 这块面板用 `MADCTL` 做硬件
rotation 1（`MX|MV`）会黑屏，官方 ESP-IDF 参考工程同样不用硬件旋转。软件旋转出横屏
也曾跑通，但每帧要做两次合成、整屏搬运 153600 像素，因此同样废弃。

**关键教训：这块面板不能按区域分块直刷。** 把 UI 拆成表头（320×78）、星图（306×236）、
底栏（320×148）三块分别直刷面板时，三块内容全部堆在屏幕顶部，各自的行偏移完全失效
——这正是分区写窗口（CASET/RASET）没生效的典型症状。换成每帧推送一张整屏位图就正常了。

现在的做法是在 PSRAM 里分配一块 **320×480 整屏画布**（307200 字节，rotation 0，与面板
几何完全一致），UI 和星图都画进这块画布，每帧用一次 `draw16bitRGBBitmap(0,0,fb,320,480)`
整帧推给面板。画布与面板同尺寸同朝向，所以没有任何转置开销。排版分三段：

| 区域 | 内容 |
| --- | --- |
| y 0–78 | 居中鸟名（size 3）+ 右上角音量百分比，第二行左侧槽位/状态 |
| y 78–84 | 通栏音量条 |
| y 86–364 | 星图带（308×278） |
| y 372–480 | 三热区卡片条（上一只 / 静音 / 下一只），108 px |

星图带故意拿走底栏让出的 40 像素：星图缩放取 `min(w/310, h/147)`，宽度 306/310 先到
瓶颈，所以增加高度只会把星场拉长，不会把它缩小。底栏变矮后，兜底触摸判定线
（`board_config.h` 的 `TOUCH_HIT_Y`）同步移到 426（372–480 的中线）。

头部的 `s_headPixels` 缓冲区由面板宽度推出，`flushHeader()` 每次整块回贴；音量条
刻意画在缓冲区之外，否则每次读数刷新都会把它擦掉。

这一块板子没有实体按键，全部操作改用双指手势：

| 手势 | 作用 |
| --- | --- |
| 双指横滑 | 调整音量，滑过整个屏幕宽度对应 0–100% |
| 双指纵滑 | 切换上一只 / 下一只鸟 |
| 双指双击 | 暂停 / 恢复（暂停后轻触即可唤醒屏幕） |
| 单指长按 | 打开定时播放设置页 |

手势引擎移植自 Huetune 的 `core.hpp`，原始许可为 PolyForm Noncommercial 1.0.0，
署名与许可声明见仓库根目录的 `NOTICE`。

中文字体在 SDMMC 板型上从 TF 卡根目录读取（`/sdcard/NotoSansSC.ttf`），
不再使用 USB 字体接收器，字体文件需提前复制到卡里。

### ESP32-S3 手持板 14-handheld

| 部件 | 型号 / 参数 |
| --- | --- |
| 屏幕 | ST7789，原生 240×320，横屏使用（rotation 1），SPI3 最高 40 MHz |
| 触摸 | FT5x06（I²C 0x38），最多同时两点 |
| 音频 | ES8311 编解码器（I²C 0x18），I²S1，功放使能走 IO 扩展 |
| 电源 | 无 PMIC（电池由分立电路管理） |
| 存储 | SDMMC 1-bit |
| 扩展 | PCA9557 IO 扩展（I²C 0x19） |

引脚分配（来自 `14-handheld` 厂商工程 `esp32_s3_szp.h`）：

| 功能 | 引脚 |
| --- | --- |
| SPI3 MOSI / SCLK / DC | GPIO40 / GPIO41 / GPIO39 |
| LCD 片选 / 功放使能 | PCA9557 bit0 / bit1（I²C 0x19，地址内 0x03=配置，0x01=输出） |
| 背光 | GPIO42（高=亮，**无 PWM，只有开/关**） |
| 触摸 SDA / SCL | GPIO1 / GPIO2 |
| I²S1 MCLK / BCLK / LRCK / DOUT / DIN | GPIO38 / GPIO14 / GPIO13 / GPIO45 / GPIO12 |
| SDMMC CLK / CMD / D0 | GPIO47 / GPIO48 / GPIO21 |

**屏和触摸都是 240×320 原生，UI 按横屏 320×240 布局。** ST7789 构造时必须按
原生 240×320 传入再请求 rotation 1（`Arduino_ST7789(&bus, GFX_NOT_DEFINED, 1,
true, 240, 320)`）。若按 320×240 传入再旋转，得到的是反向的 240×320，画面会转错
90°。rotation 1 对应 `MADCTL = MX|MV`，与厂商固件的 `swap_xy(true) +
mirror(true, false)` 等价。

这块板走的是 **HWSPI 增量刷新**路径（和 1.85C / AMOLED 一样），不是 3.5B 那种整屏
画布整帧推送，所以每帧只重绘变化区域，320×240 下帧率不受整帧带宽限制。

**PCA9557 只有一个输出寄存器，必须读-改-写。** 片选与功放使能共用同一个 8 位输出
端口，任何一次写都会覆盖整个端口，所以驱动里先读回当前值，只改目标位再写回。开机
序列是：`Wire` 拉到 400 kHz → 配置 0xF8、输出初值 0x05（释放片选、关功放）→
`begin(40000000)` → 背光亮。

屏幕布局（320×240 横屏）：

| 区域 | 内容 |
| --- | --- |
| y 0–34 | 鸟名（size 2，最大宽 220 px） |
| y 34–52 | 槽位 / 状态副标题 + 右上角音量百分比 |
| y 52–55 | 通栏音量条（3 px） |
| y 57–180 | 星图带（308×123） |
| y 184–240 | 三热区卡片条（上一只 / 静音 / 下一只），56 px |

星图带只有 308×123，缩放取 `min(w/310, h/147)` 后系数约 0.82，星点比大屏板型偏小，
这是这块小屏的固有取舍。

手势与 3.5B 同一套引擎（双指横滑音量、双指纵滑换鸟、双指双击暂停、单指长按设置页），
但**设置页在本板不开放**：`settings_page.cpp` 整篇以 320×480 布局写在
`#if defined(BOARD_LCD35B)` 里，320×240 上排不下。串口的 `settings` 与 `tap` 命令
同样只对 3.5B 生效。

背光只有 GPIO42 的开/关，`displaySetBrightness()` 在这块板上只做阈值判断（0 熄灭，
其余点亮），没有真正的亮度档位。

定时的**待机页**在这块板有一套紧凑排版（标题 y=6、时段从 y=38 起每行 30 像素、
当前时间 y=104、下次 y=138、状态行 y=172、底部提示 y=204），因为 3.5B/AMOLED 的
320×480 坐标在 240 像素高的屏上会把“现在 / 下次 / 轻触播放”三行直接推到屏幕外。
这块板没有 RTC 芯片，所以“现在”要靠串口 `wifi` 对时或 `settime` 写入；
没有有效时间时待机页显示“时间未校准”。

## 操作说明

AMOLED-2.16 与 LCD-1.85C 的屏幕底部从左到右是“上一只、模式、下一只”三个触摸区域：

| 区域 | 短按 | 长按 |
| --- | --- | --- |
| 上一只（A） | 上一个位置 | 每次降低 2% 音量 |
| 模式（B） | 单一鸟类时切换合唱 / 独奏 | 暂停 / 恢复 |
| 下一只（C） | 下一个位置 | 每次提高 2% 音量 |

共有 **2424 个循环位置**：

- 第 1 位是**群鸟合唱**：从 12 种鸟类中各选两只，定期轮换，约每分钟 34 首。
- 第 2–2424 位各对应一种鸟类，由四只鸟演唱。
- 群鸟合唱位置本身就是合唱，因此短按“模式”无效。

每个位置至少停留 **1 分钟**：到点后先停止排新的鸣叫，等这一轮正在唱的鸟收尾，
再切到下一个位置（第 2424 位之后回到第 1 位群鸟合唱），所以不会在一句中间被切断。
手动切换会把这 1 分钟重新计时；暂停时计时冻结，恢复后从零开始。停留时长由
`src/main.cpp` 顶部的 `SLOT_DWELL_MS` 控制，默认 `60000`（毫秒），改成
`30000` 即半分钟一只。

当前默认音量为 **0%**，试听时请长按“下一只”逐步提高音量。

标题下方左侧显示的就是播放计数（`当前序号/2424`），切换时会一起更新。

暂停一分钟后，设备会关闭音频、屏幕并请求 AXP2101 关机。如果关机调用返回，
下一次触摸只唤醒屏幕，仍保持暂停；如果电源已经切断，下次冷启动会从**上次播放到的
位置**继续（位置保存在 NVS，换新固件也不会丢；想让设备从头开始，就是手动按回第 1 位）。

## 定时播放与自动对时

LCD-3.5B 板载 **PCF85063 RTC**（I²C 0x51，电池座是 SH1.0），插上纽扣电池后即使
整机断电也会继续走时；开机时固件先读 RTC 把系统时钟设好，所以没网也能按时间工作。

定时支持**每天两个时段**，每个时段独立设置"开始时间 + 时长"（时长填 0 表示关闭该
时段），默认是 07:00–08:00 与 18:00–19:00。当前时刻落在任一时段内就正常播放，
全部时段之外才进入待机。

### 在屏幕上设置（3.5B）

不用连电脑：在主界面**单指长按屏幕**（约 0.5 秒）就打开设置页。

| 设置页上的行 | 操作 |
| --- | --- |
| 每天定时播放 | 轻触整行或右侧胶囊，开启 / 关闭定时 |
| 时段一 / 时段二 开始 | `-` / `+` 每次 ±5 分钟，长按连续调整 |
| 时段一 / 时段二 时长 | `-` / `+` 每次 ±15 分钟（0–180），调到 0 即关闭该时段 |

改动**立即写入 NVS**，没有保存键；右上角“返回”回到主界面。设置页打开期间手势全部
让位给页面按钮，音乐照常在后台播放，改完能马上听出差别。

### 用串口设置

也可以从 **USB 串口**（`pio device monitor` 或任意串口终端，115200）敲一行命令：

| 命令 | 作用 |
| --- | --- |
| `help` | 列出全部命令 |
| `time` | 打印当前时间、RTC 读数、网络状态、两个时段和运行状态 |
| `wifi <名称> <密码>` | 保存 Wi-Fi 并连接，连上后自动 SNTP 对时并校准 RTC，随后关闭射频 |
| `wifi -` | 清除已保存的 Wi-Fi |
| `sched 1 07:00 60` | 时段一：每天 07:00 开始播放 60 分钟 |
| `sched 2 18:00 60` | 时段二：每天 18:00 开始播放 60 分钟（分钟填 0 关闭该时段） |
| `sched on` / `sched off` | 开启 / 关闭定时播放 |
| `settings` | 打开 / 关闭屏幕上的设置页（远程调试用） |
| `settime 2026-12-03 21:05:00` | 手动写入时间（没网时用） |

定时窗口之外，设备停在**待机**：背光关闭、静音，但不关机（要保留电源，否则到点也
醒不过来），所以这个模式下暂停不会触发 AXP2101 关机。待机页显示两个时段、当前时间
和“下次”开始时间；轻触屏幕立刻开始播放，一直放到下一次窗口开始为止。窗口内正常
播放，每个位置仍然 1 分钟自动轮换。

Wi-Fi 只在开机时（以及每天 03:00 一次）连接对时，之后射频关闭：它只是用来校准
时钟，不参与发声。3.5B 的 Wi-Fi 天线走 IPEX 座，默认没接天线时近距离也能连，但
信号弱的时候可能对时失败，此时 RTC 会继续用上一次校准的时间。

> 出厂固件和原理图里 `RTC_INT` 只引到 2×16 排针，没有接到 ESP32 也没有接到
> AXP2101 的 PWRON，所以"彻底关机后到点自己上电"做不到；上面的待机方案是
> 不通电改硬件就能实现的形式。

## 快速开始

### 1. 获取项目

```bash
git clone https://github.com/emwstudio/esp32-perch.git
cd esp32-perch
```

### 2. 烧录固件

可以使用项目内的中文 Web Serial 页面：

```bash
cd web
npm install
npm run dev
```

在 Chrome、Edge 或 Opera 中打开终端给出的本地地址，按页面提示安装。

也可以用 esptool 直接烧录仓库中的合并镜像：

```bash
esptool.py --chip esp32s3 write_flash 0x0 \
  web/static/firmware/lyrebird-waveshare-amoled-2-16.bin
```

进入下载模式：**按住 BOOT，重新插拔 USB 或重新上电，然后松开 BOOT**。
选择 `USB JTAG/serial debug unit` 端口。正常使用设备时不要按住 BOOT。

### 3. 写入中文字体

字体和 OFL 许可证已随项目提供，无需读卡器，也不需要重新格式化 TF 卡。

先将 TF 卡插入开发板，把 `platformio.ini` 中的 `LYREBIRD_FONT_UPLOAD` 设为 `1`
并烧录，然后运行：

```bash
.venv/bin/python tools/push_font.py --port /dev/cu.usbmodem3101
```

工具会将 `assets/fonts/NotoSansSC.ttf` 和 `OFL.txt` 写入 TF 卡根目录，
并逐块及全文件校验 CRC32。看到两条 `verified` 后，将 `LYREBIRD_FONT_UPLOAD`
改回 `0`，再烧录正常固件。其他系统请替换为实际串口。

LCD-3.5B 与 LCD-1.85C 走 SDMMC，USB 写入路径不启用。把
`assets/fonts/NotoSansSC.ttf` 直接复制到 FAT32 卡的根目录（卡内路径
`/sdcard/NotoSansSC.ttf`）即可。设备启动时会依次尝试
`/sdcard/NotoSansSC.ttf`、`NotoSansSC[wght].ttf`、`NotoSansCJKsc-Regular.ttf`
和 `font.ttf`；找不到时界面自动回落到英文点阵字体，串口会打印
`font: SD_MMC mount FAILED` 或 `font: cannot load ...`。

## 从源码构建

工具链固定为 pioarduino `55.03.311`（Arduino-ESP32 3.3.11 / IDF 5.5.5），
需要 Python 3.10–3.14；Node.js 20 或更新版本用于烧录网页。

已安装兼容版本的 PlatformIO 时：

```bash
pio run -e waveshare-amoled-2-16
pio run -e waveshare-amoled-2-16 -t upload
```

在 macOS 或 Linux 上使用项目内独立环境：

```bash
python3.14 -m venv .venv
.venv/bin/python -m pip install 'platformio==6.2.0'
.venv/bin/python -m pip install \
  'bitstring!=4.2.0,>=3.1.6' 'cryptography>=43.0.0' 'pyserial>=3.3' \
  'reedsolo<1.8,>=1.5.3' 'PyYAML>=5.1' intelhex 'rich_click<2' 'click<9'
.venv/bin/pio run -e waveshare-amoled-2-16
.venv/bin/pio run -e waveshare-amoled-2-16 -t upload
```

构建合并镜像和网页烧录清单：

```bash
./scripts/build-firmware.sh
```

## 构建与验证

```bash
python3 tools/verify_syrinx.py
python3 tools/verify_bird_names.py
python3 tools/verify_font_cache.py
python3 tools/verify_chinese_text.py
python3 tools/verify_ui_readouts.py
./scripts/build-firmware.sh

cd web
npm run check
npm run build
```

当前已验证：

- 全部 12724 个音节的合成器校验通过。
- 2423 个中文鸟名完整，名称与声音数据顺序一致。
- 中文字体缓存、标题排版、音量与 DSP 读数、按钮边框和触摸热区校验通过。
- 目标板的显示、触摸、实际鸟鸣、中文字体、CLI 刷写及 Web Serial 安装均已实测。
- 主机生成 454 × 232 星图预览，动画帧缓冲使用 210656 字节 PSRAM。

暂停静音、恢复爆音、电池供电和多指触控仍待专项验证，详见 [HANDOFF.md](HANDOFF.md)。

## 目录结构

```text
assets/                 字体、许可证、合成器校准数据
docs/                  Demo 视频、封面和星图预览
include/               鸟类、中文鸟名、显示、电源及板级配置
src/                   合成器、调度、中文界面、显示、触摸和音频驱动
tools/                 数据生成、字体写入、预览与验证工具
web/                   中文 Web Serial 烧录页
partitions.csv         应用分区
platformio.ini         目标板构建配置
```

主要模块：

- `src/syrinx.cpp`、`src/chorus.cpp`：鸣管合成器与鸣叫调度。
- `src/ui.cpp`、`src/chinese_text.cpp`：中文界面、字体宽度与抗锯齿渲染。
- `include/bird_names_zh.h`：与 `SPECIES` 顺序一致的 2423 个中文鸟名。
- `src/display.cpp`、`src/galaxy.cpp`：AMOLED 驱动与动态星图。
- `src/audio_es8311.cpp`：22.05 kHz 立体声 PCM 音频任务。
- `src/rtc_clock.cpp`、`src/net_time.cpp`、`src/schedule.cpp`：PCF85063 走时、
  Wi-Fi/SNTP 对时、每天两个定时时段。
- `src/settings_page.cpp`：3.5B 屏幕上的定时设置页（开关、两个时段、触摸命中）。
- `src/font_receiver.cpp`、`tools/push_font.py`：通过 USB 安全写入字体。

修改鸟类数据后，重新生成并检查中文鸟名：

```bash
python3 tools/generate_bird_names.py
python3 tools/verify_bird_names.py
```

生成星图预览：

```bash
python3 tools/preview_galaxy.py --out galaxy-preview
```

## 许可证与致谢

原项目：**[Lyrebird](https://github.com/sha5b/Lyrebird)**，
作者 **Shahab Nedaei · variable.gallery**。

本项目的移植和修改遵循原项目的 **CC BY-NC-SA 4.0（非商业使用）**许可证。
鸟类数据、原始录音来源及第三方依赖分别遵循各自许可证：

- 原始录音来自 xeno-canto 和 iNaturalist，本仓库不分发这些音频。
- 中文字体使用 Noto Sans SC，并附 OFL 许可证。
- 中文鸟名主要来自 IOC World Bird List 多语言名录（CC BY 3.0），
  辅以 AviList 编译数据（CC BY 4.0）及 12 条旧学名人工核对修正。
- ES8311 驱动保留 Apache-2.0 声明。
- Arduino_GFX、SensorLib 和 XPowersLib 保留各自上游许可证。

更详细的移植记录、验证数据和待办事项见 [HANDOFF.md](HANDOFF.md)。

## 常用命令速查

把命令里的 env 换成目标开发板即可（`waveshare-amoled-2-16`、
`waveshare-lcd-1-85c`、`waveshare-lcd-3-5b`、`waveshare-rlcd-4-2`、`handheld-14h`）。

1.85 寸圆屏	waveshare-lcd-1-85c
3.5B	waveshare-lcd-3-5b
2.16 AMOLED	waveshare-amoled-2-16
4.2 吋全反射单色屏	waveshare-rlcd-4-2
14 手持板	handheld-14h

| 用途 | 命令 |
| --- | --- |
| 编译 | `pio run -e waveshare-lcd-3-5b` |
| 烧录 | `pio run -e waveshare-lcd-3-5b -t upload` |
| 编译+烧录+监视 | `pio run -e waveshare-lcd-3-5b -t upload -t monitor` |
| 串口监视 | `pio device monitor -e waveshare-lcd-3-5b -p COM7 -b 115200` |
| 查看串口 | `pio device list` |
| 清理本 env 编译 | `pio run -e waveshare-lcd-3-5b -t clean` |
| 清理全部 env | `pio run -t clean` |
| 擦除整片 Flash | `pio run -e waveshare-lcd-3-5b -t erase` |
| 彻底重建 | 删掉 `.pio\build\waveshare-lcd-3-5b` 再编译 |

## ESP32-S3-RLCD-4.2 编译与烧录

4.2 吋全反射单色屏（ST7305，400×300，1 bpp）这块板的完整流程：

```bash
# 1) 编译（16MB flash / 8MB octal PSRAM）
pio run -e waveshare-rlcd-4-2

# 2) 烧录（本机是 macOS，Windows 上把端口换成 COM12）
pio run -e waveshare-rlcd-4-2 -t upload --upload-port /dev/cu.usbmodem1301

# 3) 看串口心跳（每 5 秒一行：字体/音量/槽位/已推帧数/打包与传输耗时）
pio device monitor -e waveshare-rlcd-4-2 -p /dev/cu.usbmodem1301 -b 115200
```

Windows 上如果 `pio run -t upload` 卡住，直接用 esptool 烧（更快更稳）：

```bat
cd /d D:\esp32-perch\.pio\build\waveshare-rlcd-4-2
set PYTHONIOENCODING=utf-8
C:\Users\tyh21\.platformio\penv\Scripts\esptool.exe --port COM12 --baud 921600 ^
  write_flash 0x0 bootloader.bin 0x8000 partitions.bin 0x10000 firmware.bin
```

常用开关（在 `platformio.ini` 的 `build_flags` 里加）：

| 宏 | 作用 |
| --- | --- |
| `-DLYREBIRD_RLCD42_SELFTEST=1` | 开机 12 秒依次显示 全白 / 全黑 / 棋盘 / 竖条纹，用来判断"面板没被驱动"还是"画面内容不对" |
| `-DLYREBIRD_RLCD42_INVERT=1` | 整体反色（亮底暗字）。默认 0（暗底亮字）——反色会把星图的暗星变成亮底亮点，整片星图会消失 |
| `-DLYREBIRD_GALAXY_DIAG=1` | 打印星图诊断行（fps / 声部数 / 星点亮点数 / 带宽） |

中文界面需要把 `assets/fonts/NotoSansSC.ttf` 拷到板载 microSD 卡根目录
（开机自动加载，卡在 `/sdcard/NotoSansSC.ttf`）；没放字体时界面退回英文标签。

## 14-handheld 编译与烧录

手持板（ST7789 320×240 + FT5x06 + ES8311，16 MB Flash DIO / 8 MB octal PSRAM）：

```bash
# 1) 编译
pio run -e handheld-14h

# 2) 烧录（本机 macOS；Windows 上把端口换成 COMx）
pio run -e handheld-14h -t upload --upload-port /dev/cu.usbmodem13301

# 3) 串口心跳（每 5 秒一行：字体/音量/槽位/帧率）
pio device monitor -e handheld-14h -p /dev/cu.usbmodem13301 -b 115200
```

这块板的 Flash 是 **DIO** 模式而不是常见板型的 QIO，所以 `platformio.ini` 里用的是
`board_build.arduino.memory_type = dio_opi` 加 `board_build.flash_mode = dio`。改成
`qio_opi` 会按 QIO 配置 Flash，与厂商固件的烧写参数不一致。

如果 `pio run -t upload` 卡住，直接用 esptool：

```bash
cd .pio/build/handheld-14h
~/.platformio/penv/bin/python -m esptool --port /dev/cu.usbmodem13301 --baud 921600 \
  write_flash 0x0 bootloader.bin 0x8000 partitions.bin 0x10000 firmware.bin
```

**触摸方向需要实机确认。** `board_config.h` 里的 14H 段目前是
`TP_SWAP_XY=true`、`TP_MIRROR_X=false`、`TP_MIRROR_Y=true`，这三项是从 ST7789
rotation 1 的 `MADCTL` 推出来的，还没有在实物上逐角验证。如果发现触摸点和手指
错位（镜像或转置），改这三个开关即可，不需要动触摸读取代码：FT5x06 读出的 13 字节
被映射成与 AXS15231B 相同的布局，`mapPoint()` 与手势引擎完全共用。

中文界面同样需要把 `assets/fonts/NotoSansSC.ttf` 拷到 TF 卡根目录（`/sdcard/NotoSansSC.ttf`）。
