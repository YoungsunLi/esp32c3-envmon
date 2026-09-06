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

## HTTP 接口

`GET /api/readings` 返回最新读数，缺失值为 `null`：

```
{"temp_c":27.84,"rh":60.8,"co2_ppm":1220}
```

`POST /api/ota` 请求体为固件镜像，写入后重启。新固件连上 Wi-Fi 才确认有效，否则下次复位回滚到旧版：

```
curl --data-binary @build/esp32c3-envmon.bin http://envmon.local/api/ota
```

接口没有鉴权，只在可信局域网内用。

## 代码结构

- `main/`：装配层，启动各输出，循环读传感器写进 readings。
- `components/readings/`：最新一组读数，传感器写、各输出读，输出方不依赖具体传感器。
- `components/sensors/`：传感器驱动，对外头文件在 `include/`，`sensirion.c` 是两颗 Sensirion 芯片共用的帧解析。
- `components/ble_adv/`：NimBLE 广播，只启用 broadcaster 角色。
- `components/webui/`：HTTP 服务。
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
I (1217) envmon: 27.92 C 61.6 %RH 1013 ppm
```

启动时 NimBLE 会打一条 `Failed to persist local IRK`：没有配置密钥存储，纯广播用不到，可忽略。
