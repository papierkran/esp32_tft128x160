# esp32_tft128x160

基于 ESP32-WROOM-32E + ST7735S 1.8 寸 TFT 彩屏的小型桌面天气/信息屏。

## 硬件配置

| 组件 | 型号/参数 |
|------|----------|
| MCU | ESP32-WROOM-32E（本机实测为 ESP32-D0WD-V3，16MB Flash） |
| 屏幕 | ST7735S 128x160 TFT（横屏显示，旋转 3，ST7735_BLACKTAB） |
| 背光 | GPIO22（5kHz PWM，支持自动变暗） |
| 板载 LED | GPIO2（开机点亮，5 分钟后自动熄灭；长按 K3 可手动开关） |

### 按钮引脚

| 按钮 | 引脚 | 功能 |
|------|------|------|
| K1 | GPIO32 | 下 / 下一个城市（切城市顺序需与菜单一致）/ 游戏右移 |
| K2 | GPIO33 | 上 / 上一个城市 / 游戏左移 |
| K3 | GPIO34 | 确定；长按 2 秒见按钮逻辑表 |
| K4 | GPIO35 | 返回；长按 2 秒重启或清除配置 |

注意：GPIO34/35 是输入专用引脚，没有内部上拉电阻，`INPUT_PULLUP` 对它们无效。这两个按键需要外接上拉电阻（10kΩ 到 3.3V，按键另一端接地），固件对这两个引脚使用 `INPUT`。

### SPI 引脚

| 功能 | 引脚 |
|------|------|
| MISO | GPIO19 |
| MOSI | GPIO23 |
| SCLK | GPIO18 |
| CS | GPIO5 |
| DC | GPIO16 |
| RST | GPIO17 |

TFT_eSPI 需要在库的 `User_Setup.h` 中配置：`ST7735_DRIVER`、`TFT_WIDTH 128`、`TFT_HEIGHT 160`、`ST7735_BLACKTAB`、`TFT_INVERSION_OFF`、`SPI_FREQUENCY 10000000`，以及上表的 SPI 和复位引脚。

## 功能特性

### 1. 主菜单（4 项）

- 天气（默认启动页）
- WiFi信息（WiFi 名称、密码、IP、信号强度、NTP 时间）
- WiFi配网（AP 网页配网模式）
- 俄罗斯方块（内置小游戏）
- 统一深色标题栏 + 圆角卡片风格，选中项高亮并带左侧色条，底部显示按键提示

### 2. 天气功能

- API：`https://uapis.cn/api/v1/misc/weather?city=城市名`（免费无需 key，城市名做 URL 编码）
- 默认 8 个城市：长沙、邵东、深圳、桂林、武汉、上海、广州、海口
- 显示内容：顶部城市名 + 右上角 2 倍字号时间日期；上方为主信息区（天气描述按晴雨雪雾着色并居中、温度取整后按长度自动缩放居中），不再用网格等分；下方为圆角状态条，横向三列显示湿度、风力、风向数值；加载时显示进度条和当前城市
- 自动刷新：每 10 分钟一轮，逐个城市请求，不长时间阻塞按键
- WiFi 掉线后每 15 秒尝试重连

### 3. WiFi 配网

- AP 模式：热点名 `ESP32`（无密码）
- 网页地址：`http://192.168.4.1`
- 屏幕显示：热点信息卡片（热点名/地址/开放状态）、中文连接步骤、圆角胶囊网址条，底部为 `K4 返回` 提示
- 功能：扫描附近 WiFi，支持手动输入 WiFi 名称，可同时配置 8 个城市，配置保存在 Flash（Preferences）
- 首次使用：没有 WiFi 配置时直接进入 AP 配网，不再写入占位 SSID
- 保存后设备自动重启；配网页长按 K4 2 秒可清除 WiFi 配置

### 4. 城市选择热点

- 天气页长按 K3 2 秒：开启热点 `ESP32-City`（无密码）
- 浏览器访问 `http://192.168.4.1/cities`，修改 8 个城市并保存
- 按 K4 返回天气页，设备自动重连 WiFi 并刷新新城市天气

### 5. WiFi 信息页

- 卡片内显示 WiFi 名称、密码、IP、信号强度（含 4 格信号柱和强/中/弱）与 NTP 时间，每秒只局部刷新时间
- 长名称/密码自动截断并追加 `..`，不再溢出屏幕

### 6. 中文显示

