"""캘리브레이션 웹 API  —  /api/cal/*   (웹 5 번째 페이지 "캘리브레이션", 목업 5-1 ~ 5-6)

  공통     GET  /api/cal                 세션 스냅샷 + DMM 상태 + 한계값 (웹이 1 초마다 조회)
           POST /api/cal/estop           비상 정지 — 작업 취소 + HV/CV 0 V  (세션 없어도 안전)
  ① 초기화 POST /api/cal/session         시작 {device_id, target: CV_DAC|HV_DAC|HV_ADC, sn, mode}  (HV ADC = MCP3202 고정)
           DELETE /api/cal/session       종료 (0 V, 콘솔 제어 복귀)
           POST /api/cal/dmm/connect     {host?, port?} → *IDN?
           POST /api/cal/precheck        자동 점검 + {user_checks}
           POST /api/cal/backup          CAL_QUERY 0·1·4 → 서버 보관
           POST /api/cal/init            선형 2 점 초기화 (전체 보정만)
           POST /api/cal/restore         백업으로 되돌리기
  ② 수동   POST /api/cal/jog             {target, volt | delta | dac} → 출력 후 DMM·HV_Vs
           POST /api/cal/read            {target} 읽기만
           POST /api/cal/range-mark      {target, which: min|max}
           PUT  /api/cal/plan            범위·간격·평균·안정화 → 포인트 미리보기
  ③ 측정   POST /api/cal/sweep?mode=auto|step      시작 (step = 한 점씩)
           POST /api/cal/job/pause|resume|continue|abort
           POST /api/cal/job/measure|skip|next|redo|auto|step   한 점씩 모드 명령
           GET  /api/cal/points?kind=sweep|verify|jog&since=
  ④ 저장   POST /api/cal/build           새 테이블 + 검사 (일부 구간이면 병합)
           POST /api/cal/save            {types?, memo?} CAL_WRITE → 되읽기 비교
  ⑤ 검증   POST /api/cal/verify          {hv, cv, avg_n, settle_ms}
           POST /api/cal/judge           {verdict: pass|fail, memo}
  ⑥ 이력   GET  /api/cal/history?device_id&sn&verdict&saved_only · /history/{id} · /history/{id}/export.csv
           GET  /api/cal/devices              장비별 마지막 보정
           GET  /api/cal/compare?ids=a,b&type=HV_DAC|HV_VS|CV_DAC&base=nominal|<id>&unit=V|%
           GET  /api/cal/compare/export.csv
"""
from __future__ import annotations

import csv
import io

from fastapi import APIRouter, Depends, Query
from fastapi.responses import JSONResponse, Response
from pydantic import BaseModel, Field

from . import cal as C
from . import calrepo as R
from .auth import Principal, need
from .dmm import DmmError, dmm

router = APIRouter(prefix="/api/cal", tags=["5. 캘리브레이션"])
READ, CONTROL = need("read"), need("control")


def install(app):
    @app.exception_handler(C.CalError)
    async def _cal_err(_req, e: C.CalError):
        return JSONResponse({"error": e.code, "detail": e.msg}, status_code=e.http)

    @app.exception_handler(DmmError)
    async def _dmm_err(_req, e: DmmError):
        return JSONResponse({"error": "dmm", "detail": str(e)}, status_code=502)

    app.include_router(router)


def _owner(p: Principal):
    s = C.CAL.s
    if s and not s.ended and s.owner_id != p.owner_id and p.scope != "admin":
        raise C.CalError(f"다른 사용자({s.actor})의 캘리브레이션 세션", 403, "owner")


# ── 모델 ─────────────────────────────────────────────────────────────

class StartIn(BaseModel):
    device_id: int = Field(ge=1, le=20)
    target: str = Field("CV_DAC", pattern="^(CV_DAC|HV_DAC|HV_ADC|HV_VS)$")
    sn: str = ""
    mode: str = Field("full", pattern="^(full|partial)$")


