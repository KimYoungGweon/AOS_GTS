/*
 * AIN.c — STM32G474 내장 ADC1 (2026-12-14, V3 보드)
 *
 *  V2 MCP3202.c 를 대체. 함수 모양(Read / Read_Avg / Read_Avg_ms)은 그대로 두었다.
 *  ADC1 초기화·보정은 main.c MX_ADC1_Init(), 핀(아날로그)은 stm32g4xx_hal_msp.c.
 *  여기서는 읽을 채널만 바꿔 가며 소프트웨어 트리거 단발 변환을 한다.
 */
#define __AIN_H__
#include "AIN.h"
#undef  __AIN_H__

#include "MyCTL.h"
#include "Util.h"

extern ADC_HandleTypeDef hadc1;

static const uint32_t s_ch_map[AIN_CH_NUM] = {
	ADC_CHANNEL_1,		/* PA0 ADC_ION   */
	ADC_CHANNEL_2,		/* PA1 ADC_HVVS  */
	ADC_CHANNEL_3,		/* PA2 ADC_HVI   */
};

static int8_t s_cur_ch = -1;


static HAL_StatusTypeDef ain_select(uint8_t ch)
{
	ADC_ChannelConfTypeDef c = {0};

	if (ch >= AIN_CH_NUM) return HAL_ERROR;
	if (s_cur_ch == (int8_t)ch) return HAL_OK;

	c.Channel      = s_ch_map[ch];
	c.Rank         = ADC_REGULAR_RANK_1;
	c.SamplingTime = ADC_SAMPLETIME_92CYCLES_5;
	c.SingleDiff   = ADC_SINGLE_ENDED;
	c.OffsetNumber = ADC_OFFSET_NONE;
	c.Offset       = 0;
	if (HAL_ADC_ConfigChannel(&hadc1, &c) != HAL_OK) { s_cur_ch = -1; return HAL_ERROR; }
	s_cur_ch = (int8_t)ch;
	return HAL_OK;
}


void AIN_Init(void)
{
	s_cur_ch = -1;
	(void)ain_select(AIN_CH_ION);
}


uint16_t AIN_Read(uint8_t ch)
{
	uint32_t v;

	if (ain_select(ch) != HAL_OK) return 0xFFFF;
	if (HAL_ADC_Start(&hadc1) != HAL_OK) return 0xFFFF;
	if (HAL_ADC_PollForConversion(&hadc1, 2) != HAL_OK) {	/* 1회 ≈ 40 us. 2 ms 면 충분 */
		HAL_ADC_Stop(&hadc1);
		return 0xFFFF;
	}
	v = HAL_ADC_GetValue(&hadc1);
	if (v > AIN_FULL_SCALE) v = AIN_FULL_SCALE;
	return (uint16_t)v;
}


uint16_t AIN_Read_Avg(uint8_t ch, uint16_t n)
{
	uint32_t sum = 0;
	uint16_t cnt = 0;
	uint16_t v;

	if (n == 0) n = 1;
	for (uint16_t i = 0; i < n; i++) {
		v = AIN_Read(ch);
		if (v == 0xFFFF) break;				/* ADC 오류면 바로 포기 — 메인 루프를 잡지 않는다 */
		sum += v;
		cnt++;
	}
	return cnt ? (uint16_t)(sum / cnt) : 0;
}


uint16_t AIN_Read_Avg_ms(uint8_t ch, uint16_t delay_ms)
{
	uint32_t sum = 0;
	uint32_t cnt = 0;
	uint16_t v;

	MData.TM.delay_cnt = 0;
	for (;;) {
		v = AIN_Read(ch);
		if (v == 0xFFFF) break;
		sum += v; cnt++;
		delay_us(20);
		if (MData.TM.delay_cnt >= delay_ms) break;
	}
	return cnt ? (uint16_t)(sum / cnt) : 0;
}
