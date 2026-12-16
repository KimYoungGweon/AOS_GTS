## AOS_G474_V3_FW_개발작업
1. Main MCU 변경 : STM32F753 -> STM32G474로 변경 [완료]
2. FTLAB 회로자산에서 AOS_MAIN_CTL_V3 참조. PIN MAP
    - 변경전 AOS_MAIN_CTL
    - [완료] 회로자산 [12244] AOS_MAIN_CTL_V3_2_MCU / [12243] _3_ANALOG 넷리스트 기준 (아래 핀맵)
3. PWM출력 동일 : MCU 변경에 따른 내부방식 수정 [완료] — HRTIM TIMER_F CHF1 (PC6)
4. DAC(LTC2602 2ch) -> 내부 DAC1_OUT1(CV), OUT2(VSET). IO_DAC -동일하게 사용 [완료] — IO_DAC 은 DAC2_OUT1(PA6)
5. ADC : MCP3202 : ION_SENSE, HV_VS -> Internal ADC 사용(HV_VS 추가) [완료] — "추가" = HV_IS (ADC_HVI, PA2)
6. EEPROM : Calibration 값 저장 -> 내장 FlashRom 저장 [완료]
7. /AOS_H753_V2 코드를 참조해서 만들것. [완료]
8. /AOS_G474_V3 에 작성할것.  소스구성으로 /AOS_H753_V2 코드와 형식을 유사하게 할것. [완료]



## 기타사항
1. 반듯이 질문을 하고 작업할것. 임의 작업 금지 [완료] — 2026-12-14 질의응답 아래 기록
2. [완료] 표시할것. [완료]



---

## 작업 기록 — 2026-12-14 [완료 — 실장비 확인 전]

> 소스 `AOS_G474_V3` (V2 `AOS_H753_V2` 에서 출발). **arm-none-eabi-gcc 13.2 전체 빌드 통과, 경고 0** (ROM 86.7 KB / 480 KB, RAM 53.6 KB / 128 KB). 실장비 검증 전.

### 질의응답 (작업 전 확정)

| 질문 | 결정 |
|---|---|
| J_PC(USART2) 없음 — PC 포트 | **PC UART 사용 안 함** → USART1(ESP32) 단일 포트로 단순화 (RxQue[2]·활성 포트 전환 삭제) |
| 지시서 5번 "HV_VS 추가" | **HV_IS** (ADC_HVI, PA2) 를 뜻함 → **MData 에만 저장** (프로토콜 송신 안 함) |
| PWM 타이머 | **HRTIM TIMER_F CHF1** |
| 프로젝트 골격 | Claude 가 직접 구성 (ST GitHub G4 HAL V1.2.7) |
| Flash 저장 방식 | 마지막 32 KB + EEPROM 주소 호환 계층 `FlashRom.c` |

### V3 핀맵 (STM32G474RET6 LQFP64, 회로자산 [12244] M_U1)

| 핀 | 포트 | 네트 | 기능 | V2 대비 |
|---|---|---|---|---|
| 12 | PA0 | ADC_ION | ADC1_IN1 | MCP3202 CH0 → 내장 ADC (Ion_Sens ÷2) |
| 13 | PA1 | ADC_HVVS | ADC1_IN2 | MCP3202 CH1 → 내장 ADC (HV_VS ÷2) |
| 14 | PA2 | ADC_HVI | ADC1_IN3 | **신규 HV_IS** (HV_GND 리턴 ×4) |
| 18/19 | PA4/PA5 | DAC_CV / DAC_HV | DAC1_OUT1 / OUT2 | LTC2602 → 내장 DAC |
| 20 | PA6 | IO_DAC | DAC2_OUT1 | V2 PA4 DAC1 → DAC2 |
| 38 | PC6 | PWM | HRTIM1_CHF1 (AF13) | V2 HRTIM CHA1 |
| 43/44 | PA9/PA10 | ESP_RX/ESP_TX | USART1 | 동일 (ESP32-S3-MINI-1 온보드) |
| 35 | PB13 | Bias_SW | GPIO | 동일 |
| 60/59/62 | PB7/**PB6**/PB9 | RED/GREEN/BZ_ON | GPIO | GREEN PB8 → **PB6** (PB8 = BOOT0) |
| 5/6 | PF0/PF1 | 8 MHz 수정 | HSE | |
| 28 | VREF+ | +2.5V_R | ADC·DAC 기준 | VREFBUF 미사용(리셋 기본 HiZ) |