class DmmIn(BaseModel):
    host: str | None = None
    port: int | None = None


class PrecheckIn(BaseModel):
    user_checks: dict[str, bool] | None = None


class JogIn(BaseModel):
    target: str = Field(pattern="^(hv|cv)$")
    volt: float | None = None
    delta: float | None = None
    dac: int | None = Field(None, ge=0, le=65535)
    avg_n: int = Field(3, ge=1, le=100)


class ReadIn(BaseModel):
    target: str | None = Field(None, pattern="^(hv|cv)$")
    avg_n: int = Field(3, ge=1, le=100)


class MarkIn(BaseModel):
    target: str = Field(pattern="^(hv|cv)$")
    which: str = Field(pattern="^(min|max)$")
    volt: float | None = None


class Sweep(BaseModel):
    enabled: bool | None = None
    include_zero: bool | None = None
    start: float | None = None
    end: float | None = None
    step: float | None = Field(None, gt=0)


class PlanIn(BaseModel):
    hv: Sweep | None = None
    cv: Sweep | None = None
    avg_n: int | None = Field(None, ge=1, le=100)
    settle_ms: int | None = Field(None, ge=0, le=10000)
    first_settle_ms: int | None = Field(None, ge=2000, le=60000)   # 첫 점 (작업 시작·DMM 이동·재개 뒤)
    sense_ms: int | None = Field(None, ge=50, le=5000)


class SaveIn(BaseModel):
    types: list[str] | None = None          # ["HV_DAC","HV_VS","CV_DAC"]
    memo: str | None = None


class JudgeIn(BaseModel):
    verdict: str = Field(pattern="^(pass|fail)$")
    memo: str = ""


def _plan_dict(b: PlanIn):
    d = b.model_dump(exclude_none=True)
    return d


# ── 공통 ─────────────────────────────────────────────────────────────

@router.get("")
async def cal_state(_p: Principal = Depends(READ)):
    return C.CAL.snapshot()


@router.post("/estop")
async def cal_estop(p: Principal = Depends(CONTROL)):
    s = await C.CAL.estop(f"비상 정지 ({p.actor})")
    return dict(result="ok", session=bool(s))


# ── ① 초기화 ─────────────────────────────────────────────────────────

@router.post("/session")
async def cal_start(b: StartIn, p: Principal = Depends(CONTROL)):
    s = await C.CAL.start(b.device_id, b.sn.strip(), C.T.ADC, b.mode, p.actor, p.owner_id, b.target)
    return s.to_dict()


@router.delete("/session")
async def cal_end(p: Principal = Depends(CONTROL)):
    _owner(p)
    s = await C.CAL.end()
    return dict(result="ok", id=s.id)


@router.post("/dmm/connect")
async def cal_dmm(b: DmmIn, _p: Principal = Depends(CONTROL)):
    idn = await dmm.connect(b.host, b.port)
    return dict(idn=idn, dmm=dmm.status())


@router.post("/precheck")
async def cal_precheck(b: PrecheckIn, p: Principal = Depends(CONTROL)):
    _owner(p)
    return await C.CAL.precheck(b.user_checks)


@router.post("/backup")
async def cal_backup(p: Principal = Depends(CONTROL)):
    _owner(p)
    return await C.CAL.backup()


class InitIn(BaseModel):
    """HV_ADC 선형 초기화 2 점 (다른 대상은 무시)"""
    adc_min: float | None = Field(None, ge=0, le=4095)
    adc_max: float | None = Field(None, ge=0, le=4095)
    v_min: float | None = Field(None, ge=-10, le=250)
    v_max: float | None = Field(None, ge=-10, le=250)


@router.put("/vs-init")
async def cal_vs_init(b: InitIn, p: Principal = Depends(CONTROL)):
    """HV_ADC 초기 2 점 저장 (세션 + 다음 장비 기본값).  F/W 에는 /init 때 쓴다"""
    _owner(p)
    return C.CAL.set_vs_init(b.model_dump(exclude_none=True))


