// 以 BTHome v2 格式把 readings 广播出去，Home Assistant 等可免配置接收。
#pragma once

// 启动 BLE 协议栈并开始不可连接广播，每秒刷新一次数据
void ble_adv_start(void);
