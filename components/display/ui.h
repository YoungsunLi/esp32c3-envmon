// 屏幕页面：首页是三张读数卡，系统页是网络和设备信息。
#pragma once

#include <stdbool.h>

// 都要在持有 LVGL 锁时调用
void ui_create(void);
void ui_update(bool english);
// 下一页，到头循环
void ui_next_page(void);
