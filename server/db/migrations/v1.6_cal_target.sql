-- =====================================================================
-- GTS DB v1.5 → v1.6  —  캘리브레이션 세션 대상 (2026-09-27)
--   한 세션에 대상 하나: CV_DAC · HV_DAC · HV_VS(웹 표기 HV_ADC).  v1.5 세션은 NULL (여러 대상)
-- 서버 시작 시 자동 적용.  수동: psql -h localhost -U gts -d gts -f db/migrations/v1.6_cal_target.sql
-- =====================================================================
ALTER TABLE cal_session ADD COLUMN IF NOT EXISTS target text
    CHECK (target IS NULL OR target IN ('CV_DAC', 'HV_DAC', 'HV_VS'));
CREATE INDEX IF NOT EXISTS cal_session_target ON cal_session (target, created_at DESC);

UPDATE schema_meta SET value = '1.6' WHERE key = 'version';
INSERT INTO schema_meta VALUES ('v1.6_applied_at', now()::text)
    ON CONFLICT (key) DO UPDATE SET value = EXCLUDED.value;
