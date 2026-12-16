/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.h
  * @brief          : Header for main.c file.
  *                   This file contains the common defines of the application.
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2025 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef __MAIN_H
#define __MAIN_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "stm32g4xx_hal.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include "MyCTL.h"
#include "mType.h"

/* 2026-12-14 V3 (STM32G474, SYSCLK 170 MHz) */
#define SYSCLK_MHZ			170U
#define HRTIM_CLK_KHZ		(SYSCLK_MHZ * 1000U * 16U)	/* HRTIM DLL ×16 = 2 720 000 kHz (V2: 480 000) */
#define TIM4_CLK_PER_US		SYSCLK_MHZ					/* TIM4 1 us = 170 클럭 (V2: 240) */
#define BUZZER_TOGGLE_US	125U						/* 부저: 125 us 마다 토글 = 4 kHz (FUET-4020 공진) */

void UART_Data_Send(u16 size, u8 *data);   /* USART1 로 송신 */
void Wave_Frq_and_Duty_Init( );

void Wave_Frq_and_Duty_Update(float freq_kHz, float duty);
void FRQ_CAL_CTL();
void MX_TIM4_Update(u16 period);
void TIM4_OnOff(u8 value);
void UART_PC_Recover(void);   /* V3: USART1 단일 포트 */
void DAC_Out(u16 value);
/* USER CODE END Includes */

/* Exported types ------------------------------------------------------------*/
/* USER CODE BEGIN ET */

/* USER CODE END ET */

/* Exported constants --------------------------------------------------------*/
/* USER CODE BEGIN EC */

/* USER CODE END EC */

/* Exported macro ------------------------------------------------------------*/
/* USER CODE BEGIN EM */

/* USER CODE END EM */

void HAL_HRTIM_MspPostInit(HRTIM_HandleTypeDef *hhrtim);

/* Exported functions prototypes ---------------------------------------------*/
void Error_Handler(void);

/* USER CODE BEGIN EFP */

/* USER CODE END EFP */

/* Private defines -----------------------------------------------------------*/

/* USER CODE BEGIN Private defines */

/* USER CODE END Private defines */

#ifdef __cplusplus
}
#endif

#endif /* __MAIN_H */
