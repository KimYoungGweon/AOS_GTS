/*
 * gfc_hw.h — 보드 하드웨어 계층 (펌프 FET · TVOC ADC · 버튼 · 부저)
 *
 * Phase 1 의 gfc_uart.c(STM32 게이트웨이)를 대체한다. 같은 자리에서
 * 같은 정보를 내놓도록 만들어 gfc_ctrl.c / gts_gfc_fw.c 의 수정을
 * 최소화했다.
 *
 * 옮겨 온 STM32 동작 (DOC/GasFlowCTL_V2, MyCTL.c)
 *   - Pump_Value_Control : SET 와 OSET 가 다를 때만 FET 갱신
 *   - GasSensor_Read     : 250 ms 마다 ADC 2ch, 5샘플 이동평균
 *   - BTN1/BTN2          : 누르면 Pump1/Pump2 토글 (500 ms 재입력 금지)
 *   - Buzzer_On(50)      : 부팅 비프
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** 보드에서 읽어 온 최신 상태 (스냅샷) */
typedef struct {
    uint8_t  pump1, pump2, pump3;   /* FET1/2/3 현재 출력                */
    uint16_t raw1, raw2;            /* CH1/CH2 12bit ADC raw (이동평균) */
    float    volt1, volt2;          /* 교정된 전압 [V]                   */
    uint16_t co2_1, co2_2;          /* 미사용(0) — UDP 필드 호환용        */
    bool     link_ok;               /* 하드웨어 정상 (항상 true)         */
    bool     adc_cal;               /* ADC 교정(eFuse) 적용 여부         */
    uint32_t samples;               /* 누적 ADC 샘플 수                  */
} gfc_hw_state_t;

/** 버튼 눌림 콜백. idx = 0(BTN1) / 1(BTN2). 하드웨어 태스크에서 불린다. */
typedef void (*gfc_hw_btn_cb_t)(int idx);

/** GPIO/ADC 초기화 + 센서/버튼 태스크 기동. 부팅 시 1회. */
bool gfc_hw_init(void);

/** 버튼 콜백 등록 (NULL 이면 무시). */
void gfc_hw_set_btn_cb(gfc_hw_btn_cb_t cb);

/** Pump1/2/3 출력 (FET1/2/3). 값이 같으면 핀을 건드리지 않는다. */
bool gfc_hw_pump_set(uint8_t p1, uint8_t p2, uint8_t p3);

/** 최신 스냅샷 복사 (락 내부 처리). */
void gfc_hw_get(gfc_hw_state_t *out);

/** 부저 ms 동안 On (논블로킹, esp_timer). */
void gfc_hw_buzzer(uint32_t ms);

/** raw(12bit) → 전압 [V]. 교정 불가 시의 폴백 환산. */
float gfc_hw_raw_to_volt(uint16_t raw);

#ifdef __cplusplus
}
#endif
