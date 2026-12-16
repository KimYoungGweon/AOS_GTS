### AOS Main Control ESP32 Bridge Code 작업
1. GTS_GFC_ESP32_FW.md 화일에서 추가된 id_util 작업을 추가해서 넣을것.
2. 도면 변경된 사항이 있는 FTLAB 회로자산에서 확인하고 없으면 코드 수정할것.
3. ESP32_UDP_Bridge_규격.md 이 기본 화일임.
4. /gts_aos_bridge  코드를 update 할것.


---

## [완료] 2026-10-17 — V2 보드(내장 ESP32) 대응

### 1. id_util 작업 → 이미 반영돼 있음 (확인)
`GTS_GFC_ESP32_FW.md` 의 2026-10-17 두 항목(장치 ID 콘솔 설정, WiFi 시리얼 설정 + 0x92 NET_STATUS)은
`gts_aos_bridge/main/` 에 **같은 날 함께 적용**돼 있었다 — `dev_id.c/h`, `AOS_DID_DEFAULT 0`, hostname `gts-aos-NN`,
NVS WiFi 우선·`wifi_secrets.h` 폴백, 1초 주기 `0x92`. 이번에 추가로 손댈 것은 없었다.

### 2. FTLAB 회로자산 확인 결과 ★ 도면이 바뀌었다
최신 Main Controller 도면 **AOS Control_V_2_0_0A** (schematic id 8816, 2026-09-28,
`Circuit_Archive_Altium/2026_Work/FAIMS/V2/`). 이전 V1.7.x 에는 ESP32 가 없었고(외장 모듈을 J_PC 에 연결),
V2 부터는 **ESP-WROOM-32 가 보드에 내장**된다. 질문 → "내장 ESP32 를 사용함" 으로 결정.

| ESP32 핀 | 네트 | 상대 | 비고 |
|---|---|---|---|
| GPIO17 (U2TXD) | ESP_TX | STM32 PA10 = **USART1_RX** (LQFP100 핀 69) | 코드 `AOS_UART_TX_PIN 17` 그대로 |
| GPIO16 (U2RXD) | ESP_RX | STM32 PA9 = **USART1_TX** (핀 68) | 코드 `AOS_UART_RX_PIN 16` 그대로 |
| GPIO1/3 (U0 TX0/RX0) | TX0/RX0 | 5핀 헤더 "9"(CON5) | **USB-UART 칩 없음** |
| EN / IO0 | ESP_EN / IO0_EN | 헤더 3·4번, 1k·10k 풀업 | 자동리셋 어댑터로 플래시 가능 |
| GPIO32 / 33 | — | 미연결 | ESP32 쪽 LED 없음 |
| 3V3 | +3.3V_D | LM1085-3.3 (PS_U2) | STM32 와 공용 |

헤더 "9" 핀 배치: **1 RX0 · 2 TX0 · 3 EN · 4 IO0 · 5 GND**.
보드 LED 는 STM32 **PB7 = RED, PB8 = GREEN** (F/W 의 `DO_YELLOW(PB8)` 가 V2 에서는 GREEN).

**문제:** STM32 F/W(`DOC/AOS_H753_V1_Single`)는 PC 프로토콜(`UART_PC.c`, 38400)을 **USART2(PA2/PA3 → J_PC)** 에서
돌리고, 내장 ESP32 가 붙은 **USART1 은 9600 LCD 송신 전용**(`UART_LCD.c`)이었다. 그대로는 브리지가 STM32 와 통신 불가.

### 3. 수정 내용

**STM32 F/W (`DOC/AOS_H753_V1_Single`) — USART1 ↔ USART2 역할 교체**

