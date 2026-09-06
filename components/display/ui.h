// 第一页：时钟、三个读数卡、底部的网络状态。坐标是设计稿上的绝对像素。
#pragma once

// 都要在持有 LVGL 锁时调用
void ui_create(void);
void ui_update(void);
