/*
 * gfc_config.h — GFC (Gas Flow Controller) ESP32 단독 펌웨어 빌드 설정
 *
 * 규격: DOC/GTS_GFC_UDP.md (6~7장), DOC/GTS_GFC_ESP32_FW.md
 * 회로: FTLAB 서버 "FAIMS Gas Flow Control_D.kicad_sch" (id 11968)
 *
 * Phase 2 — STM32 를 없애고 ESP-WROOM-32 가 펌프 FET / 센서 ADC / 버튼 /
 * 부저를 직접 구동한다. UDP 규격은 Phase 1(gts_gfc_udp) 과 동일하므로
 * 서버 코드는 손대지 않는다.
 *
 * 보드/배선이 바뀌면 이 파일만 고친다.
 */
#pragma once

/* ── Wi-Fi ──────────────────────────────────────────────────────── */
/* 접속 정보는 wifi_secrets.h 로 분리했다 — git 에 올라가지 않는다.
 * 새 기계에서는 main/wifi_secrets.h.example 을 복사해 값을 채울 것. */
#include "wifi_secrets.h"

/* ── UDP ─────────────────────────────────────────────────────────────
 * 서버와 GFC 는 같은 LAN(192.168.0.x) 이다. 로컬 포트를 서버 포트와
 * 같은 5501 로 고정해 두면 서버가 (GFC IP, 5501) 로 언제든 하향 명령을
 * 보낼 수 있다.                                                     */
#define GFC_SERVER_IP           "192.168.0.6"
#define GFC_SERVER_PORT         5501
#define GFC_LOCAL_PORT          5501

/* ── 네트워크 식별 ★ ─────────────────────────────────────────────────
 * hostname = GFC_HOSTNAME_PREFIX + "-" + DID 두 자리 ("gts-gfc-07").
 * 기본값("espressif")이 겹치면 공유기가 두 보드에 같은 IP 를 줄 수 있다. */
#define GFC_HOSTNAME_PREFIX    "gts-gfc"

/* 고정 IP. 필요할 때만 1 로 바꾼다. 공유기 DHCP 풀 밖 주소를 고를 것. */
#define GFC_USE_STATIC_IP      0
#define GFC_STATIC_IP          "192.168.0.31"
#define GFC_STATIC_MASK        "255.255.255.0"
#define GFC_STATIC_GW          "192.168.0.1"
#define GFC_STATIC_DNS         "8.8.8.8"

/* ── 장치 주소 (DTYPE, DID) ─────────────────────────────────────────
 * DTYPE 2 = GFC. DID 는 1~20. 콘솔 P1 에서 고른 ID 와 같아야 한다.
 * DID 는 NVS 에 저장되며 USB 시리얼 콘솔로 바꾼다 (ID_Set_Util/id_util.py).
 * GFC_DID_DEFAULT 는 NVS 에 값이 없을 때만 쓰인다. 실제 값은 dev_id_get().
 * 0 = 미할당 — ID 를 설정하기 전에는 UDP 통신을 시작하지 않는다.        */
#define GFC_DTYPE               2
#define GFC_DID_DEFAULT         0

/* ── 펌웨어 식별 (HELLO) ────────────────────────────────────────── */
#define GFC_FW_MODEL            "GTS-GFC"
#define GFC_FW_VERSION          "1.0.0"     /* 1.x = ESP32 단독(Phase 2) */

/* ── 상향 주기 ──────────────────────────────────────────────────── */
#define GFC_HELLO_PERIOD_MS     10000   /* 서버가 재시작해도 다시 알림 */
#define GFC_SENSOR_PERIOD_MS    1000    /* SENSOR_DATA 주기 송신      */

