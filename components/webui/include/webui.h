// HTTP 服务：/api/readings 返回最新读数 JSON，/api/ota 接收固件。局域网内使用，无鉴权。
#pragma once

// 需要网络栈已初始化（wifi_start 成功之后）
void webui_start(void);
