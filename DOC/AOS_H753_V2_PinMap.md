# AOS_H753_V2 — Pin map (AOS Control_V_2_0_0A 회로도 기준)

> 출처: 사내 회로자산 DB `AOS Control_V_2_0_0A.SchDoc` (2026-09-28) M_U1 STM32H753VIT6 LQFP100 넷리스트
> 비교 대상: `AOS_H753_V2` 현재 소스 (= `DOC/AOS_H753_V1_Single` 복사본)

## 1. V2 보드에 실제 연결된 MCU 핀 (전체)

| 핀 | 포트 | 네트 | 연결 | 현재 F/W | 판정 |
|---|---|---|---|---|---|
| 15 | PC0 | ROM_SI | AT25256B SI | `DO_EEPROM_SDI` PC0 | 동일 |
| 16 | PC1 | ROM_SCK | AT25256B SCK | `DO_EEPROM_SCK` PC1 | 동일 |
| 17 | PC2 | ROM_CS | AT25256B CS | `DO_EEPROM_CS` PC2 | 동일 |
| 18 | PC3 | ROM_SO | AT25256B SO | `DI_EEPROM_SDO` PC3 | 동일 |
| 20 | VREF+ | +2.5V_R | AD1582 2.5 V | (내부 ADC 미사용) | — |
| 24 | PA2 | UART_Tx | J_PC.1 (PC 직결) | USART2_TX | 동일 핀 — **용도 확인(질문 1)** |
| 25 | PA3 | UART_Rx | J_PC.2 | USART2_RX | 동일 핀 — **용도 확인(질문 1)** |
| 28 | PA4 | IO_DAC | DAC1_OUT1 → MCP6072 → LF_OUTA(J_CON.4) | DAC1 CH1 | 동일 |
| 29 | PA5 | AD_SCK | MCP3202 CLK | PE8 (bit-bang) / PA5=LTC2602B CS | **변경** |
| 30 | PA6 | AD_SDO | MCP3202 DOUT | PC11 / PB11 | **변경** |
| 31 | PA7 | AD_SDI | MCP3202 DIN | PE10 | **변경** |
| 32 | PC4 | AD_CS | MCP3202 CS | PE7 (CS1) / PB12 (CS2) | **변경, 1개로 통합** |
| 36 | PB2 | DA_DIN | LTC2602 DIN | PE11 | **변경** |
| 37 | PE7 | DA_CS | LTC2602 CS | PE13 | **변경** (PE7 은 구 MCP CS1 — 역할 바뀜) |
| 52 | PB13 | Bias_SW | BP_Q1 → 릴레이 BP_U2 (HV_Bias) | `DO_BIAS` PB13 | 동일 |
| 63 | PC6 | PWM | SN74LVC1G14 → PWM_OutA(J_CON.1) | HRTIM_CHA1 | 동일 |
| 68 | PA9 | ESP_RX | ESP32 IO16 (U2RXD) | USART1_TX | 동일 (ESP32 브리지) |
| 69 | PA10 | ESP_TX | ESP32 IO17 (U2TXD) | USART1_RX | 동일 (ESP32 브리지) |
| 72/76/77/89/90 | PA13/PA14/PA15/PB3/PB4 | JTMS/JTCK/JTDI/JTDO/JTRSTn | J_JT | SWD | JTAG 5선 결선, SWD 로 써도 됨 |
| 78 | PC10 | DA_CLK | LTC2602 SCK | PE12 | **변경** |
| 93 | PB7 | RED | ML_D1 | `DO_LED` PB7 | 동일 |
| 95 | PB8 | GREEN | ML_D2 | `DO_YELLOW` PB8 | 동일 (이름만 GREEN) |
| 96 | PB9 | BZ_ON | B_Q1 → 부저 | `DO_BUZZER` PB9 | 동일 |
| 12/13 | PH0/PH1 | OSC | 8 MHz | HSE | 동일 |
| 14 | NRST | SYS_RESETn | J_JT.7 | — | 동일 |
| 94 | BOOT0 | → GND (1k) | — | — | — |

MCP3202 채널: **CH0 = Ion_Sens** (J_Ion.2), **CH1 = HV_VS** (J_HV_PS.4, 100 Ω 필터).
LTC2602 채널: **A(0) = CV** (OP-07 → J_CON.3), **B(1) = HVSet** (MCP6072 → J_HV_PS.3).

## 2. 현재 F/W 가 쓰지만 V2 보드에 없는 핀 (삭제·정리 대상)

| 기능 | 핀 | 처리 |
|---|---|---|
| AD7739 #1 (HV_VS, FAN_VS) | PD8 RDY, PD9 CS, PD10 SCK, PD14 SDO, PD15 SDI | **삭제** — HV_VS 는 MCP3202 CH1 로 이관, FAN_VS 삭제 |
| AD7739 #2 / #3 (Ion ±) | PE7/PE8/PE10/PE9/PC11, PB12/PB11 | **삭제** — 이미 MCP3202 로 대체됐던 핀들, 이제 PA5~7/PC4 로 이동 |
| MCP3202 #2 (Gas ch) | PB12 CS2, PB11 DOUT2 | **삭제** — MCP3202 1개 |
| Ion 극성 릴레이 Bias_P/P2/N/N2 | PC7, PC8, PC12, PC13 | **삭제** — Ion Current + only |
| LTC2602B (LF 모듈레이터) | PA5 CS, PE12 CLK, PE11 SDI | **삭제** — 코드 이미 주석, PA5 가 AD_SCK 로 재사용됨 |
| MCP4161 (FAN) | PB10 CS, PD11 SCK, PC9 SDI | **삭제** — FAN_PS 삭제 |
| AD9850 (HF) | PB12/13/14/15 | **삭제** — V2 미탑재 (PB13 은 Bias_SW 와 충돌하므로 반드시 제거) |
| START 신호 | PB0 | 삭제 (미결선) |
| Jog | PE3, PE4, PE5 | 삭제 (V2 미탑재) |
| 버튼 1~5 | PD0, PD1, PD2, PA11, PA12 | 삭제 |
| 버튼 LED 1~5 | PD3, PD4, PD5, PE0, PE1 | 삭제 |
| HRTIM_CHB2 | PA8 | 미결선 — 설정만 남겨둠 (무해) |
| PA0 입력, PB6 출력, PE13 등 | — | 미결선, .ioc 에서 제거 |
| LCD UART | (USART2 로 재배치돼 있었음) | V2 에 LCD 커넥터 없음 → **UART_LCD.c 코드 정리(질문 2)** |
