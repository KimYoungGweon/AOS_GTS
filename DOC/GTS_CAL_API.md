# GTS 캘리브레이션 — 서버 API · 브리지 규격

작성 2026-09-27 · 근거 `DOC/GTS_HV캘리브레이션_계획.md`, 목업 5-1 ~ 5-6
구현: `server/gts/cal.py` (엔진) · `cal_api.py` (REST) · `caltable.py` (테이블 계산) · `calrepo.py` (DB 기록·이력·비교) · `dmm.py` (34461A) · `udp_server.py` (브리지 명령)
DB: `server/db/migrations/v1.5_cal.sql` (스키마 v1.4 → v1.5, 서버 시작 시 자동 적용)

---

## 변경 2026-09-27 저녁 — 세션 대상 하나 · 한 점씩 측정

- **세션마다 보정 대상 하나**: `CV_DAC` · `HV_DAC` · `HV_ADC`(F/W 테이블 `HV_VS`). 시작 폼 기본값 CV_DAC (CV 부터 시험)
  - 백업: 대상 + 계산에 필요한 테이블 (CV → CV_DAC / HV_DAC·HV_ADC → HV_DAC·HV_VS)
  - 선형 초기화 · 복원 · 저장 · 검증: **대상만**. 다른 출력은 0 V 유지 (CV 세션은 HV 를 움직이지 않음)
  - DMM: CV 세션은 처음부터 10 V 레인지, HV 세션은 1000 V (배선 옮기기 안내 없음)
  - HV_ADC: 보정된 HV 경로로 공칭 전압을 내고 HV_Vs 를 모아 VS 테이블 (HV_DAC 를 먼저 보정해 두는 것이 좋음)
- **한 점씩 측정** (측정 · 검증 모두): `POST /sweep?mode=step`, `POST /verify?mode=step`
  - 포인트마다 출력을 낸 뒤 `wait_point` — [측정] `measure` · [건너뛰기] `skip` · [DMM 확인] (`POST /read`, 기록 안 함)
  - 측정 후 `wait_next` — [다음] `next` · [다시 측정] `redo` (그 점을 지우고 다시)
  - 언제든 [자동으로 계속] `auto` / 자동 진행 중 [한 점씩으로] `step` → `POST /job/{명령}`
  - 한 점씩 모드에서는 편차 과다·역전을 **중단 대신 경고**로 표시 (과전압은 항상 중단)
  - `session.job` 에 `mode`, `point`(지금 포인트: idx, nominal, setv, dac), `last`(방금 잰 점), `allowed`(가능한 명령)
- DB v1.6: `cal_session.target` (`db/migrations/v1.6_cal_target.sql`, 서버 시작 시 자동)
- 시험: `test_cal.py` 70 / 70 PASS — CV 전체 자동, CV 한 점씩(측정·다시·다음·건너뛰기·자동으로 계속), HV_DAC 전체, HV_ADC 전체, HV_DAC 일부 구간, 이력·비교

## 0. 구성

```
[브라우저] ─/api/cal/*─▶ [gts_server.py]
                            ├─ TCP 5025 SCPI ─▶ DMM 34461A 192.168.0.12   HV 1000 V · CV 10 V 레인지 고정
                            └─ UDP 5500 ─▶ gts_aos_bridge ─UART2 38400─▶ STM32
```

- DMM 이 하나이므로 **캘리브레이션 세션은 서버 전체에 하나**
- 세션 중인 AOS 는 `udp_server.CAL_BLOCK` — 콘솔·웹(장비 상세)의 파라미터 변경은 NAK / 409 `denied_cal`, 측정 run 시작도 거부
- **F/W 에 raw DAC 명령이 없어도 된다.** 서버가 F/W 테이블을 알고 있으므로
  - 원하는 DAC 가 나오도록 설정 V 를 역산해 PARAM_SET(0x40) 으로 보내고, F/W 가 낸 DAC 를 같은 float32 식(`Find_Cal_Result_for_DAC_*`)으로 계산해 기록
  - HV_ADC raw 는 HV_Vs 평균을 VS 테이블로 역산 (선형 초기화 후에는 `raw = HV_Vs × FS / 200`)
  - → 선형 초기화 후 전체 보정 / 초기화 없는 일부 구간 보정이 같은 코드

