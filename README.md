# esp32c3-envmon

ESP32-C3 环境监测固件，基于 ESP-IDF v6.1。

## 硬件

ESP32-C3，4MB flash。引脚取舍依据：[ESP32-C3 GPIO 速查](https://lsun.net/posts/esp32-c3-gpio/)。

I2C 总线 100 kHz：

| 信号 | ESP32-C3 引脚 |
|---|---|
| SCL | GPIO3 |
| SDA | GPIO4 |

| 传感器 | 地址 | 说明 |
|---|---|---|
| SHT41 | 0x44 | 温湿度 |
| SCD30 | 0x61 | CO2、温湿度；上电后需最多 2 s 才应答，时钟拉伸最长 150 ms |

## BLE 广播

设备名 `envmon`，以 [BTHome v2](https://bthome.io/format/) 明文格式每秒广播一次温度、湿度、CO2，不可连接。Home Assistant 的 BTHome 集成会自动发现；缺失的值不会出现在广播里。

## Wi-Fi

STA 模式，凭据在 `idf.py menuconfig` 的 `envmon` 菜单里填，只存在本地 `sdkconfig`；SSID 留空则 Wi-Fi 不启动。掉线自动重连。主机名和 mDNS 名都是设备名，默认 `envmon`，可用 `envmon.local` 访问。

## 网页

浏览器打开 `http://envmon.local/`（或设备 IP）：读数（含露点和近 24 小时极值）与趋势、传感器设置、固件更新、网络状态，手机和电脑都可用。页面是单个 HTML 嵌在固件里，不依赖外网；数字字体是 Barlow Semi Condensed 的子集（OFL，许可见 `components/webui/www/OFL-Barlow.txt`），屏幕将来用同一字体。

## HTTP 接口

`GET /api/readings` 返回最新读数，缺失值为 `null`：

```
{"temp_c":27.84,"rh":60.8,"co2_ppm":1220}
```

`GET /api/history?range=1h|1d|3d|7d|30d|all` 返回该范围内均分成最多 300 个桶的平均值，桶内没有样本为 `null`：

```
{"t0":1757116800,"step":288.0,"co2":[851,…],"temp":[27.84,…],"rh":[60.8,…]}
```

`GET /api/status` 返回设备名、版本、编译时间、运行分区、运行秒数、空闲堆、已存历史天数、设备时间与来源（`sntp` / `browser` / `null`）、SSID、IP、RSSI。

`POST /api/time` 请求体为 Unix 秒数，没有外网时由浏览器校时。

`GET /api/settings` 返回 SCD30 的自动校准与海拔（没接时为 `null`）和季节舒适区：

```
{"scd30":{"asc":false,"altitude_m":0},"season":"auto"}
```

`POST /api/settings` 请求体为同样结构的 JSON，字段都可选：`asc`、`altitude_m`（0~5000）、`season`（`auto` / `summer` / `winter`）。前两项写进 SCD30 自己的 NVM，季节存设备 NVS。

`POST /api/scd30/frc` 请求体 `{"ppm":420}`，以当前读数为该浓度做强制校准，会覆盖自动校准学到的参数。

`POST /api/sht4x/heat` 给 SHT41 加热 1 秒恢复湿度精度；之后一分钟温湿度为 `null`，传感器还热着。

`POST /api/ota` 请求体为固件镜像，写入后重启。新固件连上 Wi-Fi 才确认有效，否则下次复位回滚到旧版：

```
curl --data-binary @build/esp32c3-envmon.bin http://envmon.local/api/ota
```

接口没有鉴权，只在可信局域网内用。

## 历史数据

对上时间后每分钟把读数的平均值写进 `storage` 分区（littlefs）：每个样本 10 字节，按天分文件，最多保留 50 天，超出删最旧的。时间来自 SNTP（ntp.aliyun.com、cn.pool.ntp.org，时区固定东八区），没有外网时网页会推送浏览器时间。

## 代码结构

- `main/`：装配层，按顺序启动各组件。
- `components/readings/`：最新一组读数，传感器写、各输出读，输出方不依赖具体传感器。
- `components/sensors/`：传感器驱动和读取任务，对外头文件在 `include/`；`sensors.c` 建总线、每秒读一次写进 readings、提供设置接口，`sensirion.c` 是两颗 Sensirion 芯片共用的帧格式。
- `components/ble_adv/`：NimBLE 广播，只启用 broadcaster 角色。
- `components/devtime/`：SNTP 对时与浏览器校时。
- `components/history/`：历史样本的存储与查询，littlefs 是 `joltwallet/littlefs` 管理组件。
- `components/webui/`：HTTP 服务和网页，`www/` 里的页面与字体经 EMBED_FILES 编译进固件。
- `components/wifi/`：Wi-Fi STA 连接与 mDNS，mDNS 是 `espressif/mdns` 管理组件，版本锁在 `dependencies.lock`。

## 命令

先激活 ESP-IDF 环境（Windows 上是 `. C:\Espressif\tools\Microsoft.v6.1.PowerShell_profile.ps1`）。

| 命令 | 用途 |
|---|---|
| `idf.py build` | 编译 |
| `idf.py -p <PORT> flash monitor` | 烧写并看串口 |
| `idf.py set-target esp32c3` | 改过 `sdkconfig.defaults` 后重新生成 `sdkconfig`，旧文件存为 `sdkconfig.old` |
| `idf.py menuconfig` | 填 Wi-Fi 凭据、改设备名（`envmon` 菜单），或临时改配置；只改本地 `sdkconfig`，不入库 |

`sdkconfig` 由 `sdkconfig.defaults` 生成，已有的 `sdkconfig` 会压住新默认值，所以改 defaults 后必须重新生成。

## 运行

串口每秒打印一行读数，SCD30 每 2 s 才出新值，没有有效值时显示 `nan`：

```
I (1217) sensors: 27.92 C 61.6 %RH 1013 ppm
```

启动时 NimBLE 会打一条 `Failed to persist local IRK`：没有配置密钥存储，纯广播用不到，可忽略。
