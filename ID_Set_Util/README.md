# ID_Set_Util — GTS ESP32 보드 장치 ID 설정 도구

GFC(`GTS_GTC_ESP32_FW`)와 Main Controller Bridge(`gts_aos_bridge`) 공용.
펌웨어 1종을 그대로 플래시하고, USB 시리얼로 ID(DID, 1~20)를 확인·설정한다.
ID 는 보드 NVS 에 저장되며 재플래시해도 유지된다 (`idf.py erase-flash` 는 지운다 → 0=미할당).

## 설치

```bash
pip3 install -r requirements.txt     # pyserial
```

## 사용

```bash
python3 id_util.py list              # 포트 목록
python3 id_util.py check             # 현재 ID / MAC / 모델 확인
python3 id_util.py set 7             # ID=7 설정 → 보드 자동 재부팅 → 재확인
python3 id_util.py set 7 -y -p /dev/tty.usbserial-0001
python3 id_util.py reboot
python3 id_util.py wifi              # AP 검색 → 번호 선택 → 비밀번호 → 저장 → 재부팅 → 접속 확인
python3 id_util.py wifi --ssid "my ap" --pass secret123   # 비대화식
python3 id_util.py wifi-status       # 접속 상태 / IP / RSSI / 설정 출처(NVS|DEFAULT)
python3 id_util.py wifi-clear        # 저장된 WiFi 삭제 → 컴파일 기본값(wifi_secrets.h)
```

WiFi 는 NVS 에 저장되며, 없으면 펌웨어의 `wifi_secrets.h` 값을 쓴다. 개방 AP 는 비밀번호 없이 저장.

`-p` 생략 시 usbserial/CP210x 포트를 자동으로 고른다. `idf.py monitor` 가 같은 포트를
잡고 있으면 먼저 닫을 것.

**Main Controller V2 보드(내장 ESP32)·V3 보드(내장 ESP32-S3)** 는 USB-UART 칩이 없다. 5핀 헤더 (V2 "9" / V3 "W_J1", 배열 동일: 1 RX0 · 2 TX0 · 3 EN · 4 IO0 · 5 GND)
에 3.3 V USB-TTL 어댑터를 연결해 같은 포트로 쓴다 (어댑터 TX→RX0, RX→TX0, RTS→EN, DTR→IO0). 
자세한 것은 `DOC/AOS_ESP32_Bridge.md` 4절.

## 시리얼 콘솔 규격 (`esp32/dev_id.h`)

UART0 (로그와 같은 포트), 115200 8N1, 줄 단위.

| PC → 보드 | 보드 → PC |
|---|---|
| `ID?` | `#ID DTYPE=2 DID=7 MAC=AA:BB:CC:DD:EE:FF MODEL=GTS-GFC FW=1.0.0` |
| `ID=7` | `#ID OK DID=7` 후 1초 뒤 재부팅 |
| `ID=99` | `#ID ERR range 1..20` |
| `REBOOT` | `#ID OK REBOOT` |
| `WIFI?` | `#ID WIFI STATE=CONNECTED IP=192.168.0.31 RSSI=-55 SRC=NVS SSID=my ap` |
| `WSCAN` | `#ID SCAN BEGIN` / `#ID AP 1 RSSI=-50 AUTH=3 SSID=my ap` … / `#ID SCAN END 7` |
| `WSET=my ap\|secret123` | `#ID OK WIFI SSID=my ap` 후 재부팅 |
| `WCLR` | `#ID OK WCLR` 후 재부팅 |

SSID 는 공백을 포함할 수 있으므로 항상 줄의 **마지막 필드**다.

응답은 항상 `#ID ` 로 시작하므로 `idf.py monitor` 에서 직접 타이핑해도 된다.

## 펌웨어 쪽 (esp32/dev_id.c, dev_id.h)

원본은 이 폴더의 `esp32/` 에 있고 각 프로젝트 `main/` 에 복사되어 있다.
수정할 때는 원본을 고친 뒤 양쪽에 다시 복사한다.

```c
dev_id_cfg_t idc = { .dtype = 2, .default_did = 1, .model = "GTS-GFC", .fw = "1.0.0" };
dev_id_init(&idc);                 /* nvs_flash_init() 뒤, Wi-Fi 초기화 전 */
...
did = dev_id_get();                /* 프레임 빌드 / 수신 필터 / HELLO 에 사용 */
dev_id_hostname(buf, sizeof buf, "gts-gfc");   /* "gts-gfc-07" */
```

- NVS 에 값이 없으면 `default_did` = **0 (미할당)**. DID 0 이면 펌웨어가 UDP 통신을 시작하지 않고
  부팅 로그에 `DID NOT SET` 경고를 낸다 → `id_util.py set N` 으로 설정하면 재부팅 후 정상 동작.
- WiFi: `dev_id_wifi_get(ssid, len, pass, len)` — NVS 에 있으면 true, 없으면 인자를 건드리지 않음
  (호출 전에 컴파일 기본값을 넣어 두고 호출). `wifi_init_sta()` 에서 사용.
- 적용 프로젝트: `GTS_GTC_ESP32_FW` (DTYPE 2), `gts_aos_bridge` (DTYPE 1)

## 서버 연결 LED (2026-10-17)

| 보드 | 서버 업로드 정상 | 그 외 |
|---|---|---|
| GFC (GPIO16 GREEN) | 0.8 s 점멸 | Off |
| Main Controller — ESP32 에 LED 없음 → STM32 YELLOW(PB8) | 0.5 s 점멸 | Off |

Main Controller 는 ESP32 가 1초마다 UART `0x92 NET_STATUS`(1 byte) 를 STM32 로 보내고,
STM32 가 5초간 못 받으면 스스로 끈다 (ESP32 무응답 표시). STM32 코드: `DOC/AOS_H753_V1_Single`
(`command.h`, `UART_PC.c`, `MyCTL.c/.h`).