## 1. 설정 (`.env`)

| 키 | 기본 | 설명 |
|---|---|---|
| `GTS_DMM_HOST` / `GTS_DMM_PORT` | `192.168.0.12` / `5025` | 34461A |
| `GTS_DMM_RANGE_HV` / `_CV` | `1000` / `10` | **고정 (2026-09-27 결정)** |
| `GTS_DMM_NPLC` | `10` | |
| `GTS_CAL_NO_MAX` | `101` | F/W CAL_NO. **F/W 를 101 로 고치기 전에는 `40` 으로 둘 것** (40 초과 쓰기 = F/W 배열 넘침) |
| `GTS_CAL_RAMP_STEP_V` / `_DELAY` | `10` / `0.3` | HV 램프 |
| `GTS_CAL_DEV_LIMIT_HV` / `_CV` | `5` / `0.5` | \|실측−설정\| 초과 시 자동 중단 |
| `GTS_CAL_DISCHARGE_V` / `_TIMEOUT` | `1.0` / `20` | 0 V 복귀 후 방전 판정 |
| `GTS_CAL_DIR` | `server/data/cal` | DB 를 안 쓸 때(`GTS_DB_DSN` 없음)만 세션 기록 JSON |

## 2. REST API — `/api/cal`  (Bearer 토큰, 조회 read / 나머지 control)

| 화면 | 메서드 · 경로 | body | 설명 |
|---|---|---|---|
| 공통 | `GET /api/cal` | | `{session, dmm, limits}` — 웹이 1 초마다 조회 |
| 공통 | `POST /estop` | | 작업 취소 + HV/CV 0 V (세션 없어도 200) |
| 5-1 | `POST /session` | `{device_id, sn, adc: ad7739\|mcp3202, mode: full\|partial}` | 시작 — 오프라인·run 중·다른 세션 있으면 409 |
| 5-1 | `DELETE /session` | | 종료 — 0 V, CAL_MODE off, 콘솔 제어 복귀, 기록 저장 |
| 5-1 | `POST /dmm/connect` | `{host?, port?}` | `*IDN?` |
| 5-1 | `POST /precheck` | `{user_checks: {wiring, cv, load}}` | DMM 응답·0 V 입력, 브리지 HV_Vs, CAL_QUERY, run 없음, 출력 0 |
| 5-1 | `POST /backup` | | CAL_QUERY type 0·1·4 → 세션에 보관 |
| 5-1 | `POST /init` | | 선형 2 점 CAL_WRITE + 되읽기 (전체 보정만, 백업 필수) |
| 5-1 | `POST /restore` | | 백업 테이블로 되돌리기 |
| 5-2 | `POST /jog` | `{target: hv\|cv, volt \| delta \| dac, avg_n}` | 출력(램프) → `{setv, dac, meas, dev, hv_vs, raw}` |
| 5-2 | `POST /read` | `{target, avg_n}` | 읽기만 |
| 5-2 | `POST /range-mark` | `{target, which: min\|max, volt?}` | [이 값을 최소로/최대로] → 계획 시작·끝 |
| 5-2 | `PUT /plan` | `{hv:{enabled,include_zero,start,end,step}, cv:{…}, avg_n, settle_ms, sense_ms}` | 포인트 미리보기, 101 초과면 `error` |
| 5-3 | `POST /sweep` | | 자동 측정 시작 (계획 오류면 400) |
| 5-3 | `POST /job/pause\|resume\|continue\|abort` | | `continue` = DMM 배선 옮긴 뒤 |
| 5-3 | `GET /points?kind=sweep\|verify\|jog&since=` | | 측정점 (증분 조회) |
| 5-4 | `POST /build` | | 새 테이블 + 검사 (일부 구간이면 백업과 병합) |
| 5-4 | `POST /save` | `{types?: [HV_DAC,HV_VS,CV_DAC], memo?}` | CAL_WRITE → CAL_QUERY 비교. 검사 오류면 400, 불일치 502 |
| 5-5 | `POST /verify` | plan 과 같은 형식 | 보정된 경로로 검증 |
| 5-5 | `POST /judge` | `{verdict: pass\|fail, memo}` | |
| 5-6 | `GET /history?device_id=&sn=&verdict=&saved_only=` | | 세션 목록 (최근 순) |
| 5-6 | `GET /history/{id}` | | 세션 + 테이블 스냅샷(backup·init·new·saved) + 측정점(sweep·verify·jog) |
| 5-6 | `GET /history/{id}/export.csv` | | 측정 원시 + 검증 (엑셀용, UTF-8 BOM) |
| 5-6 | `GET /devices` | | 장비별 마지막 보정 (저장한 세션 우선) |
| 5-6 | `GET /compare?ids=a,b,c&type=HV_DAC\|HV_VS\|CV_DAC&base=nominal\|<id>&unit=V\|%` | | 편차 곡선 + 요약(기울기·오프셋·최대 편차·출력 시작 V·검증 최대 오차). 최대 12 세션. 같은 SN 의 여러 세션 = 드리프트 |
| 5-6 | `GET /compare/export.csv` | | 위 비교를 CSV 로 |

