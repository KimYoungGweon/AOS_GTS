/*
 * gfc_hw.c — 보드 하드웨어 계층 구현
 *
 * 회로: FAIMS Gas Flow Control_D — 핀 번호는 전부 gfc_config.h 에 있다.
 */
#include "gfc_hw.h"
#include "gfc_config.h"

#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "driver/gpio.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "GFC-HW";

static SemaphoreHandle_t      s_lock;
static gfc_hw_state_t         s_st;
static gfc_hw_btn_cb_t        s_btn_cb;

static adc_oneshot_unit_handle_t s_adc;
static adc_cali_handle_t         s_cali;
static bool                      s_cali_ok;

static esp_timer_handle_t     s_bz_timer;

/* ── 펌프 ────────────────────────────────────────────────────────── */

bool gfc_hw_pump_set(uint8_t p1, uint8_t p2, uint8_t p3)
{
    p1 = p1 ? 1 : 0; p2 = p2 ? 1 : 0; p3 = p3 ? 1 : 0;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    /* STM32 Pump_Value_Control 과 동일 — 바뀐 채널만 쓴다 */
    if (s_st.pump1 != p1) gpio_set_level(GFC_PIN_FET1, p1);
    if (s_st.pump2 != p2) gpio_set_level(GFC_PIN_FET2, p2);
    if (s_st.pump3 != p3) gpio_set_level(GFC_PIN_FET3, p3);
    bool changed = (s_st.pump1 != p1 || s_st.pump2 != p2 || s_st.pump3 != p3);
    s_st.pump1 = p1; s_st.pump2 = p2; s_st.pump3 = p3;
    xSemaphoreGive(s_lock);

    if (changed) ESP_LOGI(TAG, "pump %d %d %d", p1, p2, p3);
    return true;
}

void gfc_hw_get(gfc_hw_state_t *out)
{
    if (!out) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *out = s_st;
    xSemaphoreGive(s_lock);
}

void gfc_hw_set_btn_cb(gfc_hw_btn_cb_t cb) { s_btn_cb = cb; }

float gfc_hw_raw_to_volt(uint16_t raw)
{
    return (float)raw * GFC_ADC_VREF / GFC_ADC_FULL * GFC_ADC_DIVIDER;
}

/* ── 부저 ────────────────────────────────────────────────────────── */

static void bz_off_cb(void *arg)
{
    (void)arg;
    gpio_set_level(GFC_PIN_BUZZER, 0);
}

void gfc_hw_buzzer(uint32_t ms)
{
    if (!s_bz_timer || ms == 0) return;
    esp_timer_stop(s_bz_timer);
    gpio_set_level(GFC_PIN_BUZZER, 1);
    esp_timer_start_once(s_bz_timer, (uint64_t)ms * 1000ULL);
}

/* ── ADC ─────────────────────────────────────────────────────────── */

static bool adc_init(void)
{
    adc_oneshot_unit_init_cfg_t ucfg = {
        .unit_id  = ADC_UNIT_1,
        .ulp_mode = ADC_ULP_MODE_DISABLE,
    };
    if (adc_oneshot_new_unit(&ucfg, &s_adc) != ESP_OK) {
        ESP_LOGE(TAG, "adc unit init failed");
        return false;
    }

    adc_oneshot_chan_cfg_t ccfg = {
        .atten    = ADC_ATTEN_DB_12,        /* 0 ~ 약 3.1 V */
        .bitwidth = ADC_BITWIDTH_12,        /* STM32 와 같은 12bit 스케일 */
    };
    ESP_ERROR_CHECK(adc_oneshot_config_channel(s_adc, GFC_ADC_CH1, &ccfg));
    ESP_ERROR_CHECK(adc_oneshot_config_channel(s_adc, GFC_ADC_CH2, &ccfg));

    /* ESP32(클래식)는 Line Fitting 교정 */
#if ADC_CALI_SCHEME_LINE_FITTING_SUPPORTED
    adc_cali_line_fitting_config_t lcfg = {
        .unit_id  = ADC_UNIT_1,
        .atten    = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_12,
    };
    s_cali_ok = (adc_cali_create_scheme_line_fitting(&lcfg, &s_cali) == ESP_OK);
#elif ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED
    adc_cali_curve_fitting_config_t cc = {
        .unit_id  = ADC_UNIT_1,
        .atten    = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_12,
    };
    s_cali_ok = (adc_cali_create_scheme_curve_fitting(&cc, &s_cali) == ESP_OK);
#endif
    ESP_LOGI(TAG, "adc ready ch%d/ch%d cal=%s", GFC_ADC_CH1, GFC_ADC_CH2,
             s_cali_ok ? "yes" : "no(raw*vref)");
    return true;
}

/** 한 채널을 GFC_ADC_OVERSAMPLE 회 읽어 평균 raw 를 돌려준다. */
static uint16_t adc_read_avg(int ch)
{
    uint32_t sum = 0;
    int n = 0;
    for (int i = 0; i < GFC_ADC_OVERSAMPLE; i++) {
        int v;
        if (adc_oneshot_read(s_adc, ch, &v) == ESP_OK) { sum += (uint32_t)v; n++; }
    }
    return n ? (uint16_t)(sum / (uint32_t)n) : 0;
}

static float adc_to_volt(uint16_t raw)
{
    if (s_cali_ok) {
        int mv = 0;
        if (adc_cali_raw_to_voltage(s_cali, raw, &mv) == ESP_OK)
            return (float)mv / 1000.0f * GFC_ADC_DIVIDER;
    }
    return gfc_hw_raw_to_volt(raw);
}

/* ── 센서 태스크 — STM32 GasSensor_Read (250 ms, 5샘플 이동평균) ──── */

