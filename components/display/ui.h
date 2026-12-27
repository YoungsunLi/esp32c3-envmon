// 屏幕页面：顶部时钟和底部提示常驻，第一页是三张读数卡，系统页是网络和设备信息。坐标是设计稿上的绝对像素。
#pragma once

#include <stdbool.h>

// 都要在持有 LVGL 锁时调用
void ui_create(void);
void ui_update(bool english);
// 下一页，到头循环
void ui_next_page(void);
