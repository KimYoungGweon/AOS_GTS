/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body — AOS_G474_V3 (AOS_MAIN_CTL_V3, STM32G474RET6)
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
  *
  * 2026-12-14 V3 이식 (AOS_H753_V2 → AOS_G474_V3)
  *   MCU      : STM32H753 → STM32G474RET6 (LQFP64), HSE 8 MHz → PLL 170 MHz
  *   PWM      : PC6 HRTIM TIMER_A CHA1 → HRTIM TIMER_F CHF1 (×16 = 2.72 GHz 분해능)
  *   DAC      : LTC2602 → DAC1 OUT1(PA4 CV) / OUT2(PA5 HV),  IO_DAC → DAC2 OUT1(PA6)
  *   ADC      : MCP3202(SPI1) → ADC1 IN1(PA0 ION) / IN2(PA1 HV_VS) / IN3(PA2 HV_IS 신규)
  *   EEPROM   : AT25256 → 내장 Flash 마지막 32 KB (FlashRom.c)
  *   UART     : USART1(ESP32) 단일 포트 — J_PC(USART2) 없음
  *   LED      : GREEN PB8 → PB6
  *   핀 근거  : 사내 회로자산 [12244] AOS_MAIN_CTL_V3_2_MCU M_U1 넷리스트
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include "UART_PC.h"
#include "MyGPIOSet.h"
#include "ScanCTL.h"
#include "Util.h"

/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */


/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
/* PWM 출력: PC6 → 인버터(P_U1 SN74LVC1G14) → PWM_OutA.  V2 와 같은 계산식을 쓴다. */
#define PWM_TIMER_IDX		HRTIM_TIMERINDEX_TIMER_F
#define PWM_TIMER_ID		HRTIM_TIMERID_TIMER_F
#define PWM_OUTPUT			HRTIM_OUTPUT_TF1
#define PWM_PER_MAX			0xFFDFU		/* HRTIM 최대 period */
#define PWM_CMP_MIN			0x0060U		/* ×16 에서 안전한 최소 compare / period (RM0440) */
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
ADC_HandleTypeDef hadc1;		/* V3: ION / HV_VS / HV_IS (AIN.c) */

DAC_HandleTypeDef hdac1;		/* V3: OUT1 CV, OUT2 HV (IDAC.c) */
DAC_HandleTypeDef hdac2;		/* V3: OUT1 IO_DAC → LF_OUTA (DAC_Out) */

HRTIM_HandleTypeDef hhrtim1;

TIM_HandleTypeDef htim2;
TIM_HandleTypeDef htim3;
TIM_HandleTypeDef htim4;
TIM_HandleTypeDef htim17;		/* V3 2026-12-15: 부저 — 8 kHz 인터럽트로 PB9 토글 = 4 kHz */

UART_HandleTypeDef huart1;
/* ── 2026-12-14 V3 보드(AOS_MAIN_CTL_V3) UART ★ ─────────────────────────────
 * 보드 내장 ESP32-S3(W_U1) IO21/IO22 가 STM32 USART1(PA9 TX / PA10 RX) 에 묶여 있다.
 *   USART1 : PC 프로토콜  38400 8-N-1, RX 인터럽트   ← ESP32 브리지 (UDP)
 * V2 의 USART2(J_PC 직결) 는 V3 보드에 없다 (PA2 = ADC_HVI).                   */

