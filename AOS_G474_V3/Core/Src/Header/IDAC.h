#ifndef __IDAC__
#define __IDAC__

#ifdef __IDAC_H__
	#define EXT_IDAC
#else
	#define EXT_IDAC extern
#endif
#include "mType.h"

/* =========================================================
 * IDAC — STM32G474 내장 DAC  (2026-12-14, V3 보드 AOS_MAIN_CTL_V3)
 *
 *  V2 의 LTC2602(16-bit, 2ch, bit-bang) 를 대체한다. 12-bit, VREF+ = +2.5V_R.
 *
 *    IDAC_CH_CV  : DAC1_OUT1 PA4 → DA_U2A ×2 → OP07 (2·Vin − 5V_R) → CV
 *                  CV ≈ 4·Vdac − 5 V   (0 → −5 V, 2048 → 0 V, 4095 → +5 V)
 *    IDAC_CH_HV  : DAC1_OUT2 PA5 → DA_U2B ×2 → HVSet (J_HV_PS.3)
 *                  HVSet ≈ 2·Vdac      (0 ~ 5 V)
 *    IO_DAC      : DAC2_OUT1 PA6 → DA2_U2A ×2 → LF_OUTA  — main.c DAC_Out()
 *
 *  CV/HV 는 출력 버퍼 OFF (0 ~ VREF+ 전 범위, 뒤가 OP-AMP 고임피던스 입력),
 *  IO_DAC 은 100 Ω + 100 nF 필터를 구동하므로 버퍼 ON.
 * ========================================================= */

#define IDAC_CH_CV		0
#define IDAC_CH_HV		1

#define IDAC_MAX		4095

/* 2026-12-15: HV 범위 0 ~ 200 V = HVSet 0 ~ 5 V = DAC 0 ~ 4095 */
#define HV_MIN_V		0.0f
#define HV_MAX_V		200.0f

EXT_IDAC void IDAC_Init(void);
EXT_IDAC void IDAC_Set(u8 ch, u16 code);		/* code 0 ~ 4095 (넘으면 4095) */

#endif
