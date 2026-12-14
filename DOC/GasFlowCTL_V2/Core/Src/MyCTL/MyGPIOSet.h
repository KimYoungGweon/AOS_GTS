/*
 * MyGPIOSet.h
 *
 *  Created on: Jun 5, 2025
 *      Author: vdskim
 */

#ifndef INC_MYGPIOSET_H_
#define INC_MYGPIOSET_H_

#include "stm32f1xx_hal.h"



#define DO_BUZZER(OnOff) 		HAL_GPIO_WritePin(GPIOC, GPIO_PIN_13, (GPIO_PinState)OnOff)

#define DO_YELLOW(OnOff) 		HAL_GPIO_WritePin(GPIOC, GPIO_PIN_14, (GPIO_PinState)OnOff) //LED
#define DO_RED(OnOff) 			HAL_GPIO_WritePin(GPIOC, GPIO_PIN_15, (GPIO_PinState)OnOff) //LED

#define DO_RED_TOGGLE	 		HAL_GPIO_TogglePin(GPIOC, GPIO_PIN_15);
#define DO_YELLOW_TOGGLE	 	HAL_GPIO_TogglePin(GPIOC, GPIO_PIN_14);


#define DO_FET0_24V(OnOff) 		HAL_GPIO_WritePin(GPIOB, GPIO_PIN_12, (GPIO_PinState)OnOff)
#define DO_FET1_24V(OnOff) 		HAL_GPIO_WritePin(GPIOB, GPIO_PIN_13, (GPIO_PinState)OnOff)
#define DO_FET2_24V(OnOff) 		HAL_GPIO_WritePin(GPIOB, GPIO_PIN_14, (GPIO_PinState)OnOff)
#define DO_FET3_24V(OnOff) 		HAL_GPIO_WritePin(GPIOB, GPIO_PIN_15, (GPIO_PinState)OnOff)


#define DO_FET0_12V(OnOff) 		HAL_GPIO_WritePin(GPIOA, GPIO_PIN_4, (GPIO_PinState)OnOff)
#define DO_FET1_12V(OnOff) 		HAL_GPIO_WritePin(GPIOA, GPIO_PIN_5, (GPIO_PinState)OnOff)
#define DO_FET2_12V(OnOff) 		HAL_GPIO_WritePin(GPIOA, GPIO_PIN_6, (GPIO_PinState)OnOff)
#define DO_FET3_12V(OnOff) 		HAL_GPIO_WritePin(GPIOA, GPIO_PIN_7, (GPIO_PinState)OnOff)

#define DO_FET0_5V(OnOff) 		HAL_GPIO_WritePin(GPIOC, GPIO_PIN_0, (GPIO_PinState)OnOff)
#define DO_FET1_5V(OnOff) 		HAL_GPIO_WritePin(GPIOC, GPIO_PIN_1, (GPIO_PinState)OnOff)
#define DO_FET2_5V(OnOff) 		HAL_GPIO_WritePin(GPIOC, GPIO_PIN_2, (GPIO_PinState)OnOff)
#define DO_FET3_5V(OnOff) 		HAL_GPIO_WritePin(GPIOC, GPIO_PIN_3, (GPIO_PinState)OnOff)


#define DI_BTN_01 		HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_0)
#define DI_BTN_02 		HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_1)



#endif /* INC_MYGPIOSET_H_ */