/* USER CODE BEGIN PV */

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_HRTIM1_Init(void);
static void MX_TIM2_Init(void);
static void MX_TIM3_Init(void);
static void MX_USART1_UART_Init(void);
static void MX_TIM4_Init(void);
static void MX_DAC1_Init(void);
static void MX_DAC2_Init(void);
static void MX_ADC1_Init(void);
static void MX_TIM17_Init(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
void HRTIM_SetPeriod(HRTIM_HandleTypeDef *hhrtim, uint32_t TimerIdx, uint32_t Period);
void HRTIM_SetCompare(HRTIM_HandleTypeDef *hhrtim, uint32_t TimerIdx, uint32_t CompareUnit, uint32_t Compare);


/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */

  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */
  MData.BUS_CLOCK_CAL = HRTIM_CLK_KHZ;
  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */
  DWT_Init();			/* V3: delay_us 가 DWT 를 쓴다 — System_Init 전에 켠다 */
  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_HRTIM1_Init();
  MX_TIM2_Init();
  MX_TIM3_Init();
  MX_USART1_UART_Init();
  MX_TIM4_Init();
  MX_DAC1_Init();
  MX_DAC2_Init();
  MX_ADC1_Init();
  MX_TIM17_Init();
  /* USER CODE BEGIN 2 */


  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */

  	HAL_TIM_Base_Start_IT(&htim2);
  	HAL_TIM_Base_Start_IT(&htim3);
  	PC_Port_Init();      /* V3: USART1 수신 시작 */

  	HAL_DAC_Start(&hdac2, DAC_CHANNEL_1);	/* IO_DAC (LF) — V2 의 DAC1 CH1 자리 */

  	System_Init();

	while (1)
	{

    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */

	  Main_CTL();
	  if(MData.FLAG.LED)
	  {
		  MData.FLAG.LED=false;
		  TOGGLE_RED();			//RED = 동작 하트비트 (200 ms)
		  /* GREEN(PB6) 은 ESP32 서버 연결 표시 전용 (Net_LED_Control) — 여기서 토글하지 않는다 */
	  }

		if(MData.FLAG.UART_ERROR_RECOVER)
		{
			MData.FLAG.UART_ERROR_RECOVER=false;
			MData.UART_RECOVER_Count++;
			UART_PC_Recover();
		}
	}
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  *   HSE 8 MHz /2 ×85 /2 = 170 MHz (Range 1 boost), AHB/APB1/APB2 = 170 MHz
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  /** Configure the main internal regulator output voltage
  */
  HAL_PWREx_ControlVoltageScaling(PWR_REGULATOR_VOLTAGE_SCALE1_BOOST);

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLM = RCC_PLLM_DIV2;
  RCC_OscInitStruct.PLL.PLLN = 85;
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV2;
  RCC_OscInitStruct.PLL.PLLQ = RCC_PLLQ_DIV2;
  RCC_OscInitStruct.PLL.PLLR = RCC_PLLR_DIV2;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV1;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_4) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
  * @brief ADC1 Initialization Function  (V3: MCP3202 대체)
  *   PA0 IN1 ADC_ION / PA1 IN2 ADC_HVVS / PA2 IN3 ADC_HVI, VREF+ = 외부 +2.5V_R
  *   clock HCLK/4 = 42.5 MHz, 12-bit, 소프트웨어 트리거 단발, 오버샘플 ×16 >>4
  * @param None
  * @retval None
  */
