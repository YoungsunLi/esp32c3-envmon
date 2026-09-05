# esp32c3-envmon

ESP32-C3 环境监测固件，基于 ESP-IDF v6.1。

## 硬件

ESP32-C3，4MB flash。

## 构建与烧写

激活 ESP-IDF 环境后：

```
idf.py build
idf.py -p <PORT> flash monitor
```