오류 응답: `{"error": code, "detail": 한글 메시지}` — `no_session` · `offline` · `bridge` · `verify` · `owner` · `dmm` · `denied_cal`

### 작업(job) 상태

`session.job = {kind: sweep|verify, state, phase, i, n, msg, wait, error}`
state: `running` · `paused` · `wait_user`(DMM 배선 옮기기) · `done` · `aborted` · `failed`

### 자동 측정 순서

```
HV: 계획의 각 공칭 V → 목표 DAC(공칭 식) → 설정 V 역산 → 램프 → 안정화 → DMM(1000 V) n회 → HV_Vs 평균 → raw 역산
    0 V 기준점은 측정 없이 (0 V, DAC 0) / (raw 0, 0 V)
    → 0 V · 방전 대기 → "DMM 을 CV 출력으로" (wait_user) → continue
CV: 같은 방식, DMM 10 V 레인지
자동 중단: DMM 무응답·과입력 / 브리지 무응답 / |실측−설정| > 한계 / 실측·raw 역전 / HV > 205 V → 0 V
```

## 3. 브리지 UDP 명령 (5500, 신규 0x46 ~ 0x4E)

프레임은 기존과 같다 (STX · DTYPE 1 · DID · CMD · SEQ · SIZE · DATA · CRC16). **응답(0x49 · 0x4B · 0x4E)은 요청 seq 를 반사**한다.

| CMD | 이름 | 방향 | payload | 브리지 동작 |
|---|---|---|---|---|
| 0x46 | CAL_MODE | S→A | `u8 on, pad[3]` | ACK. on 동안 섀도 재전송(0x2A)은 서버 PARAM_SET 에만 반응 |
| 0x47 | CAL_WRITE | S→A | STM32 `0xA0` payload 그대로 (`u8 type, u8 no, no×6`) | UART 0xA0 송신 후 ACK (응답 없음 — 서버가 0x48 로 되읽음) |
| 0x48 | CAL_QUERY | S→A | `u8 type, pad[3]` | UART 0xA1 → 응답을 0x49 로 |
| 0x49 | CAL_TABLE | A→S | STM32 `0xA1` 응답 payload 그대로 | |
| 0x4A | CAL_SENSE_Q | S→A | `u16 window_ms, u16 rsv` | 이후 window 동안 STM32 0x03 의 HV_Vs(f32, offset 9) 를 모아 |
| 0x4B | CAL_SENSE | A→S | `f32 avg, f32 min, f32 max, u16 n, u16 rsv, u32 age_ms` (20 B) | n=0 이면 서버가 "0x03 꺼짐" 오류 |
| 0x4C | CAL_DAC_RAW | S→A | `u8 ch(0 CV,1 HV), u8 rsv, u16 dac` | 선택 — F/W 신규 명령이 생기면 |
| 0x4D | CAL_ADC_RAW_Q | S→A | `u8 ch, u8 avg_n, u16 rsv` | 선택 |
| 0x4E | CAL_ADC_RAW | A→S | `u8 ch, u8 n, u16 rsv, f32 raw_avg` | 선택 |