static void sensor_task(void *arg)
{
    (void)arg;
    uint16_t buf1[GFC_ADC_AVG_N] = {0}, buf2[GFC_ADC_AVG_N] = {0};
    uint8_t  idx = 0, filled = 0;

    while (1) {
        buf1[idx] = adc_read_avg(GFC_ADC_CH1);
        buf2[idx] = adc_read_avg(GFC_ADC_CH2);
        idx = (uint8_t)((idx + 1) % GFC_ADC_AVG_N);
        if (filled < GFC_ADC_AVG_N) filled++;

        uint32_t s1 = 0, s2 = 0;
        for (int i = 0; i < filled; i++) { s1 += buf1[i]; s2 += buf2[i]; }
        uint16_t r1 = (uint16_t)(s1 / filled);
        uint16_t r2 = (uint16_t)(s2 / filled);

        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_st.raw1  = r1;
        s_st.raw2  = r2;
        s_st.volt1 = adc_to_volt(r1);
        s_st.volt2 = adc_to_volt(r2);
        s_st.samples++;
        xSemaphoreGive(s_lock);

        vTaskDelay(pdMS_TO_TICKS(GFC_ADC_SAMPLE_MS));
    }
}

/* ── 버튼 태스크 — 디바운스 + 눌림 에지에서 1회 토글 ──────────────────
 *
 * STM32 는 500 ms 마다 레벨을 봐서 눌려 있으면 토글했다 (누르고 있으면
 * 0.5 초마다 반복 토글). 여기서는 눌림 에지에서만 한 번 토글하고,
 * 다음 입력은 GFC_BTN_REPEAT_GUARD_MS 뒤에 받는다 — 꾹 눌러도 한 번이다.
 */
static void button_task(void *arg)
{
    (void)arg;
    const gpio_num_t pins[2] = { GFC_PIN_BTN1, GFC_PIN_BTN2 };
    uint8_t  stable[2] = {1, 1};        /* 디바운스된 레벨 (1=떼짐) */
    uint8_t  last[2]   = {1, 1};
    uint16_t same_ms[2] = {0, 0};
    int64_t  guard_until[2] = {0, 0};

    while (1) {
        vTaskDelay(pdMS_TO_TICKS(GFC_BTN_POLL_MS));
        int64_t now = esp_timer_get_time() / 1000;

        for (int i = 0; i < 2; i++) {
            uint8_t lv = (uint8_t)gpio_get_level(pins[i]);
            if (lv == last[i]) {
                if (same_ms[i] < 1000) same_ms[i] += GFC_BTN_POLL_MS;
            } else {
                last[i] = lv; same_ms[i] = 0;
            }
            if (same_ms[i] >= GFC_BTN_DEBOUNCE_MS && stable[i] != lv) {
                stable[i] = lv;
                bool pressed = (lv == GFC_BTN_ACTIVE_LEVEL);
                if (pressed && now >= guard_until[i]) {
                    guard_until[i] = now + GFC_BTN_REPEAT_GUARD_MS;
                    ESP_LOGI(TAG, "BTN%d pressed", i + 1);
                    if (s_btn_cb) s_btn_cb(i);
                }
            }
        }
    }
}

/* ── 초기화 ──────────────────────────────────────────────────────── */

bool gfc_hw_init(void)
{
    s_lock = xSemaphoreCreateMutex();
    memset(&s_st, 0, sizeof(s_st));
    s_st.link_ok = true;

    /* 출력: FET1~4, 부저 — 전부 Off 로 시작 */
    gpio_config_t out = {
        .pin_bit_mask = (1ULL << GFC_PIN_FET1) | (1ULL << GFC_PIN_FET2) |
                        (1ULL << GFC_PIN_FET3) | (1ULL << GFC_PIN_FET4) |
                        (1ULL << GFC_PIN_BUZZER),
        .mode         = GPIO_MODE_OUTPUT,
        .pull_up_en   = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&out));
    gpio_set_level(GFC_PIN_FET1, 0);
    gpio_set_level(GFC_PIN_FET2, 0);
    gpio_set_level(GFC_PIN_FET3, 0);
    gpio_set_level(GFC_PIN_FET4, 0);
    gpio_set_level(GFC_PIN_BUZZER, 0);

    /* 입력: 버튼 — GPIO34/35 는 내부 풀업이 없다. 보드의 10k 풀업에 의존 */
    gpio_config_t in = {
        .pin_bit_mask = (1ULL << GFC_PIN_BTN1) | (1ULL << GFC_PIN_BTN2),
        .mode         = GPIO_MODE_INPUT,
        .pull_up_en   = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&in));

    /* 부저 Off 타이머 */
    const esp_timer_create_args_t ta = {
        .callback = bz_off_cb, .name = "gfc_bz",
    };
    ESP_ERROR_CHECK(esp_timer_create(&ta, &s_bz_timer));

    if (!adc_init()) return false;
    s_st.adc_cal = s_cali_ok;

    xTaskCreate(sensor_task, "gfc_adc", 3072, NULL, 4, NULL);
    xTaskCreate(button_task, "gfc_btn", 2048, NULL, 4, NULL);

    gfc_hw_buzzer(GFC_BZ_BOOT_MS);      /* STM32 System_Init 과 동일 */

    ESP_LOGI(TAG, "hw ready FET=%d/%d/%d(%d) ADC=36/39 BTN=%d/%d BZ=%d",
             GFC_PIN_FET1, GFC_PIN_FET2, GFC_PIN_FET3, GFC_PIN_FET4,
             GFC_PIN_BTN1, GFC_PIN_BTN2, GFC_PIN_BUZZER);
    return true;
}
