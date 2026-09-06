// HTTP 服务：读数、历史、状态、校时、网络、OTA 接口，见 README。局域网内使用，无鉴权。
#pragma once

// 需要网络栈已初始化（wifi_start 之后）
void webui_start(void);
