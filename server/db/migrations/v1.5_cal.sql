-- =====================================================================
-- GTS DB v1.4 → v1.5  —  AOS HV/CV 캘리브레이션 (2026-09-27)
-- 근거: DOC/GTS_HV캘리브레이션_계획.md 3.7, DOC/GTS_CAL_API.md
--
--   cal_session : 보정 세션 1 회 (장비·SN·ADC·모드·계획·검사·검증 요약·판정)
--   cal_table   : 테이블 스냅샷 — backup(시작 때 F/W) / init(선형) / new(측정으로 만든 것)
--                 / saved(F/W 에 쓰고 되읽어 확인한 것)
--   cal_point   : 측정점 — sweep(자동 측정 원시) / verify(검증) / jog(수동 조작 기록)
--   세션 로그는 sys_event(kind='cal') 에 이미 남는다
--
-- 적용: 서버가 시작할 때 자동 (gts/db.py) — 또는 수동
--   psql -h localhost -U gts -d gts -v ON_ERROR_STOP=1 -f db/migrations/v1.5_cal.sql
-- 여러 번 실행해도 안전 (IF NOT EXISTS)
-- =====================================================================

CREATE TABLE IF NOT EXISTS cal_session (
    session_id     text        PRIMARY KEY,                -- '20260927-104455-ab12'
    dev_type       smallint    NOT NULL DEFAULT 1 CHECK (dev_type = 1),
    device_id      smallint    NOT NULL CHECK (device_id BETWEEN 1 AND 20),
    sn             text        NOT NULL DEFAULT '',        -- 장비 SN (비교·이력의 기준)
    adc            text        NOT NULL CHECK (adc IN ('ad7739', 'mcp3202')),
    mode           text        NOT NULL CHECK (mode IN ('full', 'partial')),
    actor          text,
    status         text        NOT NULL DEFAULT 'open' CHECK (status IN ('open', 'closed')),
    dmm_idn        text,
    dmm_cfg        jsonb,                                  -- {range_hv, range_cv, nplc}
    plan           jsonb,                                  -- 범위·간격·평균·안정화
    range_marks    jsonb,                                  -- 수동으로 정한 최소·최대
    checks         jsonb,                                  -- 사전 점검 결과
    user_checks    jsonb,
    initialized    boolean     NOT NULL DEFAULT false,     -- 선형 초기화 했는가
    build_info     jsonb,                                  -- 저장 전 검사·병합 정보
    saved_types    text[]      NOT NULL DEFAULT '{}',      -- F/W 에 저장한 테이블
    saved_at       timestamptz,
    verify_cfg     jsonb,
    verify_summary jsonb,                                  -- {hv:{max_err,...}, cv:{...}}
    verdict        text        CHECK (verdict IN ('pass', 'fail')),
    memo           text        NOT NULL DEFAULT '',
    created_at     timestamptz NOT NULL DEFAULT now(),
    ended_at       timestamptz,
    updated_at     timestamptz NOT NULL DEFAULT now(),
    FOREIGN KEY (dev_type, device_id) REFERENCES device (dev_type, device_id)
);
CREATE INDEX IF NOT EXISTS cal_session_dev ON cal_session (device_id, created_at DESC);
CREATE INDEX IF NOT EXISTS cal_session_sn  ON cal_session (sn, created_at DESC);

-- 테이블 스냅샷.  cal_type 0=HV_DAC(X 실측 V, Y DAC) 1=HV_VS(X ADC raw, Y 실측 V) 4=CV_DAC
CREATE TABLE IF NOT EXISTS cal_table (
    session_id  text        NOT NULL REFERENCES cal_session ON DELETE CASCADE,
    stage       text        NOT NULL CHECK (stage IN ('backup', 'init', 'new', 'saved')),
    cal_type    smallint    NOT NULL CHECK (cal_type IN (0, 1, 4)),
    no          smallint    NOT NULL CHECK (no BETWEEN 2 AND 255),
    x           float8[]    NOT NULL,
    y           float8[]    NOT NULL,
    at          timestamptz NOT NULL DEFAULT now(),
    PRIMARY KEY (session_id, stage, cal_type),
    CHECK (cardinality(x) = no AND cardinality(y) = no)
);

-- 측정점.  seq 는 세션·kind 안에서 순번 (재측정하면 같은 target 의 기존 점을 지우고 다시)
CREATE TABLE IF NOT EXISTS cal_point (
    session_id  text        NOT NULL REFERENCES cal_session ON DELETE CASCADE,
    kind        text        NOT NULL CHECK (kind IN ('sweep', 'verify', 'jog')),
    seq         integer     NOT NULL,
    target      text        NOT NULL CHECK (target IN ('hv', 'cv')),
    at          timestamptz NOT NULL DEFAULT now(),
    nominal     real,              -- sweep: 계획의 공칭 V
    setv        real,              -- 서버가 보낸 설정 V (verify 는 검증 설정값)
    dac         integer,           -- F/W 가 낸 DAC (서버가 같은 float32 식으로 계산)
    meas        float8,            -- DMM 실측 V (평균)
    sd          float8,            -- DMM 표준편차
    hv_vs       real,              -- F/W 표시 HV_Vs 평균
    raw         real,              -- HV_Vs 를 VS 테이블로 역산한 ADC raw
    err         float8,            -- verify: 실측 − 설정
    disp_err    float8,            -- verify: HV_Vs − 실측
    extra       jsonb,
    PRIMARY KEY (session_id, kind, seq)
);

UPDATE schema_meta SET value = '1.5' WHERE key = 'version';
INSERT INTO schema_meta VALUES ('v1.5_applied_at', now()::text)
    ON CONFLICT (key) DO UPDATE SET value = EXCLUDED.value;
