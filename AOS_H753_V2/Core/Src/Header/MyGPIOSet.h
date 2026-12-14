/*
 * MyGPIOSet.h
 *
 *  Created on: Jun 5, 2025
 *      Author: vdskim
 *
 *  2026-10-17 V2 보드 (AOS Control_V_2_0_0A) 핀맵으로 전면 개정.
 *    근거: 회로도 M_U1(STM32H753VIT6, LQFP100) 넷리스트 — DOC/AOS_H753_V2_PinMap.md
 *
 *    V2 에서 없어진 것 (매크로도 삭제):
 *      AD7739 ×3, MCP3202 #2, Ion 극성 릴레이(Bias_P/N), LTC2602B, MCP4161(FAN),
 *      AD9850, Jog, 버튼 ×5, 버튼 LED ×5, START 신호
 *    MCP3202 는 SPI1 하드웨어(PA5/PA6/PA7) 로 옮겼다 → MCP3202.h
 */

#ifndef INC_MYGPIOSET_H_
#define INC_MYGPIOSET_H_

#include "stm32h7xx_hal.h"


//LED / Buzzer  (회로도: PB7 RED, PB8 GREEN, PB9 BZ_ON)
#define DO_LED(OnOff) 			HAL_GPIO_WritePin(GPIOB, GPIO_PIN_7, (GPIO_PinState)OnOff) //RED   — 동작 표시
#define DO_YELLOW(OnOff) 		HAL_GPIO_WritePin(GPIOB, GPIO_PIN_8, (GPIO_PinState)OnOff) //GREEN — 서버 연결 표시 (이름은 구 보드 그대로)
#define DO_BUZZER(OnOff) 		HAL_GPIO_WritePin(GPIOB, GPIO_PIN_9, (GPIO_PinState)OnOff) //Buzzer


//LTC2602 (CV / HVSet DAC)  — 회로도: PE7 DA_CS, PC10 DA_CLK, PB2 DA_DIN
#define DO_LTC2602_CS(OnOff) 	HAL_GPIO_WritePin(GPIOE, GPIO_PIN_7,  (GPIO_PinState)OnOff)
#define DO_LTC2602_CLK(OnOff) 	HAL_GPIO_WritePin(GPIOC, GPIO_PIN_10, (GPIO_PinState)OnOff)
#define DO_LTC2602_SDI(OnOff) 	HAL_GPIO_WritePin(GPIOB, GPIO_PIN_2,  (GPIO_PinState)OnOff)


//EEPROM AT25256B  — 회로도: PC2 ROM_CS, PC1 ROM_SCK, PC0 ROM_SI, PC3 ROM_SO (V1 과 동일)
#define DO_EEPROM_CS(OnOff) 	HAL_GPIO_WritePin(GPIOC, GPIO_PIN_2, (GPIO_PinState)OnOff)
#define DO_EEPROM_SCK(OnOff) 	HAL_GPIO_WritePin(GPIOC, GPIO_PIN_1, (GPIO_PinState)OnOff)
#define DO_EEPROM_SDI(OnOff) 	HAL_GPIO_WritePin(GPIOC, GPIO_PIN_0, (GPIO_PinState)OnOff)
#define DI_EEPROM_SDO		 	HAL_GPIO_ReadPin(GPIOC, GPIO_PIN_3)


//Ion Current Detection 용 HV Bias 릴레이 (BP_U2, 1A80-75D)  — 회로도: PB13 Bias_SW
//  ON 이면 HV 가 400k/100k 분압(1/5) 을 거쳐 BP_C1(10uF) 에 충전된다 → J_Ion.4 HV_Bias
#define DO_BIAS(OnOff) 		HAL_GPIO_WritePin(GPIOB, GPIO_PIN_13, (GPIO_PinState)OnOff)


#endif /* INC_MYGPIOSET_H_ */
