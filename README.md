# ESP32-C3 二氧化碳与温湿度监测仪

简体中文 · [English](README.en.md)

[![MCU: ESP32-C3](https://img.shields.io/badge/MCU-ESP32--C3-E7352C?logo=espressif&logoColor=white)](https://www.espressif.com/zh-hans/products/socs/esp32-c3)
[![ESP-IDF: v6.1.1](https://img.shields.io/badge/ESP--IDF-v6.1.1-00979D)](https://docs.espressif.com/projects/esp-idf/zh_CN/v6.1.1/esp32c3/index.html)
[![Home Assistant: BTHome v2 + REST](https://img.shields.io/badge/Home_Assistant-BTHome_v2_%2B_REST-0077B6?logo=homeassistant&logoColor=white)](#home-assistant)
[![License: MIT](https://img.shields.io/badge/License-MIT-4CAF50)](LICENSE)
[![CI](https://github.com/YoungsunLi/esp32c3-envmon/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/YoungsunLi/esp32c3-envmon/actions/workflows/ci.yml)
[![最新固件](https://img.shields.io/github/v/release/YoungsunLi/esp32c3-envmon?label=固件)](https://github.com/YoungsunLi/esp32c3-envmon/releases/latest)

![面包板上的监测仪，从左到右为 SHT41 温湿度传感器、SCD30 二氧化碳传感器、ST7789 屏幕和 ESP32-C3 开发板](docs/breadboard.jpg)

esp32c3-envmon 是一款开源固件，用 ESP32-C3 监测二氧化碳（CO₂）浓度、温度和相对湿度，无需云服务。**屏幕可选**：只接开发板和传感器，就能在内置网页或 [Home Assistant](#home-assistant) 查看读数。网页还可查看历史趋势、校准传感器、配网和升级固件。

## 硬件兼容矩阵

### ESP32-C3 开发板与模组

默认固件适用于 **ESP32-C3 芯片修订版 v0.3 及以上、Flash 至少 4 MB** 的开发板和模组。对照[接线图](#硬件与接线)或 [board.yaml](board.yaml) 核对所需 GPIO 是否引出、是否与板载外设冲突。即使不接屏幕，固件仍会驱动屏幕引脚。

### 传感器

**同一份固件支持 15 种组合**（SHT 按系列计）。6 种模块均可单独使用，也可按下表组成 9 种搭配。更换传感器后自动识别，无需重新烧录。

| CO₂ 模块 | SHT4x | SHT3x | HDC1080 |
|---|:---:|:---:|:---:|
| **SCD30** | ✅ | ✅ | ✅ |
| **SCD40** | ✅ | ✅ | ✅ |
| **SCD41** | ✅ | ✅ | ✅ |

- **SHT4x**：SHT40、SHT41、SHT43、SHT45。
- **SHT3x-DIS**：SHT30、SHT31、SHT33、SHT35 的 I²C 数字版，不支持模拟输出的 SHT3x-ARP。

SCD30、SCD40 和 SCD41 二氧化碳传感器也能测温湿度，但读数可能受模块自热影响。接入独立温湿度传感器后，固件优先使用它。网页「设置」页显示温湿度来源，SHT 只显示系列名。

### 屏幕（可选）

选用支持 **40 MHz 四线 SPI 写入**的 ST7789 模组，核对 240×320 显存中的可视区。固件使用 RGB565，在网页「设置 → 屏幕 → 分辨率」选择实际尺寸，无需重启。页首照片中为 1.69 英寸 240×280 圆角 IPS 屏。

| 分辨率 | 可视区 | 行偏移（正向 / 旋转 180°） |
|---|---|---|
| 240×240 | 前 240 行 | 0 / 80 |
| **240×280（默认）** | 中间 280 行 | 20 / 20 |
| 240×320 | 全部 320 行 | 0 / 0 |

- **无 BLK**：GPIO1 留空。屏幕可正常显示，但不能调节日夜亮度，熄屏后背光可能仍亮着。
- **无 CS**：仅适用于已固定选中的模组。GPIO10 留空，屏幕独占这条 SPI 总线。

## 硬件与接线

**传感器和屏幕都标了 SCL、SDA，但不能接在一起。** 下图按 GPIO 编号标注，不代表排针顺序。橙点标出启动引脚，模块电源和地线未画出。

![默认接线：两类传感器共用 GPIO3、4，屏幕的 SCL、SDA 单独接 GPIO6、7，BOOT 接 GPIO9](docs/wiring.svg)

1. 断电接线。各模块共地，按模块规格供电。SHT4x 裸芯片供电不超过 3.6 V。
2. **传感器（I²C）**：SCL 接 GPIO3，SDA 接 GPIO4。接两个模块时同名脚并联。总线为 3.3 V、100 kHz，检查模块自带的上拉，不要把总线拉到 5 V。
3. **屏幕（可选，SPI）**：SCL（SCK、SCLK）接 GPIO6，SDA（DIN、MOSI）接 GPIO7，DC（A0）接 GPIO5，RES（RST）接 GPIO2。GPIO2 是启动引脚，板上要有上拉。有 CS 时接 GPIO10；有背光控制输入 BLK（BL）时接 GPIO1（5 kHz PWM，高电平有效）。默认时钟、数据和片选走 IOMUX。
4. **按键**：开发板的 BOOT 键接在 GPIO9 时无需另接。外接按键接 GPIO9 和 GND，固件启用内部上拉。复位时按住会进入下载模式。

| 模块 | I²C 地址 | 注意事项 |
|---|---|---|
| SCD30 | `0x61` | SEL 悬空或接地。上电后最多需要 2 秒才应答，时钟拉伸最长 150 ms |
| SCD40、SCD41 | `0x62` | 与 SCD30 三选一 |
| SHT4x | `0x44`、`0x45`、`0x46` | 地址取决于具体型号 |
| SHT3x-DIS | `0x44`、`0x45` | 与 SHT4x 共用时注意地址冲突 |
| HDC1080 | `0x40` | 固定地址 |

同时接多个独立温湿度传感器时，I²C 地址不能冲突。固件按 `0x44`、`0x45`、`0x46`、`0x40` 的顺序识别，只用第一个，读取失败后才重新选择。

## 快速开始

### 首次烧录

用 USB 数据线连接开发板，用电脑上的 Chrome 或 Edge 打开[在线刷机页](https://youngsunli.github.io/esp32c3-envmon/?lang=zh)，选择串口并确认安装。**在线安装会清空设备数据。** 完成后直接[配网](#首次配网)。

手动烧录可从[最新发布](https://github.com/YoungsunLi/esp32c3-envmon/releases/latest)下载 `factory.bin`，按 `SHA256SUMS` 校验后写入地址 `0x0`。已有设备请用 `ota.bin` [升级](#日常使用)。

### 从源码构建

按[乐鑫入门指南](https://docs.espressif.com/projects/esp-idf/zh_CN/v6.1.1/esp32c3/get-started/index.html)安装并激活 ESP-IDF v6.1.1。在仓库根目录执行以下命令，把 `COM5` 换成实际端口。目标芯片已在 `sdkconfig.defaults` 中指定，首次构建需获取托管组件，无需安装 `pinplan`。

```sh
idf.py build
idf.py -p COM5 flash monitor
```

控制台使用芯片原生 USB Serial/JTAG。如果开发板有多个 USB 口，连接原生 USB 口查看日志。串口每秒输出一组读数：

```text
I (1217) sensors: 27.92 C 61.6 %RH 1013 ppm
```

两类传感器都支持热插拔。没有有效读数时串口显示 `nan`，接入后等首个有效样本即可恢复。SCD30 默认每 2 秒测量一次，SCD40 和 SCD41 每 5 秒一次。启动时若看到 NimBLE 的 `Failed to persist local IRK`，纯广播不需要保存密钥，可以忽略。

### 首次配网

**配网热点是开放网络，HTTP 接口没有鉴权，连上热点也能修改设置和上传固件。** 仅在可信环境下使用，不要将设备暴露到公网。

1. 首次启动且未预设 Wi-Fi 时，用手机连接 `envmon-setup`，打开 <http://192.168.4.1/>。方屏首次开机可能只显示部分画面，按屏幕顶部的热点名和地址打开网页，在「设置 → 屏幕」中选择 240×240。
2. 网页默认跟随浏览器语言，点右上角的「简体中文」或「English」切换。在「网络」页扫描或输入 2.4 GHz Wi-Fi 名称，填写密码，点「保存并连接」。
3. 记下配网页显示的设备 IP 地址，手机切回同一局域网后用该地址访问。也可打开 <http://envmon.local/>。如需查找 IP 地址，可查看路由器的客户端列表，或短按 BOOT 键翻到屏幕的系统页。

## 日常使用

**屏幕**：首页显示时钟、CO₂ 和温湿度，系统页显示网络、版本、运行时间、空闲内存、历史天数和对时来源。方屏的时钟和日期在底栏，有网络提示时暂时隐藏。短按 BOOT 键翻页，长按 0.5 秒熄屏，再按点亮。网页「设置 → 屏幕」可切换屏幕语言（默认简体中文，独立于网页），也可控制亮屏、日夜亮度和 180° 旋转。黑白颠倒时切换「颜色反转」（默认开启）；仅红蓝颠倒时切换「交换红蓝（BGR）」并重启设备。

ST7789 模拟器截图（示例数据）：

![首页和系统页：时钟、环境读数、Wi-Fi 连接和设备状态](docs/display.png)

**网页**：「读数」页显示露点、近 24 小时极值和历史趋势。设备通过 SNTP（`ntp.aliyun.com`、`cn.pool.ntp.org`）对时，无法访问外网时可由浏览器校时。对时后，每分钟的平均值写入 `storage` 分区的 littlefs，每个样本 10 字节，每天按 UTC 零点分文件，最多保留 50 个日文件。

**时区**：在「设置 → 设备时区」选择城市或固定 UTC 偏移，默认 `UTC+08:00`。城市按固件内置规则自动切换夏令时，法规变化后可能需要更新固件。固定偏移全年不变。屏幕时钟、网页趋势、夜间亮度和自动换季都按设备当地时间计算，与浏览器时区和语言无关。切换时区不会改写历史记录。

**蓝牙**：设备名默认为 `envmon`，每秒发送一次不可连接的 [BTHome v2](https://bthome.io/format/) 明文广播，缺失的读数不发送。

**Wi-Fi**：设备在 NVS 中保存最多 5 个网络。开机或掉线后，只有一个网络时直接连接；有多个时先按信号从强到弱尝试能搜到的网络，再尝试未搜到的网络。网页指定的网络优先尝试，失败后再试其余网络。认证超时或失败（原因码 2、202）时立即重试一次，两次共用该网络的 15 秒等待时间。全部失败则开启热点，每 30 秒重试，联网 10 秒后关闭热点。

**升级**：在设备网页的「固件」页上传 [ota.bin](https://github.com/YoungsunLi/esp32c3-envmon/releases/latest/download/ota.bin) 或自行构建的 `build/esp32c3-envmon.bin`，不要上传 `factory.bin`。新固件通过 Wi-Fi 取得 IP 地址后才确认升级。联网失败本身不会触发回滚，在确认前复位才会回滚。若上传时连接中断，先核对版本和运行分区，不要直接重传。

手机网页预览（示例数据）：

![左上为读数和历史趋势，右上为传感器与屏幕设置，左下为固件升级，右下为 Wi-Fi 网络管理](docs/webui.png)

## Home Assistant

**蓝牙（BTHome）**：先配置 [Bluetooth](https://www.home-assistant.io/integrations/bluetooth/)，再到「设置 → 设备与服务」添加自动发现的 [BTHome](https://www.home-assistant.io/integrations/bthome/) 设备。无需配对或给监测仪配网，但未配网时[开放热点](#首次配网)会一直开启。

<img src="docs/home-assistant.png" width="800" alt="Home Assistant 的 BTHome 设备页，显示 CO₂ 浓度、湿度和温度">

**局域网（REST，无需蓝牙）**：给监测仪[配网](#首次配网)后，使用内置的 [RESTful](https://www.home-assistant.io/integrations/rest/) 集成。示例每 10 秒请求一次 `/api/readings`，同时更新温度、湿度和 CO₂。缺测时只有对应实体显示为不可用。

1. 将[示例配置](docs/home-assistant.yaml)合并到 `configuration.yaml`。已有 `rest:` 时，只追加其下的列表项。
2. 将 `192.168.1.100` 换成监测仪的局域网 IP，建议在路由器上保留该地址。接入多台时，各实体的 `unique_id` 不能重复。
3. 检查配置并重启 Home Assistant。

## HTTP 接口

### 读数与时间

`GET /api/readings` 返回最新读数和传感器型号，缺失值为 `null`。`temp_rh_sensor` 与 `co2_sensor` 为同一型号时，温湿度来自 CO₂ 模块：

```json
{"temp_c":27.84,"rh":60.8,"co2_ppm":1220,"temp_rh_sensor":"SHT4x","co2_sensor":"SCD41"}
```

`GET /api/history?range=1h|1d|3d|7d|30d|all` 将查询时段均分成最多 300 个桶，返回每桶的平均值，空桶为 `null`。`t0` 是起始 Unix 时间，`step` 是每桶的秒数。以下省略了部分样本：

```text
{"t0":1757116800,"step":288.0,"co2":[851,…],"temp":[27.84,…],"rh":[60.8,…]}
```

`GET /api/status` 返回设备名、版本、编译时间、运行分区、运行秒数、空闲堆、已存历史天数、设备时间与来源（`sntp` / `browser` / `null`）、时区（`timezone`）、当前相对 UTC 的偏移分钟数（`utc_offset_min`，东为正）、SSID、IP、RSSI（未连接时三项为 `null`）、热点状态（`ap`）。

`POST /api/time` 请求体为 Unix 秒数，用于浏览器校时。

### 设置与传感器

`GET /api/timezones` 返回支持的时区名称数组。

`GET /api/settings` 返回 CO₂ 模块设置、季节、时区和屏幕设置。`scd30`、`scd4x` 只返回当前使用的模块，未使用的为 `null`。SCD40/41 的设置在接入或修改时读取，查看网页不会中断测量。

```json
{"scd30":null,"scd4x":{"model":"SCD41","asc":true,"altitude_m":0},"season":"auto","timezone":"UTC+08:00","screen":{"on":true,"brightness":70,"night_brightness":20,"night_from":22,"night_to":7,"flip":false,"invert":true,"language":"zh","height":280,"bgr":false}}
```

`POST /api/settings` 接受**扁平** JSON，例如 `{"brightness":60,"asc":true}`。一次写入多项设置时，即使请求失败，也可能已有部分生效，重试前请用 `GET /api/settings` 核对。字段均可选：

- `asc`（布尔）、`altitude_m`（整数，SCD30 为 0–5000 米，SCD40/41 为 0–3000 米）：保存在传感器中。用 `co2_sensor` 指定型号，例如 `{"co2_sensor":"SCD41","altitude_m":120}`；省略型号只能写 SCD30。SCD40/41 仅在值变化时写 EEPROM，写入后重启测量，约 5 秒后恢复读数。
- `timezone`：使用 `GET /api/timezones` 列出的名称，例如 `{"timezone":"America/New_York"}` 或 `{"timezone":"UTC+05:45"}`。其他值返回 400。设置保存在设备 NVS 中。
- `season`（`auto` / `summer` / `winter`）：设置温湿度舒适区。自动模式下 5–10 月按夏季，其他月份按冬季。
- `height`（整数 `240` / `280` / `320`）：屏幕高度，宽度固定为 240 像素。
- `bgr`（布尔）：`false` 为 RGB（默认），`true` 为 BGR。接口返回已保存的色序，重启后生效。
- `language`（`zh` / `en`）：屏幕语言，例如 `{"language":"en"}` 切换为英文。
- `on`、`flip`、`invert`（布尔），`brightness`、`night_brightness`（0–100），`night_from`、`night_to`（整点 0–23）：屏幕设置立即生效。夜间时段可跨午夜，起止相同则不启用。季节和屏幕设置存入设备 NVS。

`POST /api/co2/frc` 以已知浓度强制校准，例如 `{"co2_sensor":"SCD40","ppm":420}`（整数，400–2000 ppm）。先设置海拔，再在稳定的参考气体中连续测量至少 3 分钟。SCD40/41 测量时间不足时返回 409，修改设置重启测量后需重新计时。`POST /api/scd30/frc` 仍接受 `{"ppm":420}`，只用于 SCD30。

`POST /api/sht4x/heat` 给 SHT4x 加热 1 秒。按 [SHT4x 数据手册](https://sensirion.com/media/documents/33FD6951/6A7C10A0/HT_DS_Datasheet_SHT4x_V7.3.pdf)要求，环境温度须低于 65 °C，加热占空比不得超过 10%。发出加热命令后冷却一分钟，期间温湿度为 `null`。未识别到 SHT4x、温度缺失或达到 65 °C 时请求返回 409。

### 网络与升级

`GET /api/wifi` 返回已保存的网络。`target` 是正在处理的网络，空字符串表示空闲；`last` 是最近记录的连接时间（Unix 秒），未记录为 0。对时前不记录，每个网络每个 UTC 日最多记录一次：

```json
{"target":"","ap":false,"saved":[{"ssid":"Lab","connected":true,"last":1757116800}]}
```

`POST /api/wifi` 请求体如 `{"ssid":"Lab","password":""}`，保存并立即尝试连接，同名覆盖密码。密码为空表示开放网络，否则为 8–63 字节。

`POST /api/wifi/connect` 和 `POST /api/wifi/delete` 请求体如 `{"ssid":"Lab"}`。不能删除已连接、正在连接或排队等待连接的网络。连接操作是异步的，轮询 `GET /api/wifi`，待 `target` 为空后检查 `connected`。

`POST /api/wifi/scan` 扫描附近网络，约 5 秒，按信号从强到弱排列，同名只留最强的，不含隐藏网络。正在连接时返回 503：

```json
[{"ssid":"Lab","rssi":-58},{"ssid":"Home","rssi":-71}]
```

`POST /api/ota` 接收应用镜像，写入成功后重启：

```sh
curl --data-binary @build/esp32c3-envmon.bin http://envmon.local/api/ota
```

## 开发

### 配置与调试

`idf.py menuconfig` 的 `envmon` 菜单可修改设备名和预设 Wi-Fi。设备名用于 BLE、主机名、mDNS 和热点名（追加 `-setup`），限 1～12 个 ASCII 字母、数字或连字符（`-`），首尾不能是连字符。开机时仅在已保存网络列表为空时导入预设凭据。**凭据会编译进固件，分发镜像时请使用未填凭据的干净构建。**

本地 `sdkconfig` 会覆盖 `sdkconfig.defaults`。修改默认配置后执行 `idf.py set-target esp32c3` 重新生成，原文件保存为 `sdkconfig.old`。

为给双 OTA 分区和内嵌网页留出空间，默认用 `-Os` 编译，断言和错误检查不打印详情。可用 `idf.py monitor` 自动解析回溯，或用 `riscv32-esp-elf-addr2line -e build/esp32c3-envmon.elf <地址>` 定位。单步调试时可在 `menuconfig` 中改回 `-Og` 并开启断言和错误日志。

### 模拟器回归测试

在仓库根目录用未预设 Wi-Fi 的默认配置构建。首次测试还需获取 `esp-emu` 发行包未附带的 Python 总线模块：

```sh
idf.py build merge-bin -o factory.bin
git clone --depth 1 --branch v1.6.0 https://github.com/espressif/esp-emulator.git tests/esp-emulator
```

**Linux（x86_64、ARM64）、macOS（Apple Silicon）和 Windows（WSL）**：将对应平台的 [esp-emu v1.6.0](https://github.com/espressif/esp-emulator/releases/tag/v1.6.0) 放入 `PATH`，用 Python 3.10+ 执行 `python3 -I tests/firmware.py`。Windows 可在 PowerShell 中构建，再从 WSL 的同一仓库目录运行测试。

**Intel Mac**：没有原生模拟器。下载 Linux x86_64 版，用 Docker 运行，将 `/path/to/esp-emu` 换成解压后的可执行文件路径：

```sh
docker run --rm --network none -v "$PWD:/project:ro" -w /project \
  -v "/path/to/esp-emu:/usr/local/bin/esp-emu:ro" \
  python:3.12-slim python3 -I tests/firmware.py
```

测试通过回环端口访问模拟器，不写入开发板：

- 传感器：用虚拟 I²C 固定样本核对 15 种组合的识别、读数和温湿度来源，另测热插拔、CRC 错误恢复、SCD30 校准指令和 SCD40/41 提前校准返回 409。
- 时间与历史：核对时区保存、无效设置和夏令时切换，验证跨日重启后保留的分钟记录、聚合时跳过缺测值，以及写入第 51 天时淘汰最早一天。
- 配网和 OTA：核对配网后关闭热点。将同一固件上传到另一分区，验证取得 IP 前复位会回滚、取得 IP 后复位保留新分区。
- 屏幕：从 SPI 数据还原三种尺寸的可见区，检查 BOOT 翻页、配网提示和语言切换，核对方屏旋转时的行偏移、方向指令和重启后生效的色序。

设置 `ENVMON_SCREENSHOTS` 为已有的空目录，可导出三种尺寸的首页和系统页。默认尺寸为 `home.png` 和 `system.png`，其余文件名带 `-240` 或 `-320` 后缀。只测屏幕时执行 `python3 -I tests/firmware.py -k test_display`。用 Docker 导出时，在镜像名前加 `-v "/path/to/output:/out" -e ENVMON_SCREENSHOTS=/out`。

### 修改引脚

[board.yaml](board.yaml) 的 `signals` 与[引脚头文件](components/board/include/board_pins.h)一一对应：信号名加 `ENVMON_` 前缀，`ioN` 对应 `GPIO_NUM_N`。改默认接线时同步更新[接线图](docs/wiring.svg)和两版 README，与引脚定义一起提交；修改 I²C、屏幕 CS/DC 或按键引脚时，同步调整 `tests/firmware.py` 中 `SensorBus` 和 `Screen` 的接线。引脚取舍见 [ESP32-C3 GPIO 速查](https://lsun.net/posts/esp32-c3-gpio/)。

使用 `pinplan` 时，在仓库根目录校验并生成头文件：

```sh
pinplan validate board.yaml --chip esp32c3
pinplan fw board.yaml -o components/board/include/board_pins.h
pinplan scan board.yaml components
pinplan scan board.yaml main
```

### 代码结构

`main/` 负责启动各组件。其余代码位于 `components/`：

| 组件 | 职责 |
|---|---|
| `board` | 传感器、屏幕和按键共用的 GPIO 定义 |
| `sensors`、`readings` | I²C 驱动与采样任务写入最新读数，输出组件从 `readings` 读取 |
| `ble_adv` | NimBLE 广播，仅启用 broadcaster 角色 |
| `wifi` | 网络存储、扫描、重连、配网热点和 mDNS |
| `devtime`、`history` | SNTP 和浏览器校时、时区换算、历史样本存储与查询 |
| `comfort` | 季节设置和舒适区计算 |
| `display` | ST7789 驱动、读数页、系统页和按键控制 |
| `webui` | HTTP 接口和网页。CMake 将 `lang.js` 内联到 HTML，再用 `EMBED_FILES` 将网页和数字字体嵌入固件 |

### 屏幕字体

`components/display/fonts/` 中每个 `.c` 文件头部记录了 `lv_font_conv` 的转换参数，`--lv-font-name` 和 `--lv-fallback` 需要 1.5.3 或更新版本。LVGL 只启用 label 和 image 控件，配置见 `sdkconfig.defaults`。

- 数字用 Barlow Semi Condensed（大字 600、小字 500）。转换前用 `pyftfeatfreeze -f tnum 原字体.ttf 输出.ttf` 固定等宽数字，否则时钟换秒时会跳动。
- 汉字用 Noto Sans SC 16 px，只包含界面用字。从可变字体生成静态字重时，分别用 `fonttools varLib.instancer 字体.ttf wght=400` 和 `wght=500`。

## 许可证

项目源码采用 [MIT 许可证](LICENSE)。[Barlow Semi Condensed](components/webui/www/OFL-Barlow.txt) 和 [Noto Sans SC](components/display/fonts/OFL-NotoSansSC.txt) 字体及其子集采用 SIL OFL 1.1。分发固件时请附上字体及所用第三方组件要求的版权和许可声明。