브리지에서 함께 고칠 것: `AOS_MAX_FRAME 512`·`AOS_UART_DATA_MAX 256` → 1024 이상 (101 포인트 테이블 608 B), 0x03 자동 상태와 0xA1 응답 구분, 0x47 길이 검사, **CAL_MODE 는 60 초간 캘리브레이션 명령이 없으면 스스로 해제** (서버가 세션 중 죽었을 때 대비).

## 4. DB (스키마 v1.5)

| 테이블 | 한 행 | 주요 열 |
|---|---|---|
| `cal_session` | 보정 세션 1 회 | device_id, **sn**, adc, mode(full/partial), actor, status(open/closed), dmm_idn·dmm_cfg, plan, range_marks, checks, initialized, build_info, saved_types, verify_summary, **verdict**, memo, created/ended |
| `cal_table` | (세션, 단계, type) 테이블 1 개 | stage = backup · init · new · saved, cal_type 0·1·4, x[]·y[] (float8) |
| `cal_point` | 측정점 1 개 | kind = sweep · verify · jog, target hv/cv, nominal, setv, dac, meas, sd, hv_vs, raw, err, disp_err |

- 쓰기는 기존 DB writer 큐(`store.enqueue`) — 측정 루프를 막지 않는다. 순서 보장
- 세션을 시작하면 `device.serial` 에 SN 기록
- 서버 재시작 때 열린 채 남은 세션은 `closed` + "(서버 재시작으로 종료)"
- 로그는 기존 `sys_event` (kind = `cal`)
- 비교 곡선은 **F/W 에 저장한 테이블**(없으면 new, 일부 구간 보정에서 손대지 않은 type 은 backup)에서 계산 — DAC 형은 `실측 − DAC 의 공칭 V`, VS 형은 `표시 V − raw 의 공칭 V`
- 적용: 서버 시작 시 `db/migrations/` 의 새 파일을 자동 적용 (advisory lock). 수동: `psql -h localhost -U gts -d gts -f db/migrations/v1.5_cal.sql`

## 5. 시험 (시뮬레이터 — 장비 없이)

```bash
# A: 서버 (DB 없이)
GTS_BOOT_TOKEN=t GTS_DB_DISABLE=1 GTS_DMM_HOST=127.0.0.1 GTS_CAL_RAMP_DELAY=0.05 GTS_CAL_DIR=/tmp/gts_cal python3 gts_server.py
# B: AOS 브리지 + STM32 테이블 + DMM 흉내
AOS_SIM_DMM=5025 python3 aos_sim.py 127.0.0.1 1 6500
# C
python3 test_cal.py localhost t both
```

DB 까지 시험하려면 A 에 `GTS_DB_DSN=postgresql://gts:…@localhost:5432/gts` (그리고 `GTS_DB_DISABLE` 빼기).

2026-09-27 결과 (클라우드 작업 환경, PostgreSQL 16 에 v1.4 스키마 → 서버 시작 시 v1.5 자동 마이그레이션): **42 / 42 PASS** (DB 사용 · JSON 대체 모두)
- 이력·상세(테이블 스냅샷 3 단계, 측정점)·CSV·비교(HV_DAC/HV_VS/CV_DAC, 기준 세션 대비 = 0 확인)·장비 목록
- 일부 구간 병합 버그 수정: 같은 DAC 를 다시 잰 점이 잡음으로 구간 경계 밖에 떨어져 기존 점과 겹치던 문제 → X·Y 어느 쪽으로든 구간에 걸치면 기존 점을 버림