| 파일 | 변경 |
|---|---|
| `Core/Src/main.c` | `HUART_PC`=huart1 / `HUART_LCD`=huart2 매크로. USART1 **38400**, USART2 **9600**. `UART_Data_Send`→USART1, `UART_Data_Send_LCD`→USART2. 부팅 `HAL_UART_Receive_IT(&HUART_PC)`. `UART2_Recover()` → `UART_PC_Recover()` (USART1 클럭/핸들). `HAL_UART_RxCpltCallback` 이 USART1 을 본다 |
| `Core/Inc/main.h` | `UART_PC_Recover()` 프로토타입 |
| `Core/Src/stm32h7xx_it.c` | `USART2_IRQHandler` → **`USART1_IRQHandler`** (ORE/FE/NE 복구 플래그 그대로), extern huart1 |
| `Core/Src/stm32h7xx_hal_msp.c` | NVIC `USART1_IRQn` 켜고 `USART2_IRQn` 제거 (USART2 는 폴링 송신만) |
| `AOS_H753_V1_Single.ioc` | `USART1.BaudRate=38400`, `USART2.BaudRate=9600`, `NVIC.USART1_IRQn` — CubeMX 재생성해도 유지되게 |
| `Core/Src/Header/MyGPIOSet.h` | `DO_YELLOW` 주석: V2 는 PB8=GREEN |

`arm-none-eabi-gcc 15.2` 로 수정 파일 6개 `-fsyntax-only -Wall` 통과. **CubeIDE 전체 빌드·플래시는 미실시.**
LCD 가 J_PC(USART2, 9600) 로 나가게 되므로, J_PC 에 LCD 를 쓰지 않으면 영향 없음.

**ESP32 브리지 (`gts_aos_bridge`)**

| 파일 | 변경 |
|---|---|
| `main/aos_config.h` | 헤더 주석을 V2 핀맵·헤더·LED 로 전면 교체. **`AOS_LED_ENABLE 0`** 신설 (GPIO32/33 미연결). UART 절 주석 갱신 |
| `main/aos_ctrl.c` | LED GPIO 설정·구동을 `#if AOS_LED_ENABLE` 로 감쌈. 패턴 계산은 그대로(외장 모듈용 1 로 복귀 가능). 0x92 송신은 LED 와 무관하게 유지 |

핀(17/16)·baud(38400)·2 byte SIZE·0x92 는 변경 없음. ESP-IDF v6.1 `idf.py build` 통과 (경고 0, 앱 0xCB2C0 B, 21 % 여유).

### 4. 설정·플래시 방법 (V2 보드)
1. USB-TTL 어댑터(3.3 V, DTR/RTS 자동리셋형 권장)를 헤더 "9" 에 연결: 어댑터 TX→**1 RX0**, RX→**2 TX0**, RTS→**3 EN**, DTR→**4 IO0**, GND→**5 GND**. 자동리셋 없는 어댑터면 IO0 를 GND 에 물린 채 EN 을 잠깐 GND 로 → 다운로드 모드.
2. `idf.py -p <port> flash monitor`
3. `cd ID_Set_Util && python3 id_util.py check` → `set N` → `wifi` (같은 어댑터·포트)
4. STM32 는 CubeIDE 로 재빌드·플래시(J_JT SWD). 부팅 후 브리지 로그에 `0x02` 응답이 오고 보드 **GREEN(PB8)** 이 0.5 s 점멸하면 경로 OK.

### 4-1. 버그 수정 — `ID=n` / `WSET=` 가 `ERR unknown` (2026-10-17, 실보드에서 발견)
`dev_id.c` `con_handle()` 이 `'='` 를 찾은 뒤 토큰을 NUL 로 끊지 않아 `"ID=1"` 이 `"ID"` 와 `strcmp` 불일치.
`if (arg) *arg++ = 0;` 로 수정 — `gts_aos_bridge`, `GTS_GTC_ESP32_FW`, `ID_Set_Util/esp32` 세 사본 모두.
인자 없는 `ID?`·`REBOOT`·`WSCAN` 은 영향이 없어서 `check` 만 되고 `set`/`wifi` 가 안 됐던 것.

- **V2 보드 실측 (2026-10-17)**: 재플래시 후 `id_util.py -p /dev/tty.usbserial-0001 set 1` → **OK**. USB-TTL 어댑터를 헤더 "9" 에 연결한 상태.
- GFC(`GTS_GTC_ESP32_FW`) 는 같은 수정이 들어갔으나 **재플래시 미실시** — 다음 보드 작업 때 올릴 것.

