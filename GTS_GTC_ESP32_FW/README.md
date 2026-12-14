# GTS_GTC_ESP32_FW — Gas Flow Controller ESP32 단독 펌웨어 (Phase 2)

STM32(GasFlowCTL_V2)를 제거하고 **ESP-WROOM-32 가 펌프 FET · TVOC ADC · 버튼 · 부저를
직접 구동**하는 펌웨어. 서버와의 UDP 규격은 Phase 1(`gts_gfc_udp`)과 **완전히 동일**하므로
서버(`server/udp_server.py`)·콘솔은 수정하지 않는다.

- 작업 문서: `DOC/GTS_GFC_ESP32_FW.md`
- UDP 규격: `DOC/GTS_GFC_UDP.md`
- 회로: FTLAB 서버 `FAIMS Gas Flow Control_D.kicad_sch` (schematic id 11968)
- STM32 원본: `DOC/GasFlowCTL_V2/Core/Src/MyCTL/MyCTL.c`
- ESP-IDF **v6.1**, target `esp32`

## 빌드 / 플래시

```bash
cp main/wifi_secrets.h.example main/wifi_secrets.h   # SSID/PASS 입력 (최초 1회)
idf.py set-target esp32
idf.py build
idf.py -p /dev/tty.usbserial-0001 flash monitor
```

## 파일 구성

| 파일 | 역할 | Phase 1 대비 |
|---|---|---|
| `main/gfc_config.h` | 핀맵 · 서버 주소 · 주기 · 기본값 | 핀맵 전면 교체 |
| `main/gfc_hw.c/h` | **펌프 FET, ADC, 버튼, 부저** | 신규 — `gfc_uart.c` 대체 |
| `main/gfc_ctrl.c/h` | 주입 시퀀스 + LED | `gfc_uart_*` → `gfc_hw_*`, 버튼 토글 API 추가 |
| `main/gfc_proto.c/h` | UDP 프레임 조립/해석 | 변경 없음 |
| `main/gts_gfc_fw.c` | Wi-Fi, 소켓, 명령 디스패치 | `fill_sensor` 가 hw 계층을 읽음 |

## 핀맵 (회로도 D)

| 기능 | GPIO | 비고 |
|---|---|---|
| Pump1 / 2 / 3 (FET1/2/3) | 32 / 33 / 25 | 330R → FTK2306, Active-High |
| FET4 | 26 | 예비, Off 고정 |
| TVOC CH1 / CH2 | 36 / 39 | ADC1_CH0 / CH3, 12dB 감쇠, 분압 없음 → **입력 ≤ 3.1 V** |
| BTN1 / BTN2 | 34 / 35 | 10k 풀업, Low=눌림. BTN1→Pump1, BTN2→Pump2 토글 |
| 부저 | 27 | 부팅 시 50 ms |
| RED / GREEN LED | 4 / 16 | RED: DOC 7.1 패턴. GREEN: 서버 업로드 정상=0.8 s 점멸, 그 외 Off (2026-10-17) |

## STM32 → ESP32 동작 대응

| STM32 (MyCTL.c) | ESP32 |
|---|---|
| `GasSensor_Read` 250 ms, 5샘플 이동평균, `3.3/4095` | `sensor_task` 250 ms, 5샘플 이동평균, 8회 오버샘플, eFuse 교정 mV |
| `Pump_Value_Control` 변경 채널만 FET 갱신 | `gfc_hw_pump_set` 동일 |
| BTN 500 ms 주기 레벨 검사 → 토글 (꾹 누르면 반복) | 30 ms 디바운스 **눌림 에지 1회** 토글, 500 ms 재입력 금지 |
| `Buzzer_On(50)` 부팅 | `gfc_hw_buzzer(50)` 부팅 (논블로킹) |
| 5초 주기 `0x72` 자동 송신 | 1초 주기 UDP `0x32 SENSOR_DATA` (Phase 1 과 동일) |

## SENSOR_DATA 필드 의미 변화 (서버 호환)

- `volt1/2` : ADC 교정 전압 [V] (STM32 raw×3.3/4095 대신 eFuse 교정값)
- `raw1/2`  : 12bit raw 이동평균 (스케일 동일)
- `co2_1/2` : 0 (I2C SGP30 미사용)
- `flags`   : `UART_OK`(bit3) 는 "하드웨어 정상" 의미로 항상 1, `AUTO_PUSH`(bit7) 는 0
- `err`     : 0 (`POLL_MODE`/`UART_LOST` 해당 없음)
- HELLO `fw` = `1.0.0` (1.x = ESP32 단독)

## 미확정 / 주의

- **AD_Sens 입력 전압**: 회로도상 분압이 없다. 센서 모듈 출력이 3.3 V 를 넘으면 보드 수정 필요.
  분압을 넣으면 `GFC_ADC_DIVIDER` 에 `(R1+R2)/R2` 를 적는다.
- Pump3 는 Pump2 에 종속(DOC U1). 독립 제어가 필요하면 `gfc_ctrl.c` 의 `apply_pumps(1, on, on)` 만 바꾼다.
- I2C Sensor1/2 (GPIO21/22, 19/18) 는 SGP30 용 자리만 있고 미구현.