아날로그 스케일 (회로 계산): CV = 4·Vdac − 5 V (−5 ~ +5 V), HVSet = 2·Vdac (0~5 V), LF_OUTA = 2·IO_DAC (0~5 V). ADC 입력 0~5 V → 0~4095 로 V2 와 같은 스케일.

### 파일별 변경

| 파일 | 변경 |
|---|---|
| `main.c` | 새로 작성 — HSE 8 MHz → 170 MHz (boost), ADC1/DAC1/DAC2/HRTIM1(TF1)/TIM2·3·4/USART1 초기화, `Wave_Frq_and_Duty_*` 를 HRTIM F 로, `UART_PC_Recover()` 단일 포트, `DAC_Out` → DAC2 |
| `stm32g4xx_hal_msp.c` / `_it.c` / `_it.h` / `_hal_conf.h` | G4 용으로 작성. USART2·SPI1 삭제 |
| `AIN.c/.h` (신규) | 내장 ADC1 — `AIN_Read / _Avg / _Avg_ms` (구 MCP3202 함수와 같은 모양). 92.5 cycle + 하드웨어 오버샘플 ×16 |
| `IDAC.c/.h` (신규) | 내장 DAC1 — `IDAC_Set(IDAC_CH_CV/HV, 0~4095)` (구 `LTC2602_COMMAND`) |
| `FlashRom.c/.h` (신규) | 내장 Flash 0x0807_8000~0x0807_FFFF 를 구 EEPROM 주소 0x0000~0x7FFF 에 1:1. 페이지(2 KB/4 KB 자동) read-modify-erase-program, 바뀐 내용 없으면 안 지움 |
| `CAL_CTL.c/.h` | EEPROM → FlashRom. SN 별 16-bit DAC 기본 테이블을 끝에서 12-bit 로 환산(÷16). DAC 클램프 65535 → 4095. **DAC 테이블 Y > 4095 는 CAL_WRITE 거부**. HV_IS(type 2) 보간 `Find_Cal_Result_for_ADC_IS_HV` 추가 |
| `Hmap_Cfg.c` | EEPROM 바이트 루프 → `FLASHROM_WRITE_BUF` 한 번 (페이지 반복 지우기 방지) |
| `MyCTL.c/.h` | MCP3202/LTC2602/EEPROM → AIN/IDAC/FlashRom. 30 ms 마다 HV_IS 도 읽어 `MData.SENSE.HV_Is(_adc)`. GREEN 토글 PB6. **`Parameter_Set_Control()` CV/HV 인자 뒤바뀐 V2 버그 수정** |
| `UART_PC.c/.h` | USART1 단일 포트 (`RxQue1` 하나). 파서·프레임·0x03 배치 그대로 (device 바이트 0x02 유지) |
| `MyGPIOSet.h` | V3 핀만 (RED PB7, GREEN PB6, BZ PB9, BIAS PB13) |
| `Util.c` | `delay_us` NOP 루프(480 MHz 기준) → DWT 사이클 카운터 |
| `ScanCTL.c`, `Hmap.c` | MCP3202 호출 → AIN |
| 링커 `STM32G474RETX_FLASH.ld` | ROM 480 KB + `FLASHROM` 32 KB 영역 |
| `.project` `.cproject` `.ioc` | G474RETx 로 손으로 작성 — CubeMX 로 재생성하면 결과를 한 번 대조할 것 |
| 삭제 | `MCP3202.c/h`, `LTC2602.c/h`, `EEPROM.c/h`, `stm32h7xx_*` |

### ⚠️ 후속 — 서버 캘리브레이션 (중요)

- 서버 `caltable` 은 DAC 를 16-bit 로 가정 (HV_DAC 풀스케일 60000, CV 65535). **V3 는 12-bit(0~4095)**.
- F/W 는 Y > 4095 인 DAC 테이블을 거부하도록 해 두었다 (받으면 낮은 설정에서도 최대 HV 가 나간다).
- → V3 보드 보정 전에 서버 `HV_DAC_FS`·CV 풀스케일을 장비(보드)별 설정으로 바꿔야 한다 (V3: HV 4095·CV 4095).
- HV_VS(type 1) 는 V2 와 같은 0~4095 스케일이라 그대로 쓸 수 있다.

### 그 밖의 확인·후속

