#define 	__UTIL_H__
#include	"Util.h"
#undef	__UTIL_H__
#include "stm32g4xx_hal.h"


/* 2026-12-14 V3 (G474 170 MHz): 구 NOP 루프(480 MHz 기준 120회/us) → DWT 사이클 카운터.
 *   DWT 가 아직 안 켜져 있으면 여기서 켠다 (System_Init 안의 delay_us 가 DWT_Init 보다 먼저 불려도 안전). */
void delay_us(u32 us)
{
	if (!(DWT->CTRL & DWT_CTRL_CYCCNTENA_Msk)) DWT_Init();

	uint32_t start = DWT->CYCCNT;
	uint32_t ticks = us * (SystemCoreClock / 1000000U);
	while ((DWT->CYCCNT - start) < ticks) { }
}

void delay_ms(u32 ms)
{
	HAL_Delay(ms);
}

void DWT_Init(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk; // DWT 활성화
    DWT->CYCCNT = 0;                                // 카운터 리셋
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;            // 카운터 시작
}

u32 DWT_GetCycles(void)
{
    return DWT->CYCCNT;
}
