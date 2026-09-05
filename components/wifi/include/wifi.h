// STA 模式连到 menuconfig 里配置的 Wi-Fi，掉线自动重连，主机名和 mDNS 名都是设备名。
#pragma once

// 没配置 SSID 时只记一条警告，Wi-Fi 保持关闭
void wifi_start(void);