- 0x03 device 바이트 0x02 유지 — V3 를 0x03 으로 구분할지 결정 필요
- HV_IS 기본 테이블(4095 → 50 mA)은 자리값 — HV_GND 션트값 확인 후 보정
- `DAC_Out` 의 +21 offset 은 H7 에서 맞춘 값 — V3 에서 LF_OUTA 로 다시 확인
- DAC2(IO_DAC) 버퍼 ON → 출력 양 끝 약 0.2 V 는 못 냄 (LF 진폭 끝단 확인)
- PWM 하한 약 41.5 kHz (×16). 현재 사용 범위 200~800 kHz 는 여유 있음
- ST-LINK 로 **전체 칩 지우기(Full chip erase) 하면 보정값(마지막 32 KB)도 지워진다** — 섹터 지우기로 플래시할 것
- 온보드 ESP32-S3 브리지 F/W (V2 는 ESP32) 는 이번 범위 밖

### 벤치 점검표

- [ ] 부팅: RED 200 ms 토글, 부저 1회, ESP32 가 서버 연결되면 GREEN(PB6) 점멸
- [ ] PC6: 500 kHz 50 % → 인버터 뒤 PWM_OutA, 주파수·duty 변경 확인 (200 / 800 kHz)
- [ ] CV: 0 V 설정 → J_CON.3 ≈ 0 V, −5 / +5 V 끝단
- [ ] HV: 낮은 전압부터 HVSet(J_HV_PS.3) 확인 후 HV
- [ ] 0x03 의 adcAvg_P 가 Ion 입력에 반응, HV_Vs 가 HV 에 따라 움직임
- [ ] 디버거로 `MData.SENSE.HV_Is_adc` 확인
- [ ] CAL_WRITE(12-bit 테이블) → CAL_QUERY 되읽기 → 재부팅 후 유지 (FlashRom)
- [ ] HMAP_CFG_SAVE → 재부팅 후 유지
- [ ] LF 변조 On: LF_OUTA 파형 (200 Hz)
- [ ] 0x80 단발 / 0x8B run 의 Bias 시퀀스, 0x8C abort


---

## 수정 — 2026-12-15 (실장비 1차 동작 OK 후) [완료 — 빌드 통과, 경고 0 / 실장비 확인 전]

1. **HV Range 0~200 V (HVSet 0~5 V)** [완료]
   - `CAL_CTL.c` `Set_Cal_Default_Factor_DAC_HV()` — HV 기본 테이블을 선형 2점 **0 V → 0, 200 V → 4095** 로 (SN 별 구 보드 표는 쓰지 않음)
   - `IDAC.h` `HV_MIN_V 0` / `HV_MAX_V 200` 추가, `MyCTL.c` `HV_Volt_Set()` 에서 0~200 V 로 제한, `MinV[0]/MaxV[0]` = 0 / 200
   - ※ FlashRom 에 저장된 HV_DAC 보정(type 0)이 있으면 그것이 기본값보다 우선한다
2. **LF 기본 주파수 200 → 100 Hz** [완료] — `MyCTL.c` `System_Init()` 두 곳
3. **부팅 부저 안 울림** [완료] — 원인: V3 의 B_BZ **FUET-4020 은 수동형(전자기) 4 kHz 부저**라 DC(PB9 HIGH)로는 소리가 안 난다 (V2 GEC05S 는 능동형). 부팅뿐 아니라 **모든 부저**가 안 울렸을 것.
   - TIM17 8 kHz 인터럽트에서 PB9(GPIO) 토글 → 4 kHz 50 % 구형파 (`main.c` `MX_TIM17_Init` / `Buzzer_Out`, `stm32g4xx_it.c` `TIM1_TRG_COM_TIM17_IRQHandler`, 우선순위 1)
   - `DO_BUZZER()` 매크로는 그대로 → `Buzzer_On/Off` 등 호출부 변경 없음
   - `.ioc` 에 TIM17 반영

점검: 부팅 시 부저 200 ms (4 kHz), 명령 수신 부저, HV 200 V 설정 → HVSet ≈ 5 V, 250 V 설정 → 200 V 로 제한, LF On → 100 Hz

4. **PWM Duty 반전 — V2 와 동일 확인** [완료, 코드 변경 없음]
   - V2 현재 코드: `compare = period × (100 − duty) / 100`, CMP1 Set · PER Reset · 극성 HIGH → PC6 High = duty % → 인버터(P_U1) 뒤 **PWM_OutA = (100 − duty) %** (설정 80 % → 출력 20 %)
   - V3 도 같은 식·같은 출력 조건 (HRTIM TIMER_F) → 같은 반전 출력. 인버터 P_U1 도 V3 회로에 그대로 있음
   - 참고: `AOS_H753_V2_프로그램_수정_사항_정리.md` 의 2026-10-24 항목(`PWM_INVERT_FOR_P_U1`, 설정 duty = 출력 duty)은 현재 V2 코드에 없다 → 반전 방식으로 되돌려진 상태