- 自定义 16x16 点阵字库 `cn_font.h`，当前 266 个汉字
- 覆盖界面文字、全部城市名和常见天气/风向用字（如 霭、偏、无持续、雷、阵雨、夹雪、霾等）
- `gen_font.py` 自动从 `.ino` 收集用到的汉字，加上内置天气词表后生成 `cn_font.h`

### 7. 俄罗斯方块小游戏

- 菜单位置：主菜单第 4 项「俄罗斯方块」
- 左侧 10×20 棋盘（5px 方块 + 1px 网格），右侧显示标题、得分、行数、下一个方块和按键提示
- 7 种标准方块、随机下一块、旋转墙踢、左右按住连发、消行计分（1/2/3/4 行 = 100/300/500/800 × 当前等级，每消 5 行升一级并加速）
- 按键：K1 右移，K2 左移，K3 短按旋转、长按快速下落，K4 返回菜单；游戏结束后 K3 重开、K4 返回
- 游戏页不触发长按 K3 开关 LED，也不会在游戏过程中掉帧阻塞下落

## 按钮逻辑

| 状态 | K1 | K2 | K3 | K4 |
|------|----|----|----|----|
| 菜单 | 下移 | 上移 | 确定 | 长按 2 秒重启 |
| 天气 | 下一城市 | 上一城市 | 长按 2 秒进入城市热点 | 返回菜单 |
| WiFi信息 | - | - | 长按 2 秒开关 LED | 返回菜单 |
| WiFi配网 | - | - | 长按 2 秒开关 LED | 返回 / 长按 2 秒清除配置 |
| 城市热点 | - | - | - | 返回天气页 |
| 游戏进行中 | 右移 | 左移 | 短按旋转 / 长按快速下落 | 返回菜单 |
| 游戏结束 | - | - | 重新开始 | 返回菜单 |

## 文件结构

```
esp32_tft128x160/
├── esp32_tft128x160.ino   主程序
├── cn_font.h              16x16 汉字点阵字库（自动生成）
├── gen_font.py            字库生成脚本
└── README.md              项目说明
```

## 依赖库

| 库名 | 版本 | 用途 |
|------|------|------|
| TFT_eSPI | 2.5.43 | 屏幕驱动 |
| ArduinoJson | 7.4.3 | JSON 解析 |
| WiFi / HTTPClient / Preferences / time.h | ESP32 core 自带 | WiFi、HTTP、存储、NTP |

## 编译与烧录

使用 Arduino IDE（ESP32 core 3.3.10-cn）或 arduino-cli，开发板选择 `ESP32 Dev Module`，并在工具菜单设置：

- Flash Size：`16MB (128Mb)`
- Partition Scheme：`16M Flash (3MB APP/9.9MB FATFS)`

默认 4MB 分区方案只给 App 约 1.25MB，当前固件已接近上限；16MB + 3MB APP 方案下固件约占 36%。

本机 arduino-cli 示例（依赖库在 `D:\person_data\workfold\projects\esp32\libraries`）：

```
arduino-cli compile --fqbn "esp32:esp32:esp32:FlashSize=16M,PartitionScheme=app3M_fat9M_16MB" --libraries "D:\person_data\workfold\projects\esp32\libraries" .
arduino-cli upload  --fqbn "esp32:esp32:esp32:FlashSize=16M,PartitionScheme=app3M_fat9M_16MB" --port COM4 .
```

## 字库扩展

界面新增汉字后一般无需手动改列表：

1. 运行 `python gen_font.py`（自动查找 MiSans 字体和本目录的 `.ino`）
2. 字体不在默认位置时，传入路径：`python gen_font.py D:\path\to\MiSans-Medium.otf`
3. 重新编译烧录

天气接口返回的新词（天气描述、风向）如果不在内置词表里，可在 `gen_font.py` 的 `EXTRA_CHARS` 中补充后重新生成。

## 注意事项

- 屏幕为横屏显示（160x128）
- AP 热点 `ESP32` 和 `ESP32-City` 均为开放热点，配网完成后建议按 K4 退出
- WiFi 名称和密码以明文保存在 ESP32 NVS（Flash）中
- 8 个城市每 10 分钟刷新一次，约 48 次 HTTPS 请求/小时，请留意接口频率限制
- 已知的小硬件注意点：K3/K4 依赖外部上拉；背光 LED 由 GPIO22 的 PWM 驱动
