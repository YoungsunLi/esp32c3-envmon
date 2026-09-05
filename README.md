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

## 代码结构

- `main/`：装配层，建总线、初始化传感器、周期读取。
- `components/sensors/`：传感器驱动，对外头文件在 `include/`，`sensirion.c` 是两颗 Sensirion 芯片共用的帧解析。

## 构建与烧写

激活 ESP-IDF 环境后：

```
idf.py build
idf.py -p <PORT> flash monitor
```

串口每秒打印 SHT41 读数，SCD30 每 2 s 出一次新数据时打印：

```
I (1116) envmon: SHT41 31.05 C 61.1 %RH
I (2136) envmon: SHT41 31.06 C 61.1 %RH
I (2146) envmon: SCD30 851 ppm 30.26 C 69.9 %RH
```