### 실보드 확인 현황

| 항목 | 상태 |
|---|---|
| ESP32 플래시 (USB-TTL, 헤더 "9") | ✅ |
| `id_util.py check` / `set N` | ✅ DID=1 |
| `id_util.py wifi` / 서버 HELLO 수신 | 미확인 |
| STM32 F/W (USART1 전환) CubeIDE 빌드·플래시 | 미실시 |
| 브리지 ↔ STM32 0x02 응답, GREEN(PB8) 점멸 | 미확인 (STM32 플래시 후) |

### 5. 남은 일
- `id_util.py wifi` 로 WiFi 저장 → 서버에 HELLO/STATUS 올라오는지
- CubeIDE 전체 빌드 → V2 보드 STM32 플래시(J_JT SWD) → 브리지 ↔ STM32 0x02/0x2A/0x92 실측
- GFC 보드 `dev_id.c` 수정분 재플래시
- `GTS_AOS_Bridge.md` STEP 3 절차로 회귀 (HV/FRQ/DUTY/CV, LF, 캘리브레이션 0x46~0x4B, heatmap 0x86)
- V1.7 보드(외장 모듈, J_PC)를 다시 쓸 일이 있으면 STM32 는 옛 F/W, ESP32 는 `AOS_LED_ENABLE 1` 로

## [완료] 2026-11-22 — Ion Detection Bias 명령

- UDP `0x5C AOS_CMD_BIAS` (S→A 4 B: u8 op, pad[3]) → STM32 UART `0x91 CMD_BIAS_ONOFF [op]`, UART 송신 뒤 ACK (op > 2 는 RANGE)
- op 0 = 릴레이 Off · 1 = On · 2 = Bias 시퀀스 (HV 200 V → 릴레이 3 s → 원래 HV, STM32 `Hmap_Bias_Reset`)
- 서버 `POST /api/aos/{id}/bias {op: pulse|on|off}` (측정·캘리브레이션 중 거부), 웹 장비 상세 수동 제어 패널 버튼


---

## [완료] 2026-12-15 — V3 보드(ESP32-S3-MINI-1, STM32G474) 지원 (fw 0.4.0)

> 새 AOS Controller **AOS_MAIN_CTL_V3** (FTLAB 회로자산 프로젝트 6437, 시트 [12244] _2_MCU, 2026-11-30).
> 질의응답으로 확정: **한 소스·타겟별 핀맵** / model `GTS-AOS` 유지·fw `0.4.0` / **프로토콜 무변경**(이식만).

### 1. 도면 확인 (W_U1 · W_J1 넷리스트)

| ESP32-S3 핀 | 네트 | 상대 | V2 대비 |
|---|---|---|---|
| IO17 (UART1 TX) | ESP_TX | STM32G474 **PA10** = USART1_RX (LQFP64 핀 44) | 같은 번호 |
| IO18 (UART1 RX) | ESP_RX | STM32G474 **PA9** = USART1_TX (핀 43) | **16 → 18** |
| TXD0 / RXD0 (IO43/44) | TX0 / RX0 | 5핀 헤더 **W_J1**: 1 RX0 · 2 TX0 · 3 EN · 4 IO0 · 5 GND | 헤더 배열 동일 |
| EN / IO0 | ESP_EN / IO0_EN | W_R1·W_R2 10k 풀업, W_C2 105 | |
| USB D+/D- (IO19/20) | — | 미연결 | 플래시·id_util 은 USB-TTL 어댑터 (V2 와 같음) |
| 그 외 GPIO | — | 미연결 | LED 없음 (보드 LED = STM32 PB7 RED, **PB6 GREEN**) |

모듈 ESP32-S3-MINI-1-**N8** → flash 8 MB (PSRAM 없음). 3V3 는 +3.3V_D 공용.

### 2. 수정 내용 (`gts_aos_bridge`)

