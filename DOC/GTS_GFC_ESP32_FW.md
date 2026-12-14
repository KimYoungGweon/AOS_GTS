### GTS / GFC — ESP32 UDP 

1. 참조문서 GTS_GFC_UDO.md 
2. 초기 UDP Server upload를 위한 stm32와 udp server upload 를 위한.. bridge 코드임
3. stm32를 삭제하고 esp32-wroom 으로 제어함. 회로참조 : FTLAB 서버에 FAIMS Gas Flow Control_D.kicad_sch 을 참조할것.
    - pin 배치등. 
4. stm32z코드 : /DOC/GasFlowCTL_V2    stm32QubeIDE
5. /AOS_GTS/GTS_GTC_ESP32_FW 에 작업할것.


## 기타사항
1. 작업 완료시 [완료] 표시할것.
2. 문의사항은 반듯이 질문후에 시작할것.

---

## [완료] 2026-10-16 — ESP32 단독 펌웨어 1차 작성 (빌드 통과)

### 확정한 사항 (질문 → 답변)

| # | 질문 | 결정 |
|---|---|---|
| Q1 | 12V FET 4채널 배정 | **FET1/2/3 = Pump1/2/3, FET4 예비**. Pump3 는 Pump2 종속 유지 (DOC U1) |
| Q2 | TVOC 센서 읽기 | **ADC (GPIO36/39) 만 사용**. I2C SGP30 미구현 (STM32 V2 와 동일) |
| Q3 | ADC 환산 기준 | **3.3V, 센서 출력 ≤ 3.3V 전제**. eFuse 교정 mV 사용, `GFC_ADC_DIVIDER` 로 분압 대응 |
| Q4 | 프로젝트 구성 | **`gts_gfc_udp` 복사 → UART 계층만 GPIO/ADC 로 교체**. UDP 규격·서버 무변경 |

### 산출물 — `GTS_GTC_ESP32_FW/`

| 파일 | 내용 |
|---|---|
| `README.md` | 빌드법 · 핀맵 · STM32 대응표 · 미확정 사항 |
| `main/gfc_config.h` | 회로도 D 핀맵 전면 교체 (아래 표) |
| `main/gfc_hw.c/h` | **신규** — 펌프 FET · ADC(oneshot+line-fitting 교정) · 버튼 · 부저. `gfc_uart.c` 대체 |
| `main/gfc_ctrl.c/h` | `gfc_uart_*` → `gfc_hw_*`, `gfc_ctrl_pump_toggle()` 추가 (버튼용) |
| `main/gts_gfc_fw.c` | `fill_sensor` 가 hw 계층을 읽음, 버튼 콜백 등록, HELLO fw `1.0.0` |
| `main/gfc_proto.c/h` | 변경 없음 |

### 핀맵 (회로도 `FAIMS Gas Flow Control_D`, FTLAB 서버 schematic id 11968)

| 신호 | 모듈핀 | GPIO | 비고 |
|---|---|---|---|
| +12V_FET1~4 | 8/9/10/11 | 32 / 33 / 25 / 26 | Pump1/2/3, FET4 예비 |
| AD_Sens1 / 2 | 4 / 5 | 36 / 39 | ADC1_CH0 / CH3, 분압 없음 |
| BTN1 / BTN2 | 6 / 7 | 34 / 35 | 10k 풀업, Low=눌림 → Pump1/Pump2 토글 |
| BZ_ON | 12 | 27 | 부팅 50 ms |
| RED / GREEN | 26 / 27 | 4 / 16 | Phase 1 의 32/33 에서 이동 |
| SDA1/SCK1, SDA2/SCK2 | 33/36, 31/30 | 21/22, 19/18 | I2C 자리, 미사용 |

### 빌드 검증

- ESP-IDF **v6.1**, target esp32 — `idf.py build` 통과, 경고 없음
- `gts_gfc_fw.bin` 0xC4500 byte (앱 파티션 1 MB 의 77 %)
- 실보드 플래시/동작 확인은 **미실시** (다음 단계)

### 다음 단계

1. 실보드 플래시 → 부팅 비프, LED 패턴, 버튼 토글, 서버 HELLO/SENSOR_DATA 수신 확인
2. 센서 모듈 출력 전압 실측 — 3.3 V 초과 시 분압 추가 후 `GFC_ADC_DIVIDER` 수정
3. 콘솔 P2 → 서버 → GFC 제어 경로 재검증 (`GFC_제어경로_테스트.md` 절차 재사용)
4. 필요 시 I2C SGP30 (Sensor1/2) 구현 → `co2_1/2` 필드 채움

---

## [완료] 2026-10-17 — 장치 ID 시리얼 콘솔 설정 (GFC · AOS Bridge 공용)

