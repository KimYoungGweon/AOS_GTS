#ifndef __AIN__
#define __AIN__

#ifdef __AIN_H__
	#define EXT_AIN
#else
	#define EXT_AIN extern
#endif
#include "mType.h"

#include "stm32g4xx_hal.h"
#include <stdint.h>

/* =========================================================
 * AIN — STM32G474 내장 ADC1  (2026-12-14, V3 보드 AOS_MAIN_CTL_V3)
 *
 *  V2 의 MCP3202(SPI, 12-bit, VREF +5V_A) 를 대체한다.
 *    VREF+ = +2.5V_R (외부 기준, 핀 28). 각 입력은 보드에서 분압/증폭되어
 *    0~2.5 V 로 들어온다 → 결과는 V2 와 같은 12-bit(0~4095) 스케일.
 *
 *  채널 (회로자산 [12244] M_U1 / [12243] ANALOG)
 *    PA0 ADC1_IN1 = ADC_ION   ← Ion_Sens ÷2 (10k/10k)       — V2 MCP3202 CH0
 *    PA1 ADC1_IN2 = ADC_HVVS  ← HV_VS    ÷2 (10k/10k)       — V2 MCP3202 CH1
 *    PA2 ADC1_IN3 = ADC_HVI   ← HV_GND 리턴 ×4 (MCP6072)    — V3 신규, HV_IS
 *
 *  변환: 92.5 cycle 샘플 + 하드웨어 오버샘플링 ×16, >>4 → 12-bit 평균 1개
 *        ADC clock = HCLK/4 = 42.5 MHz → 1회 ≈ 40 us
 * ========================================================= */

#define AIN_CH_ION        0
#define AIN_CH_HV_VS      1
#define AIN_CH_HV_IS      2
#define AIN_CH_NUM        3

#define AIN_FULL_SCALE    4095

EXT_AIN void AIN_Init(void);

/* 단발 읽기 (0~4095). 오류면 0xFFFF */
EXT_AIN uint16_t AIN_Read(uint8_t ch);

/* n 회 평균 (n=0 → 1) */
EXT_AIN uint16_t AIN_Read_Avg(uint8_t ch, uint16_t n);

/* delay_ms 동안 계속 읽어 평균 — heatmap point 측정용 */
EXT_AIN uint16_t AIN_Read_Avg_ms(uint8_t ch, uint16_t delay_ms);

#endif
