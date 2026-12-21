// HTTP 服务：读数、历史、状态、校时、网络、OTA 接口，见 README。局域网内使用，无鉴权。
#pragma once

// 请求可能在开始监听后立即到达，须先初始化网络、对时、历史、传感器和屏幕。
void webui_start(void);
