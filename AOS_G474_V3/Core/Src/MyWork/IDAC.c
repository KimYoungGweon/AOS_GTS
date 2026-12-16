/*
 * IDAC.c — STM32G474 내장 DAC1 CH1/CH2 (2026-12-14, V3 보드)
 *
 *  V2 LTC2602.c 를 대체. LTC2602_COMMAND(ch, u16) → IDAC_Set(ch, u16).
 *  DAC1 초기화는 main.c MX_DAC1_Init(), 핀(아날로그)은 stm32g4xx_hal_msp.c.
 */
#define __IDAC_H__
#include "IDAC.h"
#undef  __IDAC_H__

#include "stm32g4xx_hal.h"

extern DAC_HandleTypeDef hdac1;


void IDAC_Init(void)
{
	HAL_DAC_SetValue(&hdac1, DAC_CHANNEL_1, DAC_ALIGN_12B_R, 0);
	HAL_DAC_SetValue(&hdac1, DAC_CHANNEL_2, DAC_ALIGN_12B_R, 0);
	HAL_DAC_Start(&hdac1, DAC_CHANNEL_1);
	HAL_DAC_Start(&hdac1, DAC_CHANNEL_2);
}


void IDAC_Set(u8 ch, u16 code)
{
	if (code > IDAC_MAX) code = IDAC_MAX;
	switch (ch) {
	case IDAC_CH_CV: HAL_DAC_SetValue(&hdac1, DAC_CHANNEL_1, DAC_ALIGN_12B_R, code); break;
	case IDAC_CH_HV: HAL_DAC_SetValue(&hdac1, DAC_CHANNEL_2, DAC_ALIGN_12B_R, code); break;
	default: break;
	}
}
