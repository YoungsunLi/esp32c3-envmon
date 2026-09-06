// HTTP 服务：/api/readings 返回最新读数 JSON。
#pragma once

// 需要网络栈已初始化（wifi_start 成功之后）
void webui_start(void);
