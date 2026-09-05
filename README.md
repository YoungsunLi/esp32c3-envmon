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

## 代码结构

- `main/`：装配层，启动各输出，循环读传感器写进 readings。
- `components/readings/`：最新一组读数，传感器写、各输出读，输出方不依赖具体传感器。
- `components/sensors/`：传感器驱动，对外头文件在 `include/`，`sensirion.c` 是两颗 Sensirion 芯片共用的帧解析。
- `components/ble_adv/`：NimBLE 广播，只启用 broadcaster 角色。

## 构建与烧写

激活 ESP-IDF 环境后：

```
idf.py build
idf.py -p <PORT> flash monitor
```

串口每秒打印一行读数，SCD30 每 2 s 才出新值，没有有效值时显示 `nan`：

```
I (1217) envmon: 27.92 C 61.6 %RH 1013 ppm
```

启动时 NimBLE 会打一条 `Failed to persist local IRK`：没有配置密钥存储，纯广播用不到，可忽略。