첫 시험 (DB 없이): 전체 18/19 · 일부 구간 14/14 PASS
- 전체 보정: 188 point (HV 87 + CV 101), 저장·되읽기 일치, 검증 HV 출력 오차 최대 −4.7 mV · 표시 −5.2 mV · CV −0.16 mV (시뮬레이터 모델 기준)
- 일부 구간(150~200 V, 초기화 없음): 병합 87 point, 경계 단차 0.003 V
- `AOS_SIM_CALNO=40`(지금 F/W) 이면 저장 단계에서 "되읽기 불일치" 로 막힘 — F/W CAL_NO 101 수정 전 확인용
- 비상 정지·일시 정지·조그 거부·콘솔/웹 차단·차단 해제 확인, `test_packets.py` 회귀 통과
- 첫 시험의 1 FAIL(사전 점검 "출력 0 V")은 옛 VS 테이블이 raw 12 를 1.8 V 로 표시한 것 — HV_Vs 대신 설정값으로 판정하도록 수정

## 6. 서버 반영 (iMac 터미널, 회사 LAN)

```bash
gts-sync                                   # 최신 받기
gts-ssh 'cd ~/gts_udp_server && pg_dump "$(grep ^GTS_DB_DSN= .env | cut -d= -f2-)" | gzip > ~/gts_db_before_v1.5_$(date +%Y%m%d_%H%M).sql.gz'   # (권장) DB 백업
gts-ssh 'cd ~/gts_udp_server && grep -q ^GTS_CAL_NO_MAX= .env || echo GTS_CAL_NO_MAX=40 >> .env'   # F/W CAL_NO 101 수정 전까지
gts-push                                   # server/*.py + gts/ db/(migrations 포함) deploy/ web/ 전송 → test_packets → 재시작
gts-log-n 40 | grep -E "마이그레이션|schema v"   # "v1.4 → v1.5" · "연결됨 (schema v1.5)"
gts-ssh 'cd ~/gts_udp_server && psql "$(grep ^GTS_DB_DSN= .env | cut -d= -f2-)" -c "\dt cal_*"'    # cal_point · cal_session · cal_table
curl -s -H "Authorization: Bearer <control 토큰>" http://192.168.0.6:8081/api/cal | head -c 300; echo   # {"session":null,"dmm":…,"limits":{…"no_max":40…}}
gts-ssh 'printf "*IDN?\n" | nc -w 2 192.168.0.12 5025'   # 서버 → DMM 연결 확인
```

- 마이그레이션은 표를 **추가만** 한다 (기존 표 변경 없음). 수동 적용: `psql … -f db/migrations/v1.5_cal.sql`
- `gts-rollback` 은 `udp_server.py` 만 되돌린다. 새 표는 옛 코드가 무시하므로 그대로 둬도 된다
- 브리지(0x46~)가 아직이므로 실제 AOS 로는 세션 시작 시 경고, 사전 점검 "브리지" 실패가 정상

## 7. 웹 페이지 (2026-09-27)

`server/web/js/pages/calibration.js` — 상단 탭 **캘리브레이션**, 주소 `#/cal/1` ~ `#/cal/6`

