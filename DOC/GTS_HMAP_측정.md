# GTS heatmap 자동 측정 — 장비 연동 (2026-09-27)

웹 **장비 상세 → 자동 측정 모드**에서 run 을 시작하면 서버가 브리지를 거쳐 STM32 측정 엔진을 돌린다.
지금은 **Sample(fast, 최대 8세트)** 만 장비로 보낸다. Full · 1hour 는 DB 기록만 (다음 단계).

## 구성

```
웹 ─POST /api/runs─▶ 서버 gts/hmaprun.py ─UDP 0x50~0x5B─▶ 브리지 aos_hmap.c ─UART 0x85~0x8F─▶ STM32 Hmap_Run.c
```

| 층 | 파일 | 하는 일 |
|---|---|---|
| STM32 | `Hmap_Run.c` · `Hmap.c` (2026-09-27 보완 — 시작 회신 즉시, 측정 중 중단 즉시, 중단된 반쪽 장 미전송, 0x85 수신 확인·재송신. `AOS_H753_V1_Single_프로그램_수정_사항_정리.md` 11장) | 샘플 세트 0x8F · 시작 0x8B · 제어 0x8C · 조회 0x8D → 상태 0x8E. 1장(≈17 s) 찍고 0x86, 끝나면 0x85 |
| 브리지 fw 0.3.0 | `aos_hmap.c/.h`, `aos_uart` 훅 | 서버 명령 중계, 0x86/0x85 를 큐(32칸)에 담아 **서버 ACK 까지 1.5 s 마다 재전송**, 0x86 을 받으면 STM32 에 0x8D 로 수신 확인. 측정 중에는 1초 0x02 조회·0x04 재요청을 멈춤 (가짜 수신 확인 방지). 완료(0x5B)는 앞선 heatmap 이 모두 ACK 된 뒤에만 |
| 서버 | `gts/hmaprun.py`, `udp_server.py`, `gts/api.py` | 시작: 상태 조회 → F/W 격자(LFV·CV) 확인 → 샘플 세트 → 시작 (각각 0x57 로 확인, 실패하면 run 중단 처리). 0x59 → `ingest_heatmap()` 후 0x5A ACK. 0x5B → run 자동 완료/중단. 일시정지·재개·종료·중단을 장비로 전달. 측정 중 콘솔·웹 파라미터 변경 거부 (`HMAP_BLOCK`) |
| 웹 | `pages/detail.js` | 경고문 제거, 장비 상태 막대(측정 중 n/N · 경과), 남은 측정 "장비 측정 중단" 버튼, 측정 정보에 장비 상태 |

## 자동 측정 중 전류 그래프 (2026-09-27 추가)

- 측정 중에는 **1초 전류(STATUS 0x45)를 싣지 않는다** — 브리지가 전류 필드 0 · err bit13 · flags bit4(HMAP_RUN). 서버는 이 상태를 `cur.code="hmap"` 로 보고 경고 이벤트를 만들지 않는다
- heatmap 한 장이 적재되면 raw 176점(CV 바깥 · LFV 안쪽 측정 순서)을 **1점 = 100 ms** 로 펼쳐 받은 시각에 끝나도록 `live.hmap_ring` 에 붙인다 (V 변환은 1초 전류와 같은 `GTS_AOS_ADC_TO_V`). 앞 장과 겹치면 새 장이 이긴다
- `GET /api/aos/{id}/hmap-current?sec=600`, WebSocket tick 의 `hcur` 로 새 점만 전달 → 자동 측정 화면 AOS Current 가 heatmap 전류로 바뀐다 (측정 중이거나 heatmap 이 1초 전류보다 최근일 때)

## UDP 명령 (브리지 5500)

| CMD | 이름 | 방향 | payload | STM32 |
|---|---|---|---|---|
| 0x50 | HMAP_CFG_Q | S→A | 0 | 0x87 → 0x51 |
| 0x51 | HMAP_CFG | A→S | 240 `__hmap_cfg` | 0x88 |
| 0x52 | HMAP_CFG_SET | S→A | 240 | 0x89 → 0x51 |
| 0x53 | HMAP_CFG_SAVE | S→A | 0 | 0x8A → 0x51 |
| 0x54 | HMAP_SAMPLE | S→A | u8 n, u8 rsv, n×{hv,frq,duty,lff} f32 | 0x8F → 0x57 |
| 0x55 | HMAP_START | S→A | u8 mode(0 full,1 hour1,2 sample), pad3 | 0x8B → 0x57 |
| 0x56 | HMAP_CTRL | S→A | u8 action(0 abort,1 pause,2 resume), pad3 | 0x8C → 0x57 |
| 0x57 | HMAP_STATUS | A→S | 20 (0x8E 그대로) | |
| 0x58 | HMAP_QUERY | S→A | 0 | 0x8D → 0x57 |
| 0x59 | HMAP_DATA | A→S | u16 hseq, u16 rsv, 0x86 (u8 sy,sx, u16 ncv,nlfv, u8 hy,hx, u16×n) | |
| 0x5A | HMAP_ACK | S→A | u16 hseq, u16 rsv | |
| 0x5B | HMAP_DONE | A→S | u16 hseq, u16 rsv, 0x85 (u8 status, rsv, u16 lines, u32 ms) | |

S→A 명령은 브리지가 UART 로 넘긴 뒤 ACK(0x02). STM32 는 **지금 찍는 1장을 끝낸 뒤** 제어를 반영한다.
STATUS 플래그 bit4 `AOS_FLAG_HMAP_RUN` = 측정 중.

## API

- `POST /api/runs` (mode=fast) → `device_command: "started"`. 장비 시작 실패 시 run 은 aborted, 409/504 + 이유
- `POST /api/runs/{id}/pause|resume|finish|abort` → 장비에도 전달 (finish = 장비 중단 + DB 저장)
- `GET /api/aos/{id}/hmap` 장비 상태 즉시 조회 · `POST /api/aos/{id}/hmap/abort` 남은 장비 측정 중단

## 시험

`AOS_SIM_HMAP_S=0.5 AOS_SIM_HMAP_DROP=0.3 python3 aos_sim.py 127.0.0.1 1 6500` + DB 켠 서버 → `python3 test_hmap.py` 15/15 (0x59 첫 송신 30 % 유실에서도 8/8 적재). 브리지 ESP-IDF v6.1 빌드 통과.

## 남은 일

1. **Full · 1hour 장비 연동** — 서버 격자는 섹션 X=HV·Y=Frq (`runs.ingest_heatmap`: hv=hv_list[sx]), F/W 는 X=Frq·Y=HV (`load_params_for_index`: frq=frq_list[sx]). 한쪽으로 맞춘 뒤 `hmaprun.ENABLED_MODES` 에 추가
2. STM32 수신은 한 칸짜리(HOST_Received) — 명령이 겹치면 하나를 잃는다. 서버는 응답(0x57)으로 확인·재시도
3. **heatmap DB 값 스케일** — `GTS_CALIB_V1_SCALE` 기본 3.3/65535 (16 bit 가정) 이지만 F/W raw 는 MCP3202 12 bit. 전류 그래프(3.3/4095)와 Viewer 값이 16배 다르다 → 확정 필요
4. 16×11 격자 기준 UART/UDP 한도 1024 B (최대 약 500점). 51×21 을 쓰려면 버퍼 확대