@router.get("/vs-init")
async def cal_vs_init_get(_p: Principal = Depends(READ)):
    """저장된 HV_ADC 초기 2 점 (세션 없이도)"""
    return C.vs_init_default(C.T.ADC)


@router.post("/init")
async def cal_init(b: InitIn | None = None, p: Principal = Depends(CONTROL)):
    _owner(p)
    return await C.CAL.init_linear(b.model_dump(exclude_none=True) if b else None)


@router.post("/restore")
async def cal_restore(p: Principal = Depends(CONTROL)):
    _owner(p)
    return await C.CAL.restore()


# ── ② 수동 범위 ──────────────────────────────────────────────────────

@router.post("/jog")
async def cal_jog(b: JogIn, p: Principal = Depends(CONTROL)):
    _owner(p)
    return await C.CAL.jog(b.target, volt=b.volt, delta=b.delta, dac=b.dac, avg_n=b.avg_n)


@router.post("/read")
async def cal_read(b: ReadIn, p: Principal = Depends(CONTROL)):
    _owner(p)
    return await C.CAL.read(b.target, b.avg_n)


@router.post("/range-mark")
async def cal_mark(b: MarkIn, p: Principal = Depends(CONTROL)):
    _owner(p)
    return C.CAL.mark_range(b.target, b.which, b.volt)


@router.put("/plan")
async def cal_plan(b: PlanIn, p: Principal = Depends(CONTROL)):
    _owner(p)
    return C.CAL.set_plan(_plan_dict(b))


# ── ③ 자동 측정 / 작업 제어 ──────────────────────────────────────────

@router.post("/sweep")
async def cal_sweep(mode: str = Query("auto", pattern="^(auto|step)$"), p: Principal = Depends(CONTROL)):
    """mode=auto 자동 / step 한 점씩 (측정 · 건너뛰기 · 다음 · 다시 측정)"""
    _owner(p)
    await C.CAL.start_sweep(mode)
    return C.CAL.snapshot()


@router.post("/job/{action}")
async def cal_job(action: str, p: Principal = Depends(CONTROL)):
    _owner(p)
    if action == "pause":
        C.CAL.pause()
    elif action == "resume":
        C.CAL.resume()
    elif action == "continue":
        C.CAL.cont()
    elif action == "abort":
        await C.CAL.abort()
    elif action in ("measure", "skip", "next", "redo", "auto"):
        C.CAL.command(action)                         # 한 점씩 모드
    elif action == "step":
        C.CAL.set_mode("step")                        # 자동 진행 중 → 한 점씩으로
    else:
        raise C.CalError("action 은 pause | resume | continue | abort | measure | skip | next | redo | auto | step", 400)
    return C.CAL.snapshot()


@router.get("/points")
async def cal_points(kind: str = Query("sweep", pattern="^(sweep|verify|jog)$"), since: int = Query(0, ge=0),
                     _p: Principal = Depends(READ)):
    rows = C.CAL.jog_rows(since) if kind == "jog" else C.CAL.point_rows(kind, since)
    return dict(kind=kind, since=since, rows=rows)


# ── ④ 저장 ───────────────────────────────────────────────────────────

@router.post("/build")
async def cal_build(p: Principal = Depends(CONTROL)):
    _owner(p)
    return C.CAL.build()


@router.post("/save")
async def cal_save(b: SaveIn, p: Principal = Depends(CONTROL)):
    _owner(p)
    return await C.CAL.save(b.types, b.memo)


# ── ⑤ 검증 ───────────────────────────────────────────────────────────

@router.post("/verify")
async def cal_verify(b: PlanIn, mode: str = Query("auto", pattern="^(auto|step)$"),
                     p: Principal = Depends(CONTROL)):
    _owner(p)
    await C.CAL.start_verify(_plan_dict(b), mode)
    return C.CAL.snapshot()