static void MX_ADC1_Init(void)
{

  /* USER CODE BEGIN ADC1_Init 0 */

  /* USER CODE END ADC1_Init 0 */

  ADC_MultiModeTypeDef multimode = {0};

  /* USER CODE BEGIN ADC1_Init 1 */

  /* USER CODE END ADC1_Init 1 */

  /** Common config
  */
  hadc1.Instance = ADC1;
  hadc1.Init.ClockPrescaler = ADC_CLOCK_SYNC_PCLK_DIV4;
  hadc1.Init.Resolution = ADC_RESOLUTION_12B;
  hadc1.Init.DataAlign = ADC_DATAALIGN_RIGHT;
  hadc1.Init.GainCompensation = 0;
  hadc1.Init.ScanConvMode = ADC_SCAN_DISABLE;
  hadc1.Init.EOCSelection = ADC_EOC_SINGLE_CONV;
  hadc1.Init.LowPowerAutoWait = DISABLE;
  hadc1.Init.ContinuousConvMode = DISABLE;
  hadc1.Init.NbrOfConversion = 1;
  hadc1.Init.DiscontinuousConvMode = DISABLE;
  hadc1.Init.ExternalTrigConv = ADC_SOFTWARE_START;
  hadc1.Init.ExternalTrigConvEdge = ADC_EXTERNALTRIGCONVEDGE_NONE;
  hadc1.Init.DMAContinuousRequests = DISABLE;
  hadc1.Init.Overrun = ADC_OVR_DATA_OVERWRITTEN;
  hadc1.Init.OversamplingMode = ENABLE;
  hadc1.Init.Oversampling.Ratio = ADC_OVERSAMPLING_RATIO_16;
  hadc1.Init.Oversampling.RightBitShift = ADC_RIGHTBITSHIFT_4;
  hadc1.Init.Oversampling.TriggeredMode = ADC_TRIGGEREDMODE_SINGLE_TRIGGER;
  hadc1.Init.Oversampling.OversamplingStopReset = ADC_REGOVERSAMPLING_CONTINUED_MODE;
  if (HAL_ADC_Init(&hadc1) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure the ADC multi-mode
  */
  multimode.Mode = ADC_MODE_INDEPENDENT;
  if (HAL_ADCEx_MultiModeConfigChannel(&hadc1, &multimode) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN ADC1_Init 2 */
  /* 채널은 AIN.c 가 읽을 때마다 고른다. 오프셋 보정 1회 */
  if (HAL_ADCEx_Calibration_Start(&hadc1, ADC_SINGLE_ENDED) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE END ADC1_Init 2 */

}

/**
  * @brief DAC1 Initialization Function  (V3: LTC2602 대체)
  *   OUT1 PA4 DAC_CV, OUT2 PA5 DAC_HV — 버퍼 OFF (뒤단 OP-AMP 고임피던스, 0~VREF+ 전 범위)
  * @param None
  * @retval None
  */
static void MX_DAC1_Init(void)
{

  /* USER CODE BEGIN DAC1_Init 0 */

  /* USER CODE END DAC1_Init 0 */

  DAC_ChannelConfTypeDef sConfig = {0};

  /* USER CODE BEGIN DAC1_Init 1 */

  /* USER CODE END DAC1_Init 1 */

  /** DAC Initialization
  */
  hdac1.Instance = DAC1;
  if (HAL_DAC_Init(&hdac1) != HAL_OK)
  {
    Error_Handler();
  }

  /** DAC channel OUT1 config
  */
  sConfig.DAC_HighFrequency = DAC_HIGH_FREQUENCY_INTERFACE_MODE_ABOVE_160MHZ;
  sConfig.DAC_DMADoubleDataMode = DISABLE;
  sConfig.DAC_SignedFormat = DISABLE;
  sConfig.DAC_SampleAndHold = DAC_SAMPLEANDHOLD_DISABLE;
  sConfig.DAC_Trigger = DAC_TRIGGER_NONE;
  sConfig.DAC_Trigger2 = DAC_TRIGGER_NONE;
  sConfig.DAC_OutputBuffer = DAC_OUTPUTBUFFER_DISABLE;
  sConfig.DAC_ConnectOnChipPeripheral = DAC_CHIPCONNECT_EXTERNAL;
  sConfig.DAC_UserTrimming = DAC_TRIMMING_FACTORY;
  if (HAL_DAC_ConfigChannel(&hdac1, &sConfig, DAC_CHANNEL_1) != HAL_OK)
  {
    Error_Handler();
  }

  /** DAC channel OUT2 config
  */
  if (HAL_DAC_ConfigChannel(&hdac1, &sConfig, DAC_CHANNEL_2) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN DAC1_Init 2 */

  /* USER CODE END DAC1_Init 2 */

}

/**
  * @brief DAC2 Initialization Function  (V3: IO_DAC, V2 의 DAC1 CH1 자리)
  *   OUT1 PA6 → DA2_R4 100 Ω + DA2_C5 100 nF → ×2 → LF_OUTA — 버퍼 ON (RC 구동)
  * @param None
  * @retval None
  */
static void MX_DAC2_Init(void)
{

  /* USER CODE BEGIN DAC2_Init 0 */

  /* USER CODE END DAC2_Init 0 */

  DAC_ChannelConfTypeDef sConfig = {0};

  /* USER CODE BEGIN DAC2_Init 1 */

  /* USER CODE END DAC2_Init 1 */

  /** DAC Initialization
  */
  hdac2.Instance = DAC2;
  if (HAL_DAC_Init(&hdac2) != HAL_OK)
  {
    Error_Handler();
  }

  /** DAC channel OUT1 config
  */
  sConfig.DAC_HighFrequency = DAC_HIGH_FREQUENCY_INTERFACE_MODE_ABOVE_160MHZ;
  sConfig.DAC_DMADoubleDataMode = DISABLE;
  sConfig.DAC_SignedFormat = DISABLE;
  sConfig.DAC_SampleAndHold = DAC_SAMPLEANDHOLD_DISABLE;
  sConfig.DAC_Trigger = DAC_TRIGGER_NONE;
  sConfig.DAC_Trigger2 = DAC_TRIGGER_NONE;
  sConfig.DAC_OutputBuffer = DAC_OUTPUTBUFFER_ENABLE;
  sConfig.DAC_ConnectOnChipPeripheral = DAC_CHIPCONNECT_EXTERNAL;
  sConfig.DAC_UserTrimming = DAC_TRIMMING_FACTORY;
  if (HAL_DAC_ConfigChannel(&hdac2, &sConfig, DAC_CHANNEL_1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN DAC2_Init 2 */

  /* USER CODE END DAC2_Init 2 */

}

/**
  * @brief HRTIM1 Initialization Function  (V3: TIMER_F CHF1 = PC6)
  *   fHRTIM 170 MHz, DLL ×16 → 2.72 GHz. period = HRTIM_CLK_KHZ / f[kHz]
  *   200 kHz → 13600, 800 kHz → 3400 (V2 480 MHz 대비 약 5.7 배 분해능)
  * @param None
  * @retval None
  */
static void MX_HRTIM1_Init(void)
{

  /* USER CODE BEGIN HRTIM1_Init 0 */

  /* USER CODE END HRTIM1_Init 0 */

  HRTIM_TimeBaseCfgTypeDef pTimeBaseCfg = {0};
  HRTIM_TimerCfgTypeDef pTimerCfg = {0};
  HRTIM_CompareCfgTypeDef pCompareCfg = {0};
  HRTIM_OutputCfgTypeDef pOutputCfg = {0};

  /* USER CODE BEGIN HRTIM1_Init 1 */

  /* USER CODE END HRTIM1_Init 1 */
  hhrtim1.Instance = HRTIM1;
  hhrtim1.Init.HRTIMInterruptResquests = HRTIM_IT_NONE;
  hhrtim1.Init.SyncOptions = HRTIM_SYNCOPTION_NONE;
  if (HAL_HRTIM_Init(&hhrtim1) != HAL_OK)
  {
    Error_Handler();
  }
  if (HAL_HRTIM_DLLCalibrationStart(&hhrtim1, HRTIM_CALIBRATIONRATE_3) != HAL_OK)
  {
    Error_Handler();
  }
  if (HAL_HRTIM_PollForDLLCalibration(&hhrtim1, 10) != HAL_OK)
  {
    Error_Handler();
  }

  pTimeBaseCfg.Period = 5440;			/* 500 kHz (System_Init 에서 다시 설정) */
  pTimeBaseCfg.RepetitionCounter = 0x00;
  pTimeBaseCfg.PrescalerRatio = HRTIM_PRESCALERRATIO_MUL16;
  pTimeBaseCfg.Mode = HRTIM_MODE_CONTINUOUS;
  if (HAL_HRTIM_TimeBaseConfig(&hhrtim1, PWM_TIMER_IDX, &pTimeBaseCfg) != HAL_OK)
  {
    Error_Handler();
  }

  pTimerCfg.InterruptRequests = HRTIM_TIM_IT_NONE;
  pTimerCfg.DMARequests = HRTIM_TIM_DMA_NONE;
  pTimerCfg.DMASrcAddress = 0x0000;
  pTimerCfg.DMADstAddress = 0x0000;
  pTimerCfg.DMASize = 0x1;
  pTimerCfg.HalfModeEnable = HRTIM_HALFMODE_DISABLED;
  pTimerCfg.InterleavedMode = HRTIM_INTERLEAVED_MODE_DISABLED;
  pTimerCfg.StartOnSync = HRTIM_SYNCSTART_DISABLED;
  pTimerCfg.ResetOnSync = HRTIM_SYNCRESET_DISABLED;
  pTimerCfg.DACSynchro = HRTIM_DACSYNC_NONE;
  pTimerCfg.PreloadEnable = HRTIM_PRELOAD_ENABLED;			/* 주기 끝에서만 PER/CMP 갱신 — 글리치 없음 */
  pTimerCfg.UpdateGating = HRTIM_UPDATEGATING_INDEPENDENT;
  pTimerCfg.BurstMode = HRTIM_TIMERBURSTMODE_MAINTAINCLOCK;
  pTimerCfg.RepetitionUpdate = HRTIM_UPDATEONREPETITION_ENABLED;
  pTimerCfg.PushPull = HRTIM_TIMPUSHPULLMODE_DISABLED;
  pTimerCfg.FaultEnable = HRTIM_TIMFAULTENABLE_NONE;
  pTimerCfg.FaultLock = HRTIM_TIMFAULTLOCK_READWRITE;
  pTimerCfg.DeadTimeInsertion = HRTIM_TIMDEADTIMEINSERTION_DISABLED;
  pTimerCfg.DelayedProtectionMode = HRTIM_TIMER_D_E_DELAYEDPROTECTION_DISABLED;
  pTimerCfg.BalancedIdleAutomaticResume = HRTIM_OUTPUTBIAR_DISABLED;
  pTimerCfg.UpdateTrigger = HRTIM_TIMUPDATETRIGGER_NONE;
  pTimerCfg.ResetTrigger = HRTIM_TIMRESETTRIGGER_NONE;
  pTimerCfg.ResetUpdate = HRTIM_TIMUPDATEONRESET_DISABLED;
  pTimerCfg.ReSyncUpdate = HRTIM_TIMERESYNC_UPDATE_UNCONDITIONAL;
  if (HAL_HRTIM_WaveformTimerConfig(&hhrtim1, PWM_TIMER_IDX, &pTimerCfg) != HAL_OK)
  {
    Error_Handler();
  }

  pCompareCfg.CompareValue = 2720;		/* 50 % */
  if (HAL_HRTIM_WaveformCompareConfig(&hhrtim1, PWM_TIMER_IDX, HRTIM_COMPAREUNIT_1, &pCompareCfg) != HAL_OK)
  {
    Error_Handler();
  }

  /* V2 Wave_Frq_and_Duty_Init() 과 같은 출력 조건: CMP1 에서 Set, PER 에서 Reset, 극성 HIGH */
  pOutputCfg.Polarity = HRTIM_OUTPUTPOLARITY_HIGH;
  pOutputCfg.SetSource = HRTIM_OUTPUTSET_TIMCMP1;
  pOutputCfg.ResetSource = HRTIM_OUTPUTRESET_TIMPER;
  pOutputCfg.IdleMode = HRTIM_OUTPUTIDLEMODE_NONE;
  pOutputCfg.IdleLevel = HRTIM_OUTPUTIDLELEVEL_INACTIVE;
  pOutputCfg.FaultLevel = HRTIM_OUTPUTFAULTLEVEL_NONE;
  pOutputCfg.ChopperModeEnable = HRTIM_OUTPUTCHOPPERMODE_DISABLED;
  pOutputCfg.BurstModeEntryDelayed = HRTIM_OUTPUTBURSTMODEENTRY_REGULAR;
  if (HAL_HRTIM_WaveformOutputConfig(&hhrtim1, PWM_TIMER_IDX, PWM_OUTPUT, &pOutputCfg) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN HRTIM1_Init 2 */

  /* USER CODE END HRTIM1_Init 2 */
  HAL_HRTIM_MspPostInit(&hhrtim1);

}

/**
  * @brief TIM2 Initialization Function — 1 ms (170 MHz /170 /1000)
  * @param None
  * @retval None
  */
static void MX_TIM2_Init(void)
{

  /* USER CODE BEGIN TIM2_Init 0 */

  /* USER CODE END TIM2_Init 0 */

  TIM_ClockConfigTypeDef sClockSourceConfig = {0};
  TIM_MasterConfigTypeDef sMasterConfig = {0};

  /* USER CODE BEGIN TIM2_Init 1 */

  /* USER CODE END TIM2_Init 1 */
  htim2.Instance = TIM2;
  htim2.Init.Prescaler = 170-1;
  htim2.Init.CounterMode = TIM_COUNTERMODE_UP;
  htim2.Init.Period = 1000-1;
  htim2.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
  htim2.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
  if (HAL_TIM_Base_Init(&htim2) != HAL_OK)
  {
    Error_Handler();
  }
  sClockSourceConfig.ClockSource = TIM_CLOCKSOURCE_INTERNAL;
  if (HAL_TIM_ConfigClockSource(&htim2, &sClockSourceConfig) != HAL_OK)
  {
    Error_Handler();
  }
  sMasterConfig.MasterOutputTrigger = TIM_TRGO_RESET;
  sMasterConfig.MasterSlaveMode = TIM_MASTERSLAVEMODE_DISABLE;
  if (HAL_TIMEx_MasterConfigSynchronization(&htim2, &sMasterConfig) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN TIM2_Init 2 */

  /* USER CODE END TIM2_Init 2 */

}

/**
  * @brief TIM3 Initialization Function — 10 ms (170 MHz /1700 /1000)
  * @param None
  * @retval None
  */
static void MX_TIM3_Init(void)
{

  /* USER CODE BEGIN TIM3_Init 0 */

  /* USER CODE END TIM3_Init 0 */

  TIM_ClockConfigTypeDef sClockSourceConfig = {0};
  TIM_MasterConfigTypeDef sMasterConfig = {0};

  /* USER CODE BEGIN TIM3_Init 1 */

  /* USER CODE END TIM3_Init 1 */
  htim3.Instance = TIM3;
  htim3.Init.Prescaler = 1700-1;
  htim3.Init.CounterMode = TIM_COUNTERMODE_UP;
  htim3.Init.Period = 1000-1;
  htim3.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
  htim3.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
  if (HAL_TIM_Base_Init(&htim3) != HAL_OK)
  {
    Error_Handler();
  }
  sClockSourceConfig.ClockSource = TIM_CLOCKSOURCE_INTERNAL;
  if (HAL_TIM_ConfigClockSource(&htim3, &sClockSourceConfig) != HAL_OK)
  {
    Error_Handler();
  }
  sMasterConfig.MasterOutputTrigger = TIM_TRGO_RESET;
  sMasterConfig.MasterSlaveMode = TIM_MASTERSLAVEMODE_DISABLE;
  if (HAL_TIMEx_MasterConfigSynchronization(&htim3, &sMasterConfig) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN TIM3_Init 2 */

  /* USER CODE END TIM3_Init 2 */

}

/**
  * @brief TIM4 Initialization Function — LF 변조 DAC 갱신 (MX_TIM4_Update 로 다시 설정)
  * @param None
  * @retval None
  */
static void MX_TIM4_Init(void)
{

  /* USER CODE BEGIN TIM4_Init 0 */

  /* USER CODE END TIM4_Init 0 */

  TIM_ClockConfigTypeDef sClockSourceConfig = {0};
  TIM_MasterConfigTypeDef sMasterConfig = {0};

  /* USER CODE BEGIN TIM4_Init 1 */

  /* USER CODE END TIM4_Init 1 */
  htim4.Instance = TIM4;
  htim4.Init.Prescaler = 100-1;
  htim4.Init.CounterMode = TIM_COUNTERMODE_UP;
  htim4.Init.Period = TIM4_CLK_PER_US-1;
  htim4.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
  htim4.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
  if (HAL_TIM_Base_Init(&htim4) != HAL_OK)
  {
    Error_Handler();
  }
  sClockSourceConfig.ClockSource = TIM_CLOCKSOURCE_INTERNAL;
  if (HAL_TIM_ConfigClockSource(&htim4, &sClockSourceConfig) != HAL_OK)
  {
    Error_Handler();
  }
  sMasterConfig.MasterOutputTrigger = TIM_TRGO_UPDATE;
  sMasterConfig.MasterSlaveMode = TIM_MASTERSLAVEMODE_ENABLE;
  if (HAL_TIMEx_MasterConfigSynchronization(&htim4, &sMasterConfig) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN TIM4_Init 2 */

  /* USER CODE END TIM4_Init 2 */

}

/**
  * @brief USART1 Initialization Function — PC 프로토콜 (ESP32 브리지)
  * @param None
  * @retval None
  */
static void MX_USART1_UART_Init(void)
{

  /* USER CODE BEGIN USART1_Init 0 */

  /* USER CODE END USART1_Init 0 */

  /* USER CODE BEGIN USART1_Init 1 */

  /* USER CODE END USART1_Init 1 */
  huart1.Instance = USART1;
  huart1.Init.BaudRate = 38400;
  huart1.Init.WordLength = UART_WORDLENGTH_8B;
  huart1.Init.StopBits = UART_STOPBITS_1;
  huart1.Init.Parity = UART_PARITY_NONE;
  huart1.Init.Mode = UART_MODE_TX_RX;
  huart1.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  huart1.Init.OverSampling = UART_OVERSAMPLING_16;
  huart1.Init.OneBitSampling = UART_ONE_BIT_SAMPLE_DISABLE;
  huart1.Init.ClockPrescaler = UART_PRESCALER_DIV1;
  huart1.AdvancedInit.AdvFeatureInit = UART_ADVFEATURE_NO_INIT;
  if (HAL_UART_Init(&huart1) != HAL_OK)
  {
    Error_Handler();
  }
  if (HAL_UARTEx_SetTxFifoThreshold(&huart1, UART_TXFIFO_THRESHOLD_1_8) != HAL_OK)
  {
    Error_Handler();
  }
  if (HAL_UARTEx_SetRxFifoThreshold(&huart1, UART_RXFIFO_THRESHOLD_1_8) != HAL_OK)
  {
    Error_Handler();
  }
  if (HAL_UARTEx_DisableFifoMode(&huart1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN USART1_Init 2 */

  /* USER CODE END USART1_Init 2 */

}

/**
  * @brief GPIO Initialization Function
  * @param None
  * @retval None
  */
static void MX_GPIO_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};
  /* USER CODE BEGIN MX_GPIO_Init_1 */
  /* 2026-12-14 V3 보드(AOS_MAIN_CTL_V3) 핀맵 — 회로자산 [12244]
   *   출력 : PB13 Bias_SW (HV Bias 릴레이), PB7 RED, PB6 GREEN, PB9 BZ_ON
   *   아날로그(MspInit): PA0/PA1/PA2 ADC, PA4/PA5/PA6 DAC
   *   AF(MspInit): PC6 HRTIM_CHF1, PA9/PA10 USART1
   *   PB8 = BOOT0 (10k 풀다운) — 건드리지 않는다. 나머지 핀은 리셋 상태(아날로그) 그대로. */
  /* USER CODE END MX_GPIO_Init_1 */

  /* GPIO Ports Clock Enable */
  __HAL_RCC_GPIOF_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();
  __HAL_RCC_GPIOC_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOB, GPIO_PIN_13|GPIO_PIN_6|GPIO_PIN_7|GPIO_PIN_9, GPIO_PIN_RESET);

  /*Configure GPIO pins : PB13 PB6 PB7 PB9   (PB9 BZ_ON 은 TIM17 인터럽트가 토글) */
  GPIO_InitStruct.Pin = GPIO_PIN_13|GPIO_PIN_6|GPIO_PIN_7|GPIO_PIN_9;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

  /* USER CODE BEGIN MX_GPIO_Init_2 */

  /* USER CODE END MX_GPIO_Init_2 */
}

/**
  * @brief TIM17 Initialization Function — 부저 토글 타이머 8 kHz (170 MHz /170 /125)
  * @param None
  * @retval None
  */
static void MX_TIM17_Init(void)
{
  htim17.Instance = TIM17;
  htim17.Init.Prescaler = 170-1;
  htim17.Init.CounterMode = TIM_COUNTERMODE_UP;
  htim17.Init.Period = BUZZER_TOGGLE_US-1;
  htim17.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
  htim17.Init.RepetitionCounter = 0;
  htim17.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
  if (HAL_TIM_Base_Init(&htim17) != HAL_OK)
  {
    Error_Handler();
  }
}

/* USER CODE BEGIN 4 */

/* 부저 On/Off — On: TIM17 인터럽트가 PB9 토글 (4 kHz). Off: 타이머 정지 + PB9 LOW (B_Q1 OFF) */
void Buzzer_Out(uint8_t on)
{
	if (on) {
		__HAL_TIM_SET_COUNTER(&htim17, 0);
		HAL_TIM_Base_Start_IT(&htim17);
	} else {
		HAL_TIM_Base_Stop_IT(&htim17);
		HAL_GPIO_WritePin(GPIOB, GPIO_PIN_9, GPIO_PIN_RESET);
	}
}

/// LF Control  — TIM4 update = 1 MHz / (period+1)  (V2 와 같은 의미: Period 는 1 us 를 만든다)
void MX_TIM4_Update(u16 period)
{
  TIM_ClockConfigTypeDef sClockSourceConfig = {0};
  TIM_MasterConfigTypeDef sMasterConfig = {0};

  htim4.Instance = TIM4;
  htim4.Init.Prescaler = period;
  htim4.Init.CounterMode = TIM_COUNTERMODE_UP;
  htim4.Init.Period = TIM4_CLK_PER_US-1;		/* 170 MHz / 170 = 1 MHz (V2: 240-1) */
  htim4.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
  htim4.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
  if (HAL_TIM_Base_Init(&htim4) != HAL_OK)
  {
    Error_Handler();
  }
  sClockSourceConfig.ClockSource = TIM_CLOCKSOURCE_INTERNAL;
  if (HAL_TIM_ConfigClockSource(&htim4, &sClockSourceConfig) != HAL_OK)
  {
    Error_Handler();
  }
  sMasterConfig.MasterOutputTrigger = TIM_TRGO_UPDATE;
  sMasterConfig.MasterSlaveMode = TIM_MASTERSLAVEMODE_ENABLE;
  if (HAL_TIMEx_MasterConfigSynchronization(&htim4, &sMasterConfig) != HAL_OK)
  {
    Error_Handler();
  }
}

void TIM4_OnOff(u8 value)
{
	if(value) 	HAL_TIM_Base_Start_IT(&htim4);
	else 		HAL_TIM_Base_Stop_IT(&htim4);
}

/* IO_DAC (LF_OUTA = 2 × DAC2_OUT1).  입력 value 는 LF_GEN.c 의 16-bit 스케일 (32768 = 중점 2.5 V)
 *   V2 와 같은 변환(÷16 + 21 offset)을 쓴다. offset 21 은 H7 DAC 에서 맞춘 값 — V3 에서 다시 확인할 것. */
void DAC_Out(u16 value){
	value = value/16;
	value = value + 21;
	if(value>4095) value=4095;		/* V2 는 4096 까지 허용(12-bit 넘침) — 바로잡음 */
	HAL_DAC_SetValue(&hdac2, DAC_CHANNEL_1, DAC_ALIGN_12B_R, value);
}

///////////////////
/* PWM 주파수[kHz]·duty[%] — V2 와 같은 식. HRTIM 클럭만 480 MHz → 2.72 GHz (HRTIM_CLK_KHZ).
 *   V2 처럼 고정 상수를 쓴다 — MData.BUS_CLOCK_CAL(CMD_FRQ_CAL_SAVE) 은 V2 에서도 여기 쓰이지 않았다. */
void Wave_Frq_and_Duty_Update(float frq, float duty)
{
	MData.OSET.Frq = frq;
	MData.OSET.Duty = duty;

	if (frq <= 0.0f || duty < 0.0f || duty > 100.0f) return;

	uint32_t period = (uint32_t)((float)HRTIM_CLK_KHZ / frq);
	if (period > PWM_PER_MAX) period = PWM_PER_MAX;			/* 약 41.5 kHz 미만은 최저 주파수로 */
	if (period < 2U * PWM_CMP_MIN) period = 2U * PWM_CMP_MIN;
	uint32_t compare = (uint32_t)(((float)period * (100.0f - duty)) / 100.0f);
	if (compare < PWM_CMP_MIN) compare = PWM_CMP_MIN;
	if (compare > period - PWM_CMP_MIN) compare = period - PWM_CMP_MIN;

	HRTIM_SetPeriod(&hhrtim1, PWM_TIMER_IDX, period);
	HRTIM_SetCompare(&hhrtim1, PWM_TIMER_IDX, HRTIM_COMPAREUNIT_1, compare);

	MData.START_CTL.IsStartFlag=true;
}

void HRTIM_SetPeriod(HRTIM_HandleTypeDef *hhrtim, uint32_t TimerIdx, uint32_t Period)
{
    hhrtim->Instance->sTimerxRegs[TimerIdx].PERxR = Period;
}

void HRTIM_SetCompare(HRTIM_HandleTypeDef *hhrtim, uint32_t TimerIdx, uint32_t CompareUnit, uint32_t Compare)
{
    switch (CompareUnit)
    {
        case HRTIM_COMPAREUNIT_1:
            hhrtim->Instance->sTimerxRegs[TimerIdx].CMP1xR = Compare;
            break;
        case HRTIM_COMPAREUNIT_2:
            hhrtim->Instance->sTimerxRegs[TimerIdx].CMP2xR = Compare;
            break;
        case HRTIM_COMPAREUNIT_3:
            hhrtim->Instance->sTimerxRegs[TimerIdx].CMP3xR = Compare;
            break;
        case HRTIM_COMPAREUNIT_4:
            hhrtim->Instance->sTimerxRegs[TimerIdx].CMP4xR = Compare;
            break;
    }
}

/* 출력 시작 (V2: MX_HRTIM_Init 재호출 + TA1 출력 설정 → V3: 설정은 MX_HRTIM1_Init 에서 끝냄) */
void Wave_Frq_and_Duty_Init( ){
	Wave_Frq_and_Duty_Update(MData.SET.Frq, MData.SET.Duty);
	HAL_HRTIM_WaveformOutputStart(&hhrtim1, PWM_OUTPUT);
	HAL_HRTIM_WaveformCounterStart(&hhrtim1, PWM_TIMER_ID);
}

void FRQ_CAL_CTL()
{
	MData.BUS_CLOCK_CAL = HRTIM_CLK_KHZ; //default set
	Wave_Frq_and_Duty_Update(MData.SET.Frq, MData.SET.Duty);
}

/* USART1 로 송신 — UART_PC.c TxMSG_PC 가 쓴다 */
void UART_Data_Send(u16 size, u8 *data)
{
	HAL_UART_Transmit(&huart1, data, size, 1000);
}

void UART_PC_Recover(void)   /* V3: USART1 단일 포트 */
{
	UART_HandleTypeDef *h = &huart1;
    // 1) UART disable
    CLEAR_BIT(h->Instance->CR1, USART_CR1_UE);
    __DSB();

    // 2) UART clock OFF (Hard reset)
    __HAL_RCC_USART1_CLK_DISABLE();
    HAL_Delay(2);

    // 3) Clear error flags (safety)
    __HAL_UART_CLEAR_OREFLAG(h);
    __HAL_UART_CLEAR_FEFLAG(h);
    __HAL_UART_CLEAR_NEFLAG(h);
    __HAL_UART_CLEAR_PEFLAG(h);
    __HAL_UART_CLEAR_IDLEFLAG(h);

    // 4) UART clock ON
    __HAL_RCC_USART1_CLK_ENABLE();

    // 5) HAL 재초기화
    HAL_UART_DeInit(h);
    HAL_UART_Init(h);

    // 6) RX FIFO flush
    h->Instance->RQR |= USART_RQR_RXFRQ;

    // 7) RX Interrupt 재시작
    Buf_Init_PC();
    HAL_UART_Receive_IT(h, &RxQue1.rx_byte, 1);
}

void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
{
    if(huart->Instance == USART1) PC_Port_RxByte(RxQue1.rx_byte);
}

/* USER CODE END 4 */

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}

#ifdef  USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
