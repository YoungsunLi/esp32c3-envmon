# esp32c3-envmon

ESP32-C3 环境监测固件，基于 ESP-IDF v6.1。

## 硬件

ESP32-C3，4MB flash。接线见 [board.yaml](board.yaml) 的 `signals`（`io3` 即 GPIO3）。引脚取舍依据：[ESP32-C3 GPIO 速查](https://lsun.net/posts/esp32-c3-gpio/)。

两颗传感器共用 100 kHz I2C 总线（`SCL`、`SDA`）：

| 传感器 | 地址 | 说明 |
|---|---|---|
| SHT41 | 0x44 | 温湿度 |
| SCD30 | 0x61 | CO2、温湿度；上电后需最多 2 s 才应答，时钟拉伸最长 150 ms |

两个传感器都可热插拔：拔掉后对应读数为 `nan`，接上后一两秒内恢复。

屏幕用 1.69 英寸 240×280 的 ST7789 圆角 IPS 屏。屏上的 SCL、SDA 是 SPI 的 `LCD_SCLK`、`LCD_MOSI`，不要接到 I2C 总线；RES 接 `LCD_RST`，其余按 `LCD_` 后的名称接线。SPI 跑 80 MHz 时，时钟、数据和片选要走 IOMUX。RES 用的 GPIO2 是启动引脚，板上要有上拉（开发板一般自带）。

这种屏用的是 ST7789 240×320 显存中间的 280 行（偏移 20），IPS 模组要开颜色反转（默认开着，设置页可关）。版面只为这一种屏设计，坐标是绝对像素。

按键（`BUTTON`）用开发板的 BOOT 键，内部上拉，按下拉低。GPIO9 是启动引脚，复位时按住会进下载模式。

改接线时编辑 `board.yaml`，在仓库根目录用 `pinplan` 校验并重新生成头文件，二者一起提交。正常编译不需要安装 `pinplan`。

```sh
pinplan validate board.yaml --chip esp32c3
pinplan fw board.yaml -o components/board/include/board_pins.h
pinplan scan board.yaml .
```

## BLE 广播

设备名 `envmon`，以 [BTHome v2](https://bthome.io/format/) 明文格式每秒广播一次温度、湿度、CO2，不可连接。Home Assistant 的 BTHome 集成会自动发现；缺失的值不会出现在广播里。

## Wi-Fi

最多保存 5 个网络，存在设备 NVS 里，在网页的网络页管理。开机和掉线时先扫描，在附近能搜到的已保存网络里按信号从强到弱依次试，扫不到的（隐藏网络）最后盲试；一个都连不上就开热点 `envmon-setup`（开放网络），手机连上后打开 `http://192.168.4.1/` 就是同一个页面，每 30 秒再试一轮，连上后 10 秒关掉热点。网页上"保存并连接"或"连接"会立即尝试那个网络，连不上退回按信号强度选。

`idf.py menuconfig` 的 `envmon` 菜单里的 Wi-Fi 凭据只是种子：开机时列表为空才会填进去，之后改动都在网页上。留空则首次开机直接开热点。

主机名、mDNS 名和热点名都由设备名派生，默认 `envmon`：局域网里用 `envmon.local` 访问，热点叫 `envmon-setup`。

## 网页

浏览器打开 `http://envmon.local/`（或设备 IP）：读数（含露点和近 24 小时极值）与趋势、传感器设置、固件更新、网络管理，手机和电脑都可用。页面是单个 HTML 嵌在固件里，不依赖外网；数字字体是 Barlow Semi Condensed 的子集（OFL，许可见 `components/webui/www/OFL-Barlow.txt`），屏幕上的数字是同一款字体。

## 屏幕

顶部时钟（带秒、星期、日期）和底部带子常驻：没连上网时底部是琥珀色的热点或连接提示，否则是页码点。第一页：二氧化碳、温度、湿度三张卡（数字、状态词、轨道和游标、舒适区边界），颜色、档位、舒适区和网页一致。系统页：网络（SSID、IP、主机名、信号）和设备（版本、已运行、空闲内存、历史天数、对时来源）。按键短按翻页，长按 0.5 秒熄屏，熄屏后按一下点亮；熄屏和网页设置页的"点亮"是同一个开关。亮度与夜间亮度（背光 PWM）、180° 旋转、颜色反转在网页设置页调。

字体是 LVGL 位图：数字用 Barlow Semi Condensed（大字 600、小字 500，60/40/34/28/16 px，转换前先用 `pyftfeatfreeze -f tnum 原字体.ttf 输出.ttf` 把等宽数字特性冻结进字体，否则位图字体拿到的是比例数字，时钟会跳），汉字用 Noto Sans SC 16 px 两个字重，只含用到的字（Google Fonts 只给可变字体，先用 `fonttools varLib.instancer 字体.ttf wght=400` 和 `wght=500` 取出静态字重），`components/display/fonts/` 里每个 `.c` 文件头部写着生成它的 `lv_font_conv` 参数（`--lv-font-name` 和 `--lv-fallback` 要 1.5.3 以上）；两款字体都是 OFL，许可见同目录和 `components/webui/www/`。LVGL 只编了 label 和 image 两个控件（见 `sdkconfig.defaults`）。

## HTTP 接口

`GET /api/readings` 返回最新读数，缺失值为 `null`：

```
{"temp_c":27.84,"rh":60.8,"co2_ppm":1220}
```

`GET /api/history?range=1h|1d|3d|7d|30d|all` 返回该范围内均分成最多 300 个桶的平均值，桶内没有样本为 `null`：

```
{"t0":1757116800,"step":288.0,"co2":[851,…],"temp":[27.84,…],"rh":[60.8,…]}
```

`GET /api/status` 返回设备名、版本、编译时间、运行分区、运行秒数、空闲堆、已存历史天数、设备时间与来源（`sntp` / `browser` / `null`）、SSID、IP、RSSI（没连上时三项为 `null`）、热点是否开着（`ap`）。

`POST /api/time` 请求体为 Unix 秒数，没有外网时由浏览器校时。

`GET /api/settings` 返回 SCD30 的自动校准与海拔（没接时为 `null`）、季节舒适区和屏幕设置：

```
{"scd30":{"asc":false,"altitude_m":0},"season":"auto","screen":{"on":true,"brightness":70,"night_brightness":20,"night_from":22,"night_to":7,"flip":false,"invert":true}}
```

`POST /api/settings` 请求体为 JSON，字段都可选：`asc`、`altitude_m`（0~5000）、`season`（`auto` / `summer` / `winter`），以及屏幕的 `on`、`brightness`、`night_brightness`（0~100）、`night_from`、`night_to`（整点 0~23，夜间时段可跨午夜，相同则不启用）、`flip`、`invert`（布尔）。前两项写进 SCD30 自己的 NVM，其余存设备 NVS，屏幕设置立即生效。

`POST /api/scd30/frc` 请求体 `{"ppm":420}`，以当前读数为该浓度做强制校准，会覆盖自动校准学到的参数。

`POST /api/sht4x/heat` 给 SHT41 加热 1 秒恢复湿度精度；之后一分钟温湿度为 `null`，传感器还热着。

`GET /api/wifi` 返回已保存的网络。`target` 是正在处理的网络，空字符串表示空闲；`last` 是上次连接的 Unix 秒数，没连过为 0：

```
{"target":"","ap":false,"saved":[{"ssid":"Lab","connected":true,"last":1757116800}]}
```

`POST /api/wifi` 请求体 `{"ssid":"Lab","password":"…"}` 保存（同名覆盖密码）并立即尝试连接，密码留空表示开放网络；`POST /api/wifi/connect` 和 `POST /api/wifi/delete` 请求体 `{"ssid":"Lab"}`，正连着或正在连的网络不能删。这些接口只把请求交给后台任务就返回，结果要轮询 `/api/wifi` 看 `target` 何时变空。

`POST /api/wifi/scan` 扫描附近的网络，约 5 秒（和 BLE 共用射频），按信号从强到弱、同名只留最强的、不含隐藏网络；正在连接时返回 503：

```
[{"ssid":"Lab","rssi":-58},{"ssid":"Home","rssi":-71}]
```

`POST /api/ota` 请求体为固件镜像，写入后重启。新固件连上 Wi-Fi 才确认有效，否则下次复位回滚到旧版：

```
curl --data-binary @build/esp32c3-envmon.bin http://envmon.local/api/ota
```

接口没有鉴权，只在可信局域网内用。

## 历史数据

对上时间后每分钟把读数的平均值写进 `storage` 分区（littlefs）：每个样本 10 字节，按天分文件，最多保留 50 天，超出删最旧的。时间来自 SNTP（ntp.aliyun.com、cn.pool.ntp.org，时区固定东八区），没有外网时网页会推送浏览器时间。

## 代码结构

- `main/`：装配层，按顺序启动各组件，屏幕最后启动。
- `components/readings/`：最新一组读数，传感器写、各输出读，输出方不依赖具体传感器。
- `components/sensors/`：传感器驱动和读取任务，对外头文件在 `include/`；`sensors.c` 建总线、每秒读一次写进 readings、提供设置接口，`sensirion.c` 是两颗 Sensirion 芯片共用的帧格式。
- `components/ble_adv/`：NimBLE 广播，只启用 broadcaster 角色。
- `components/devtime/`：SNTP 对时与浏览器校时。
- `components/history/`：历史样本的存储与查询，littlefs 是 `joltwallet/littlefs` 管理组件。
- `components/comfort/`：季节设置（存 NVS）和当前生效的舒适区，网页和屏幕共用。
- `components/display/`：屏幕驱动（`esp_lcd` + `esp_lvgl_port`）和第一页版面，`fonts/` 是生成的位图字体。
- `components/webui/`：HTTP 服务和网页，`www/` 里的页面与字体经 EMBED_FILES 编译进固件。
- `components/wifi/`：多组 Wi-Fi 的存储、扫描与连接任务、配网热点、mDNS；mDNS 是 `espressif/mdns` 管理组件，版本锁在 `dependencies.lock`。

## 命令

先激活 ESP-IDF 环境（Windows 上是 `. C:\Espressif\tools\Microsoft.v6.1.PowerShell_profile.ps1`）。

| 命令 | 用途 |
|---|---|
| `idf.py build` | 编译 |
| `idf.py -p <PORT> flash monitor` | 烧写并看串口 |
| `idf.py set-target esp32c3` | 改过 `sdkconfig.defaults` 后重新生成 `sdkconfig`，旧文件存为 `sdkconfig.old` |
| `idf.py menuconfig` | 填首次开机用的 Wi-Fi 凭据、改设备名（`envmon` 菜单），或临时改配置；只改本地 `sdkconfig`，不入库 |

`sdkconfig` 由 `sdkconfig.defaults` 生成，已有的 `sdkconfig` 会压住新默认值，所以改 defaults 后必须重新生成。

整个固件按 `-Os` 编译，断言和 `ESP_ERROR_CHECK` 静默，驱动里 `ESP_RETURN_ON_ERROR` 那类报错日志也关了，把 flash 留给 OTA 和页面。要单步调试时在 `menuconfig` 里临时把优化等级改回 `-Og`、断言和检查改回打印，只动本地 `sdkconfig`。代价是出错时串口只有 abort 的地址，没有文件名、表达式和错误名，要用 `idf.py monitor`（自动解析）或 `riscv32-esp-elf-addr2line -e build/esp32c3-envmon.elf <地址>` 定位。

## 运行

串口每秒打印一行读数，SCD30 每 2 s 才出新值，没有有效值时显示 `nan`：

```
I (1217) sensors: 27.92 C 61.6 %RH 1013 ppm
```

启动时 NimBLE 会打一条 `Failed to persist local IRK`：没有配置密钥存储，纯广播用不到，可忽略。