@router.post("/judge")
async def cal_judge(b: JudgeIn, p: Principal = Depends(CONTROL)):
    _owner(p)
    return C.CAL.judge(b.verdict, b.memo)


# ── ⑥ 이력 · 장비 비교 (DB: cal_session · cal_table · cal_point) ───────

@router.get("/history")
async def cal_history(device_id: int | None = None, sn: str | None = None,
                      verdict: str | None = Query(None, pattern="^(pass|fail)$"), saved_only: bool = False,
                      limit: int = Query(100, ge=1, le=1000), _p: Principal = Depends(READ)):
    return dict(rows=await R.history(device_id, sn, verdict, saved_only, limit))


@router.get("/devices")
async def cal_devices(_p: Principal = Depends(READ)):
    """장비별 마지막 보정 — 5-6 장비 목록"""
    return dict(rows=await R.devices())


@router.get("/history/{sid}")
async def cal_history_get(sid: str, _p: Principal = Depends(READ)):
    try:
        return await R.get(sid)
    except R.NotFound:
        raise C.CalError("기록 없음", 404, "not_found")


@router.get("/history/{sid}/export.csv")
async def cal_history_csv(sid: str, _p: Principal = Depends(READ)):
    try:
        rec = await R.get(sid)
    except R.NotFound:
        raise C.CalError("기록 없음", 404, "not_found")
    buf = io.StringIO()
    w = csv.writer(buf)
    for row in R.csv_rows(rec):
        w.writerow(row)
    ses = rec["session"]
    name = f"cal_AOS{ses['device_id']:02d}_{ses.get('sn') or 'noSN'}_{sid}.csv"
    return Response("\ufeff" + buf.getvalue(), media_type="text/csv; charset=utf-8",
                    headers={"Content-Disposition": f'attachment; filename="{name}"'})


@router.get("/compare")
async def cal_compare(ids: str = Query(..., description="세션 id 쉼표 구분 (최대 12)"),
                      type: str = Query("HV_DAC", pattern="^(HV_DAC|HV_VS|CV_DAC)$"),
                      base: str = Query("nominal", description="nominal 또는 기준 세션 id"),
                      unit: str = Query("V", pattern="^(V|%)$"), _p: Principal = Depends(READ)):
    lst = [x for x in ids.split(",") if x][:12]
    if not lst:
        raise C.CalError("ids 가 비어 있음", 400)
    try:
        return await R.compare(lst, type, base, unit)
    except R.NotFound as e:
        raise C.CalError(f"기록 없음 — {e}", 404, "not_found")
    except ValueError as e:
        raise C.CalError(str(e), 400)


@router.get("/compare/export.csv")
async def cal_compare_csv(ids: str, type: str = Query("HV_DAC", pattern="^(HV_DAC|HV_VS|CV_DAC)$"),
                          base: str = "nominal", unit: str = Query("V", pattern="^(V|%)$"),
                          p: Principal = Depends(READ)):
    d = await cal_compare(ids, type, base, unit, p)
    buf = io.StringIO()
    w = csv.writer(buf)
    w.writerow(["session", "device_id", "sn", "stage", "nominal_v", "meas", f"dev_{unit}"])
    for sr in d["series"]:
        for pt in sr["points"]:
            w.writerow([sr["id"], sr["device_id"], sr["sn"], sr["stage"], pt["nom"], pt["meas"], pt["dev"]])
    w.writerow([])
    w.writerow(["session", "device_id", "sn", "slope", "offset", "max_dev", "start_v", "verify_max_err",
                "verdict"])
    for sm in d["summary"]:
        w.writerow([sm["id"], sm["device_id"], sm["sn"], sm["slope"], sm["offset"], sm["max_dev"],
                    sm["start_v"], sm["verify_max_err"], sm["verdict"]])
    return Response("\ufeff" + buf.getvalue(), media_type="text/csv; charset=utf-8",
                    headers={"Content-Disposition": f'attachment; filename="cal_compare_{type}.csv"'})