/* ════════════════════════════════════════════════════════════════════
 * 핀맵 — 회로도 FAIMS Gas Flow Control_D (ESP-WROOM-32D, M_U1)
 *
 *   신호          모듈핀  GPIO   회로
 *   +12V_FET1      8     32    330R → FTK2306 게이트 (12V_SW1)  Active-High
 *   +12V_FET2      9     33    330R → FTK2306 게이트 (12V_SW2)
 *   +12V_FET3     10     25    330R → FTK2306 게이트 (12V_SW3)
 *   +12V_FET4     11     26    330R → FTK2306 게이트 (12V_SW4)  예비
 *   AD_Sens1       4     36    ADC1_CH0, 커넥터 직결 (분압 없음)
 *   AD_Sens2       5     39    ADC1_CH3, 커넥터 직결 (분압 없음)
 *   BTN1           6     34    10k 풀업, 누르면 Low (입력전용 핀)
 *   BTN2           7     35    10k 풀업, 누르면 Low (입력전용 핀)
 *   BZ_ON         12     27    330R → KTC2222 베이스 → 부저   Active-High
 *   RED           26      4    330R → LED                     Active-High
 *   GREEN         27     16    330R → LED                     Active-High
 *   SDA1/SCK1   33/36  21/22   I2C Sensor1 (SGP30 자리, 미사용)
 *   SDA2/SCK2   31/30  19/18   I2C Sensor2 (SGP30 자리, 미사용)
 *   TX0/RX0/IO0/EN              프로그래밍 (M_JTAG)
 *
 * ※ 32/33 은 Phase 1(gts_gfc_udp) 에서 LED 였다. 이 보드에서는 FET 다.
 * ════════════════════════════════════════════════════════════════════ */

/* 펌프 FET (STM32 의 DO_FET0/1/2_12V 에 해당) */
#define GFC_PIN_FET1            32      /* Pump1 */
#define GFC_PIN_FET2            33      /* Pump2 */
#define GFC_PIN_FET3            25      /* Pump3 (Pump2 종속, DOC U1) */
#define GFC_PIN_FET4            26      /* 예비 — 부팅 시 Off 고정 */

/* TVOC 센서 아날로그 입력 (STM32 의 PA0/PA1 ADC 에 해당) */
#define GFC_ADC_UNIT            1
#define GFC_ADC_CH1             0       /* ADC1_CH0 = GPIO36 (SENSOR_VP) */
#define GFC_ADC_CH2             3       /* ADC1_CH3 = GPIO39 (SENSOR_VN) */

/* 버튼 (STM32 의 PB0/PB1: BTN1→Pump1 토글, BTN2→Pump2 토글) */
#define GFC_PIN_BTN1            34
#define GFC_PIN_BTN2            35
#define GFC_BTN_ACTIVE_LEVEL    0       /* 풀업, 누르면 Low */
#define GFC_BTN_POLL_MS         10
#define GFC_BTN_DEBOUNCE_MS     30
#define GFC_BTN_REPEAT_GUARD_MS 500     /* STM32 와 같은 재입력 금지 시간 */

/* 부저 */
#define GFC_PIN_BUZZER          27
#define GFC_BZ_BOOT_MS          50      /* STM32 System_Init 의 Buzzer_On(50) */

/* LED (DOC 7.1 표시 규격은 그대로, 핀만 이동) */
#define GFC_PIN_LED_RED         4       /* 제어 동작 상태 */
#define GFC_PIN_LED_GREEN       16      /* 서버 연결 상태 */
#define GFC_LED_TICK_MS         100     /* 16bit 패턴 1비트씩 시프트  */

/* ── 센서 샘플링 (STM32 GasSensor_Read 와 동일: 250ms, 5샘플 이동평균) ── */
#define GFC_ADC_SAMPLE_MS       250
#define GFC_ADC_AVG_N           5
#define GFC_ADC_OVERSAMPLE      8       /* 1회 읽을 때 내부 평균 횟수 */

/* ADC 환산 — 센서 출력 ≤ 3.3V 전제 (분압 없음).
 * 교정(esp_adc_cali)이 되면 mV 를 그대로 쓰고, 안 되면 raw*VREF/4095. */
#define GFC_ADC_VREF            3.3f
#define GFC_ADC_FULL            4095.0f
#define GFC_ADC_DIVIDER         1.0f    /* 보드에 분압을 넣으면 (R1+R2)/R2 */

/* ── 주입 제어 기본값 (DOC 6.4 src_set_t) ───────────────────────── */
#define GFC_SRC_INIT_ON_SEC     30.0f
#define GFC_SRC_CYCLE_ON_SEC    1.0f
#define GFC_SRC_PERIOD_SEC      600.0f
#define GFC_CTRL_TICK_MS        100
