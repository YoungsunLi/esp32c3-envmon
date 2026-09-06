// STA 模式连到 menuconfig 里配置的 Wi-Fi，掉线自动重连，主机名和 mDNS 名都是设备名。
#pragma once

#include <stdbool.h>

// 没配置 SSID 时只记一条警告、返回 false，Wi-Fi 和网络栈都不启动
bool wifi_start(void);
