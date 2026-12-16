/*
 * MyGPIOSet.h
 *
 *  Created on: Jun 5, 2025
 *      Author: vdskim
 *
 *  2026-10-17 V2 보드 (AOS Control_V_2_0_0A) 핀맵으로 전면 개정.
 *  2026-12-14 V3 보드 (AOS_MAIN_CTL_V3, STM32G474RET6 LQFP64) 로 개정.
 *    근거: 사내 회로자산 [12244] AOS_MAIN_CTL_V3_2_MCU — M_U1 넷리스트
 *
 *    V3 에서 없어진 것 (매크로도 삭제):
 *      LTC2602 (→ 내장 DAC, IDAC.h), AT25256 EEPROM (→ 내장 Flash, FlashRom.h),
 *      MCP3202 (→ 내장 ADC, AIN.h), USART2 J_PC
 *
 *    핀 (V2 → V3)
 *      RED   PB7  → PB7  (핀 60)
 *      GREEN PB8  → PB6  (핀 59)  ★ PB8 은 V3 에서 BOOT0 (10k 풀다운)
 *      BZ_ON PB9  → PB9  (핀 62)
 *      Bias_SW PB13 → PB13 (핀 35)
 */

#ifndef INC_MYGPIOSET_H_
#define INC_MYGPIOSET_H_

#include "stm32g4xx_hal.h"


//LED / Buzzer  (회로도: PB7 RED, PB6 GREEN, PB9 BZ_ON)
#define DO_LED(OnOff) 			HAL_GPIO_WritePin(GPIOB, GPIO_PIN_7, (GPIO_PinState)OnOff) //RED   — 동작 표시
#define DO_YELLOW(OnOff) 		HAL_GPIO_WritePin(GPIOB, GPIO_PIN_6, (GPIO_PinState)OnOff) //GREEN — 서버 연결 표시 (이름은 구 보드 그대로)
/* 2026-12-15 V3: B_BZ = FUET-4020 = 수동형(전자기) 4 kHz 부저 — DC 로는 소리가 안 난다 (V2 GEC05S 는 능동형).
 *   TIM17 8 kHz 인터럽트에서 PB9(GPIO) 를 토글 → 4 kHz 50 % 구형파. 핀 AF 에 의존하지 않는다.
 *   main.c Buzzer_Out() / stm32g4xx_it.c TIM1_TRG_COM_TIM17_IRQHandler() */
void Buzzer_Out(uint8_t on);
#define DO_BUZZER(OnOff) 		Buzzer_Out((uint8_t)(OnOff)) //Buzzer

#define TOGGLE_RED()			HAL_GPIO_TogglePin(GPIOB, GPIO_PIN_7)
#define TOGGLE_GREEN()			HAL_GPIO_TogglePin(GPIOB, GPIO_PIN_6)


//Ion Current Detection 용 HV Bias 릴레이 (BP_U2, 1A80-75D)  — 회로도: PB13 Bias_SW
//  ON 이면 HV 가 400k/100k 분압(1/5) 을 거쳐 BP_C1(10uF) 에 충전된다 → J_Ion.4 HV_Bias
#define DO_BIAS(OnOff) 		HAL_GPIO_WritePin(GPIOB, GPIO_PIN_13, (GPIO_PinState)OnOff)


#endif /* INC_MYGPIOSET_H_ */