| 파일 | 변경 |
|---|---|
| `main/aos_config.h` | 머리 주석에 V3/V2 두 보드 표. `#if CONFIG_IDF_TARGET_ESP32S3` → **UART1, TX 17 / RX 18**, `AOS_BOARD_NAME "V3/esp32s3"`; `ESP32` → UART2, 17/16, `"V2/esp32"`; 그 외 타겟은 `#error`. `AOS_FW_VERSION "0.4.0"` 신설 |
| `main/gts_aos_bridge.c` | HELLO·`ID?` fw 를 `AOS_FW_VERSION` 으로, 부팅 로그 `AOS Bridge fw 0.4.0 board V3/esp32s3 (target esp32s3)` |
| `CMakeLists.txt` | 빌드 명령 주석 |
| `sdkconfig.defaults` / `sdkconfig.defaults.esp32s3` | 신설. 기존 `sdkconfig`(esp32) 는 전부 IDF 기본값이었음을 확인. S3 는 `CONFIG_ESPTOOLPY_FLASHSIZE_8MB` |
| `.vscode/settings.json` | `idf.adapterTargetName esp32s3`, `idf.buildPath build_s3` |
| `.gitignore` | `build_s3/`, `sdkconfig.s3*` |

프로토콜(UDP 0x40~0x5C, UART 0x02/0x03/0x05/0x2A/0x52/0x91/0x92/0xA0/0xA1, 0x80 계열)·baud 38400·2 byte SIZE·`dev_id.c` 콘솔 모두 **무변경**.
S3 의 UART0 기본 핀이 모듈 TXD0/RXD0(IO43/44) 이라 콘솔(`dev_id.c`, UART_NUM_0)도 그대로 헤더로 나온다.

### 3. 빌드 (ESP-IDF v6.1, 둘 다 통과·경고 0)

```bash
cd gts_aos_bridge
# V3 (ESP32-S3) — 별도 build 폴더·sdkconfig 로 V2 설정과 섞이지 않게
idf.py -B build_s3 -D SDKCONFIG=sdkconfig.s3 set-target esp32s3 build
idf.py -B build_s3 -D SDKCONFIG=sdkconfig.s3 -p /dev/tty.usbserial-0001 flash monitor
# V2 (ESP32) — 기존 그대로
idf.py set-target esp32 build
```

- S3 앱 0xCB3F0 B (1 MB 파티션 21 % 여유), esp32 앱 0xCB530 B. 바이너리 문자열로 `V3/esp32s3` / `V2/esp32` 각각 들어간 것 확인.
- `set-target` 은 처음 한 번만. 이후는 `idf.py -B build_s3 -D SDKCONFIG=sdkconfig.s3 build` 로 충분.

### 4. V3 보드 플래시·설정 절차

1. USB-TTL 어댑터(3.3 V) → **W_J1**: TX→1 RX0, RX→2 TX0, RTS→3 EN, DTR→4 IO0, GND→5. (V2 헤더 "9" 와 같은 배열)
2. 위 S3 `flash monitor` → 부팅 로그 `board V3/esp32s3`, `DID NOT SET` 경고
3. `cd ID_Set_Util && python3 id_util.py check`(`FW=0.4.0`) → `set N` → `wifi`
4. STM32G474 F/W(`AOS_G474_V3`) 올린 뒤: 브리지 로그에 `0x02` 응답, 보드 **GREEN(PB6)** 0.5 s 점멸이면 경로 OK

### 5. 실보드 확인 현황 / 남은 일

| 항목 | 상태 |
|---|---|
| esp32s3 / esp32 빌드 | ✅ |
| V3 보드 플래시 (W_J1, USB-TTL) | 미실시 |
| `id_util.py check` / `set N` / `wifi` | 미실시 |
| 브리지 ↔ STM32G474 0x02 응답, GREEN(PB6) | 미실시 |

- ⚠️ V3 STM32 는 **12-bit DAC** — 웹 캘리브레이션 서버 쪽 풀스케일(`HV_DAC_FS` 등) 보드별 설정은 `AOS_G474_V3_FW.md` 후속 그대로 남아 있음 (브리지는 테이블을 해석하지 않으므로 무관)
- 0x03 device 바이트는 V3 도 0x02 — 서버에서 V3 를 구분하려면 별도 결정 필요
