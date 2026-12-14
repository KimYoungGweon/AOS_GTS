#ifndef __MCP3202__
#define __MCP3202__

#ifdef __MCP3202_H__
	#define EXT_MCP3202
#else
	#define EXT_MCP3202 extern
#endif
#include "mType.h"

#include "stm32h7xx_hal.h"
#include <stdint.h>

/* =========================================================
 * MCP3202 (12-bit, 2ch)  — V2 보드 (AOS Control_V_2_0_0A)
 *
 *  2026-10-17: MCP3202 1개로 통합, SPI1 하드웨어로 전환.
 *    PA5 SCK / PA6 MISO(DOUT) / PA7 MOSI(DIN) / PC4 CS(GPIO)
 *    SPI1 kernel = PLL2P 16 MHz, prescaler 32 → SCK 500 kHz  (main.c MX_SPI1_Init)
 *    VREF = +5V_A → 1 LSB ≈ 1.22 mV
 *
 *  채널 (회로도)
 *    CH0 = Ion_Sens  (J_Ion.2)         — Ion Current (+ only)
 *    CH1 = HV_VS     (J_HV_PS.4, 100Ω) — HV 모니터 (구 AD7739 ch0 대체)
 *
 *  구 보드의 2개 ADC(Air/Gas, ±) 구조는 없어졌다.
 * ========================================================= */

#define MCP_CS_PORT       GPIOC
#define MCP_CS_PIN        GPIO_PIN_4

#define MCP_CH_ION        0
#define MCP_CH_HV_VS      1

#define MCP3202_FULL_SCALE  4095


EXT_MCP3202 void MCP3202_Init(void);

/* 단발 읽기 (0~4095). ch = MCP_CH_ION / MCP_CH_HV_VS. SPI 오류면 0xFFFF */
EXT_MCP3202 uint16_t MCP3202_Read(uint8_t ch);

/* n 회 평균 (n=0 → 1). 1회 ≈ 60 us */
EXT_MCP3202 uint16_t MCP3202_Read_Avg(uint8_t ch, uint16_t n);

/* delay_ms 동안 계속 읽어 평균 — heatmap point 측정용 (구 MCP3202_Read_2ch_Avg) */
EXT_MCP3202 uint16_t MCP3202_Read_Avg_ms(uint8_t ch, uint16_t delay_ms);

#endif