| 주소 | 화면 | 하는 일 |
|---|---|---|
| `#/cal/1` | 초기화 | 세션 없으면 시작 폼(장비·SN·ADC·전체/일부) + DMM 연결 + 최근 보정. 세션 있으면 연결 · 사전 점검(자동 6 + 사용자 3) · F/W 테이블 백업 · 선형 초기화 / 복원 |
| `#/cal/2` | 수동 범위 결정 | HV/CV 조그(±0.1/1/10 V, 전압·DAC 직접), DMM·HV_Vs·편차, [이 값을 최소로/최대로], 조그 기록 그래프, 범위·간격·평균 편집(자동 저장, 101 초과 표시) |
| `#/cal/3` | 자동 측정 | 진행률·남은 시간, 일시 정지/재개/중단, **DMM 배선 옮기기 확인 배너**, HV_DAC/HV_ADC/CV_DAC 그래프 + 편차, 측정 로그·CSV, 이벤트 |
| `#/cal/4` | 저장 | 새 테이블 3 종 카드(검사 결과), 이전(백업) vs 새 편차 그래프, 테이블 값, 저장 전 검사, 저장할 type 선택 + 메모 → F/W 저장·되읽기 |
| `#/cal/5` | 검증 | HV/CV 범위·간격, 진행, 오차 그래프(출력·표시), 포인트별 표, 요약, 합격/불합격 + 메모, **일부 구간 재보정**(세션을 닫고 같은 장비로 일부 구간 세션을 이어서 시작) |
| `#/cal/6` | 장비 비교 | 이력(장비·SN·저장한 것만), 최대 12 개 선택, HV_DAC/HV_ADC/CV_DAC · 기준(공칭/기준 장비) · V/%, 편차 곡선, 요약 표, CSV. "같은 SN 전부" = 드리프트 |

- 머리줄: 세션 정보·세션 종료, 단계 탭(완료 ✓), DMM 상태, 현재 HV·CV 출력, **비상 정지** (모든 화면)
- 1 초 폴링(`GET /api/cal`, 작업 중 0.7 초) + 측정점 증분 조회
- `charts.js` 에 `xyChart()` 추가 (XY 선 그래프 · 스파크라인)
- read 토큰은 보기만 (버튼 비활성)
- 시험: 시뮬레이터 + headless Chromium 으로 5-1 → 5-6 전체 흐름 (시작 → 점검 → 백업·초기화 → 조그·최소 지정 → 자동 측정·배선 확인 → 저장 → 검증·판정 → 비교) 스크린샷 확인, 콘솔 오류 없음. 1366 폭에서 1 단 배치

## 8. 다음

1. ~~DB~~ ✔ 2026-09-27
2. 웹 `pages/calibration.js` (목업 5-1 ~ 5-6)
3. 브리지 0x46 ~ 0x4B · 버퍼 확대
4. ~~F/W: CAL_NO 101 · EEPROM 주소 재배치 · 부팅 시 EEPROM 우선 · CAL_WRITE 길이 검사 · break 누락 · HV 램프 버그~~ ✔ 2026-09-27 (STM32 플래시 후 서버 `.env` `GTS_CAL_NO_MAX=101`)

## 9. 변경 (2026-09-27 저녁)

- **초기 안정화 `first_settle_ms`** — plan · verify 공통. 작업 시작 · DMM 옮긴 뒤 · 일시 정지 재개 뒤 **첫 점에만** 적용, 나머지 점은 `settle_ms`. 최소 2000 ms (API 422), 기본 CV 2000 / HV 3000. 웹 자동 측정·검증 화면에 "초기 안정화 (ms) · 첫 점" 입력
- **조그 · 읽기 전 F/W 테이블 자동 읽기** — 백업 전이어도 대상 테이블을 0x48 로 읽어 온다. 실패 시 "F/W CV_DAC 테이블 읽기 실패 — <원인>"
- 캘리브레이션 중 콘솔: 해당 AOS 의 SET_PARAM / LF_MODE / LF_SHAPE 는 서버가 `ERR_BUSY` 로 거부 (콘솔 F/W 변경 불필요). 세션 종료 시 해제

## 10. 변경 (2026-11-12)

- **HV 자동 중단 편차 5 → 20 V** — `GTS_CAL_DEV_LIMIT_HV` 기본 20 (|DMM − 설정|). 저장 전 검사의 "공칭 대비 편차" 도 HV 20 V. CV 는 0.5 V 그대로
- **HV DAC 공칭 풀스케일 65535 → 60000** — `caltable.HV_DAC_FS`. 선형 초기화 HV_DAC = (0 V, 0) · (200 V, 60000), 공칭 식 DAC = 300 × V, 측정 계획의 목표 DAC 도 같은 식