20대 양산 대비. 펌웨어는 1종으로 플래시하고 ID(DID 1~20)는 **NVS 저장 + USB 시리얼 콘솔**로 설정.

| 산출물 | 내용 |
|---|---|
| `ID_Set_Util/id_util.py` | PC 도구 — `list` / `check` / `set N` / `reboot` (pyserial) |
| `ID_Set_Util/esp32/dev_id.c/h` | 공용 모듈 원본 — NVS 로드/저장, UART0 콘솔 태스크 (`ID?` / `ID=n` / `REBOOT`, 응답 접두사 `#ID `) |
| `GTS_GTC_ESP32_FW/main/` | `dev_id.*` 복사, `GFC_DID` → `GFC_DID_DEFAULT`, 전 참조 `dev_id_get()`, hostname `gts-gfc-NN` |
| `gts_aos_bridge/main/` | 동일 적용 (`AOS_DID_DEFAULT`, hostname `gts-aos-NN`) |

- `ID=n` 은 NVS 저장 후 1초 뒤 자동 재부팅 (hostname 반영)
- 기본값(NVS 없음)은 **0 = 미할당**. DID 0 이면 UDP 태스크를 띄우지 않고 로그에 `DID NOT SET` 경고 — 시리얼 콘솔/로컬 버튼만 동작
- `idf.py erase-flash` 하면 ID 가 지워져 0 으로 돌아감 — 재플래시(`flash`)만으로는 유지
- 두 프로젝트 모두 ESP-IDF v6.1 빌드 통과
- 실보드 검증 미실시: USB 연결 상태에서 `python3 id_util.py check` → `set 7` 순으로 확인할 것

---

## [완료] 2026-10-17 — WiFi 시리얼 설정 + 서버 연결 LED (GFC · AOS Bridge 공용)

| 산출물 | 내용 |
|---|---|
| `ID_Set_Util/id_util.py` | `wifi`(AP 검색→번호 선택→비번→저장→접속 확인) / `wifi-status` / `wifi-clear` 추가 |
| `ID_Set_Util/esp32/dev_id.c/h` | 콘솔 `WIFI?` `WSCAN` `WSET=ssid\|pass` `WCLR`, NVS(`devid/ssid,pass`) 저장, `dev_id_wifi_get()` |
| `GTS_GTC_ESP32_FW` | `wifi_init_sta` 가 NVS 우선·`wifi_secrets.h` 폴백. GREEN LED: 서버 정상=0.8 s 점멸, 그 외 Off |
| `gts_aos_bridge` | 동일. 추가로 1초마다 UART `0x92 NET_STATUS` 를 STM32 로 송신 (ESP32 에 LED 없음) |
| `DOC/AOS_H753_V1_Single` (STM32) | `command.h` `CMD_NET_STATUS 0x92`, `UART_PC.c` 수신, `MyCTL.c` `Net_LED_Control()` — YELLOW(PB8) 0.5 s 점멸, 5초 무수신 시 Off |

- ESP-IDF 빌드 양쪽 통과. STM32 는 CubeIDE 에서 빌드 필요 (미실시)
- 실보드 검증 (2026-10-17): GFC — `id_util.py` ID/WiFi 설정, 서버 통신, GREEN 점멸 **확인 완료**. Main Controller — STM32 재빌드 후 YELLOW 점멸 **점검 예정**
- 서버 ACK(0x02) 수신 로그는 1초마다 찍혀 DEBUG 로 내림 (`handle_frame`)

---

## [미완] 2026-10-17 — `dev_id.c` 콘솔 파서 버그 수정 (GFC 재플래시 필요)

Main Controller V2 보드에서 `id_util.py set 1` 이 `ERR unknown` 으로 실패해 찾은 버그. `con_handle()` 이 `'='` 뒤 토큰을
NUL 로 끊지 않아 `ID=n`·`WSET=ssid|pass` 가 전부 unknown 처리됐다 (`ID?`·`REBOOT`·`WSCAN` 은 정상).
`if (arg) *arg++ = 0;` 로 수정 — `ID_Set_Util/esp32/dev_id.c` 원본과 `GTS_GTC_ESP32_FW/main/dev_id.c`, `gts_aos_bridge/main/dev_id.c` 모두 반영.

- AOS 브리지: 재플래시 후 `set 1` **OK 확인** (2026-10-17)
- **GFC: 재플래시 미실시** — 위 "실보드 검증" 의 ID/WiFi 설정 확인은 이 수정 전 펌웨어 기준이므로, 다음에 `idf.py flash` 후 `set N` 재확인할 것
- 상세: `DOC/AOS_ESP32_Bridge.md` 4-1절

