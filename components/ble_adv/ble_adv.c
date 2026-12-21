#include "ble_adv.h"

#include <math.h>
#include <stdlib.h>

#include "esp_log.h"
#include "host/ble_gap.h"
#include "host/ble_hs.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "readings.h"
#include "sdkconfig.h"

static const char *TAG = "ble_adv";

// BTHome v2 明文格式，见 https://bthome.io/format/
#define BTHOME_UUID16 0xFCD2
#define BTHOME_DEVICE_INFO 0x40     // bit7..5 = 版本 2，bit0 = 0 未加密
#define BTHOME_OBJ_TEMPERATURE 0x02 // sint16，0.01 °C
#define BTHOME_OBJ_HUMIDITY 0x03    // uint16，0.01 %
#define BTHOME_OBJ_CO2 0x12         // uint16，ppm

#define REFRESH_MS 1000

// 31 字节减去 Flags（3）、满载服务数据（14）和名称字段头（2）。
#define NAME_LEN (sizeof CONFIG_ENVMON_DEVICE_NAME - 1)
_Static_assert(NAME_LEN <= 12, "BLE device name must not exceed 12 bytes");
static struct ble_npl_callout refresh;

// 写入一个"对象 id + 16 位小端值"，值缺失时不写
static size_t put_object(uint8_t *out, uint8_t id, float value, float scale)
{
    if (isnan(value)) {
        return 0;
    }
    int32_t v = lroundf(value * scale);
    out[0] = id;
    out[1] = v;
    out[2] = v >> 8;
    return 3;
}

static void update_adv_data(void)
{
    readings_t r = readings_get();
    // 服务数据 = UUID（小端）+ 设备信息字节 + 测量对象，对象按 id 升序
    uint8_t svc[2 + 1 + 3 * 3] = {BTHOME_UUID16 & 0xFF, BTHOME_UUID16 >> 8, BTHOME_DEVICE_INFO};
    size_t len = 3;
    len += put_object(&svc[len], BTHOME_OBJ_TEMPERATURE, r.temp_c, 100);
    len += put_object(&svc[len], BTHOME_OBJ_HUMIDITY, r.rh, 100);
    len += put_object(&svc[len], BTHOME_OBJ_CO2, r.co2_ppm, 1);

    struct ble_hs_adv_fields fields = {
        .flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP,
        .svc_data_uuid16 = svc,
        .svc_data_uuid16_len = len,
        .name = (const uint8_t *)CONFIG_ENVMON_DEVICE_NAME,
        .name_len = NAME_LEN,
        .name_is_complete = 1,
    };
    int rc = ble_gap_adv_set_fields(&fields); // 广播进行中也可以直接换数据
    if (rc != 0) {
        ESP_LOGW(TAG, "set adv data failed: %d", rc);
    }
}

static void on_refresh(struct ble_npl_event *ev)
{
    update_adv_data();
    ble_npl_callout_reset(&refresh, ble_npl_time_ms_to_ticks32(REFRESH_MS));
}

// 协议栈就绪后回调，控制器复位重同步时会再次调用
static void on_sync(void)
{
    update_adv_data();
    struct ble_gap_adv_params params = {
        .conn_mode = BLE_GAP_CONN_MODE_NON,
        .disc_mode = BLE_GAP_DISC_MODE_GEN,
        .itvl_min = BLE_GAP_ADV_ITVL_MS(REFRESH_MS),
        .itvl_max = BLE_GAP_ADV_ITVL_MS(REFRESH_MS),
    };
    int rc = ble_gap_adv_start(BLE_OWN_ADDR_PUBLIC, NULL, BLE_HS_FOREVER, &params, NULL, NULL);
    if (rc != 0) {
        ESP_LOGE(TAG, "adv start failed: %d", rc);
        abort();
    }
    ble_npl_callout_reset(&refresh, ble_npl_time_ms_to_ticks32(REFRESH_MS));
}

static void host_task(void *arg)
{
    nimble_port_run();
}

void ble_adv_start(void)
{
    ESP_ERROR_CHECK(nimble_port_init());
    ble_hs_cfg.sync_cb = on_sync;
    // 刷新定时器挂在 host 事件队列上，所有 NimBLE 调用都在 host 任务里，不需要额外任务和锁
    ble_npl_callout_init(&refresh, nimble_port_get_dflt_eventq(), on_refresh, NULL);
    nimble_port_freertos_init(host_task);
}