## 11. 변경 (2026-11-14)

**DMM 현재 값 읽기** (`gts/dmm.py`) — "2~3 회 전 값이 나온다" 대응
- 매 측정 전 소켓에 남은 응답 줄을 비우고(`stale_drops` 로 집계) `ABOR` · `*CLS` 뒤 `READ?`
- **안정 대기**: NPLC 1 로 0.3 s 간격 1 회 측정을 반복, 연속 두 값 차가 HV 0.05 V · CV 0.5 mV 안이면 그때 평균 측정. 8 s 안에 못 맞추면 그대로 평균 (`settled=false`). 조그·측정·검증·사전 점검 모두 적용
- 설정: `GTS_DMM_STABLE`(1) · `_TOL_HV`(0.05) · `_TOL_CV`(0.0005) · `_GAP_S`(0.3) · `_MAX_S`(8) · `_NPLC`(1)
- 시뮬레이터 `AOS_SIM_DMM_TAU=1.5` (출력 1차 지연): 끄면 150 V 설정에 115 V, 켜면 151.2 V (테이블 오차만 남음)

**HV_DAC ↔ HV_ADC(HV_VS) 완전 분리**
- HV_DAC 세션: HV_VS 테이블을 백업·초기화·저장하지 않고, HV_Vs(0x4A)도 읽지 않는다 (사전 점검·조그·측정·검증). 방전 대기는 DMM(HV 연결 시) 또는 고정 5 s (`GTS_CAL_DISCHARGE_WAIT`)
- HV_ADC 세션: 독립 보정. 출력은 지금 F/W HV_DAC 테이블로 내고 그 테이블은 읽기만
- **HV_ADC 선형 초기화 2 점 수정 가능** — `POST /api/cal/init {adc_min, adc_max, v_min, v_max}` (예상 ADC 최소·최대와 그때 전압, 기본 0 → 0 V · FS → 200 V). 세션에 `vs_init` 로 남는다. 웹 ① 초기화 화면에 입력칸
- **저장 → 다음 장비 기본값**: 입력칸을 벗어나면 `PUT /api/cal/vs-init` 로 저장, 선형 초기화 때도 저장. 서버 `data/cal/vs_init.json` 에 ADC 종류(ad7739 · mcp3202)별로 남고, 새 세션은 이 값으로 시작. `GET /api/cal/vs-init?adc=` 로 조회. 그래프의 HV_ADC 공칭선도 이 2 점 직선

## 12. 변경 (2026-11-14 오후) — HV ADC = MCP3202 고정

- AD7739 완전 삭제 (다시 쓰지 않음). 웹 시작 화면·세션 머리줄의 HV ADC 선택/표시 제거. 세션은 항상 `adc="mcp3202"` (12 bit, 0 ~ 4095), 시작 요청에 `adc` 를 보내도 무시. `/init`·`/vs-init` 의 ADC 값은 0 ~ 4095 (넘으면 422)
- HV_ADC 초기 2 점 기본값 **(ADC 200 → 30 V) · (ADC 2000 → 170 V)** (`caltable.VS_INIT_DEFAULT`). 화면에서 바꾸면 `data/cal/vs_init.json` 의 `mcp3202` 값이 우선
- 시뮬레이터 HV_Vs 도 12 bit 모델로
- **검증만 하기**: 세션 시작 뒤 사전 점검 · 백업 · 초기화 · 범위 결정 없이 `POST /verify` 가능 — 지금 F/W 테이블을 그 자리에서 읽어 검증 (정기 점검용)
- 웹 ③ 측정 로그: 이번 측정 전부 표시 (최신이 위), 표 안에서 스크롤 · 머리줄 고정 (최대 높이 420 px)
