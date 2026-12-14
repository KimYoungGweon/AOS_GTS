"""캘리브레이션 기록 — DB (schema v1.5: cal_session · cal_table · cal_point)

쓰기: store.enqueue() — 수신/제어 경로를 막지 않는 기존 writer 큐 (순서 보장)
       DB 가 꺼져 있으면(GTS_DB_DSN 없음) JSON 파일(config.CAL_DIR)로 대신 남긴다
읽기: 이력 · 상세 · 장비 비교 (웹 5-6)
"""
from __future__ import annotations

import json
import math
import os
from datetime import datetime, timezone
from pathlib import Path

from . import caltable as T
from . import config
from .db import store

STAGES = ("backup", "init", "new", "saved")
NAME2TYPE = {v: k for k, v in T.TYPE_NAME.items()}


def _ts(t):
    return datetime.fromtimestamp(t, tz=timezone.utc) if t else None


def _j(v):
    return json.dumps(v, ensure_ascii=False, default=str) if v is not None else None


def _db():
    return config.DB_ENABLED


def _dir():
    p = Path(config.CAL_DIR)
    p.mkdir(parents=True, exist_ok=True)
    return p


# ── 쓰기 ─────────────────────────────────────────────────────────────

def session(s):
    """세션 행 전체 upsert (상태가 바뀔 때마다)"""
    if not _db():
        return _json_dump(s)
    store.enqueue("""INSERT INTO device (dev_type, device_id, name) VALUES (1,$1,$2)
                     ON CONFLICT DO NOTHING""", s.did, f"AOS-{s.did:02d}")
    if s.sn:
        store.enqueue("UPDATE device SET serial=$2 WHERE dev_type=1 AND device_id=$1 "
                      "AND serial IS DISTINCT FROM $2", s.did, s.sn)
    from .dmm import dmm
    store.enqueue("""
        INSERT INTO cal_session (session_id, device_id, sn, adc, mode, actor, status, dmm_idn, dmm_cfg,
            plan, range_marks, checks, user_checks, initialized, build_info, saved_types, saved_at,
            verify_cfg, verify_summary, verdict, memo, created_at, ended_at, target, updated_at)
        VALUES ($1,$2,$3,$4,$5,$6,$7,$8,$9::jsonb,$10::jsonb,$11::jsonb,$12::jsonb,$13::jsonb,$14,
                $15::jsonb,$16,$17,$18::jsonb,$19::jsonb,$20,$21,$22,$23,$24,now())
        ON CONFLICT (session_id) DO UPDATE SET
            sn=EXCLUDED.sn, status=EXCLUDED.status, dmm_idn=COALESCE(EXCLUDED.dmm_idn, cal_session.dmm_idn),
            dmm_cfg=EXCLUDED.dmm_cfg, plan=EXCLUDED.plan, range_marks=EXCLUDED.range_marks,
            checks=EXCLUDED.checks, user_checks=EXCLUDED.user_checks, initialized=EXCLUDED.initialized,
            build_info=EXCLUDED.build_info, saved_types=EXCLUDED.saved_types, saved_at=EXCLUDED.saved_at,
            verify_cfg=EXCLUDED.verify_cfg, verify_summary=EXCLUDED.verify_summary,
            verdict=EXCLUDED.verdict, memo=EXCLUDED.memo, ended_at=EXCLUDED.ended_at, updated_at=now()""",
        s.id, s.did, s.sn, s.adc, s.mode, s.actor, "closed" if s.ended else "open", dmm.idn,
        _j(dict(range_hv=config.DMM_RANGE_HV, range_cv=config.DMM_RANGE_CV, nplc=config.DMM_NPLC)),
        _j(s.plan), _j(s.range_marks), _j(s.checks), _j(s.user_checks), s.initialized,
        _j(s.build_info), list(s.saved), _ts(max(s.saved.values())) if s.saved else None,
        _j(s.verify_cfg), _j(s.verify_summary), s.verdict, s.memo or "", _ts(s.created), _ts(s.ended),
        getattr(s, "target", None))


def close_stale():
    """서버 시작 시 — 이전 프로세스에서 열린 채 끝난 세션을 닫는다 (메모리 세션은 재시작하면 사라짐)"""
    if _db():
        store.enqueue("""UPDATE cal_session SET status='closed', ended_at=COALESCE(ended_at, updated_at),
                                memo = CASE WHEN memo = '' THEN '(서버 재시작으로 종료)' ELSE memo END
                          WHERE status='open'""")


def table(s, stage, t, xs, ys):
    if not _db():
        return
    store.enqueue("""INSERT INTO cal_table (session_id, stage, cal_type, no, x, y) VALUES ($1,$2,$3,$4,$5,$6)
                     ON CONFLICT (session_id, stage, cal_type) DO UPDATE SET
                       no=EXCLUDED.no, x=EXCLUDED.x, y=EXCLUDED.y, at=now()""",
                  s.id, stage, t, len(xs), [float(x) for x in xs], [float(y) for y in ys])


def tables(s, stage, d):
    for t, (xs, ys) in d.items():
        table(s, stage, t, xs, ys)


def point(s, kind, seq, p):
    if not _db():
        return
    known = ("target", "t", "nominal", "setv", "set", "dac", "meas", "sd", "hv_vs", "raw", "err",
             "disp_err")
    extra = {k: v for k, v in p.items() if k not in known}
    store.enqueue("""INSERT INTO cal_point (session_id, kind, seq, target, at, nominal, setv, dac, meas,
                         sd, hv_vs, raw, err, disp_err, extra)
                     VALUES ($1,$2,$3,$4,$5,$6,$7,$8,$9,$10,$11,$12,$13,$14,$15::jsonb)
                     ON CONFLICT (session_id, kind, seq) DO NOTHING""",
                  s.id, kind, seq, p["target"], _ts(p.get("t")), p.get("nominal"),
                  p.get("setv", p.get("set")), p.get("dac"), p.get("meas"), p.get("sd"),
                  p.get("hv_vs"), p.get("raw"), p.get("err"), p.get("disp_err"), _j(extra or None))


def delete_point(s, kind, seq):
    if _db():
        store.enqueue("DELETE FROM cal_point WHERE session_id=$1 AND kind=$2 AND seq=$3", s.id, kind, seq)


def clear_points(s, kind, targets):
    if not _db():
        return
    store.enqueue("DELETE FROM cal_point WHERE session_id=$1 AND kind=$2 AND target = ANY($3::text[])",
                  s.id, kind, list(targets))


def _json_dump(s):
    try:
        d = s.to_dict()
        d["points"] = s.points
        d["verify_points"] = s.verify_points
        d["jog_log"] = s.jog_log[-50:]
        d["tables"] = {st: {T.TYPE_NAME[t]: dict(x=list(v[0]), y=list(v[1])) for t, v in s.snap[st].items()}
                       for st in STAGES if s.snap.get(st)}
        tmp = _dir() / f".{s.id}.json"
        tmp.write_text(json.dumps(d, ensure_ascii=False, default=str))
        os.replace(tmp, _dir() / f"{s.id}.json")
    except Exception as e:                           # noqa: BLE001
        print(f"[CAL] 기록 저장 실패: {e!r}", flush=True)


# ── 읽기 ─────────────────────────────────────────────────────────────

class NotFound(Exception):
    pass


def _row(r):
    d = dict(r)
    for k, v in list(d.items()):
        if isinstance(v, datetime):
            d[k] = v.timestamp()
        elif k in ("plan", "range_marks", "checks", "user_checks", "build_info", "verify_cfg",
                   "verify_summary", "dmm_cfg") and isinstance(v, str):
            d[k] = json.loads(v)
    return d


LIST_COLS = """session_id AS id, device_id, target, sn, adc, mode, actor, status, initialized, saved_types,
               saved_at, verify_summary, verdict, memo, created_at AS created, ended_at AS ended"""


async def history(device_id=None, sn=None, verdict=None, saved_only=False, limit=100):
    if not store.ok:
        return _json_history(device_id, sn, verdict, saved_only, limit)
    where, args = [], []
    for col, v in (("device_id", device_id), ("sn", sn), ("verdict", verdict)):
        if v is not None:
            args.append(v)
            where.append(f"{col} = ${len(args)}")
    if saved_only:
        where.append("cardinality(saved_types) > 0")
    args.append(limit)
    sql = (f"SELECT {LIST_COLS}, (SELECT count(*) FROM cal_point p WHERE p.session_id=c.session_id "
           f"AND p.kind='sweep') AS points FROM cal_session c "
           f"{'WHERE ' + ' AND '.join(where) if where else ''} ORDER BY created_at DESC LIMIT ${len(args)}")
    async with store.pool.acquire() as c:
        return [_row(r) for r in await c.fetch(sql, *args)]


async def devices():
    """장비별 마지막 보정 (5-6 장비 목록)"""
    if not store.ok:
        seen = {}
        for r in _json_history(None, None, None, False, 1000):
            seen.setdefault(r["device_id"], r)
        return sorted(seen.values(), key=lambda r: r["device_id"])
    async with store.pool.acquire() as c:
        rows = await c.fetch(f"""
            SELECT DISTINCT ON (device_id) {LIST_COLS}, (SELECT count(*) FROM cal_session x
                   WHERE x.device_id = c.device_id) AS sessions
              FROM cal_session c ORDER BY device_id, (cardinality(saved_types) > 0) DESC, created_at DESC""")
    return [_row(r) for r in rows]


async def get(sid, with_points=True):
    """@return dict(session, tables{stage:{TYPE:{x,y}}}, points, verify_points, jog)"""
    if "/" in sid or ".." in sid:
        raise NotFound(sid)
    if not store.ok:
        return _json_get(sid)
    async with store.pool.acquire() as c:
        r = await c.fetchrow("SELECT * FROM cal_session WHERE session_id=$1", sid)
        if r is None:
            raise NotFound(sid)
        tb = await c.fetch("SELECT stage, cal_type, x, y FROM cal_table WHERE session_id=$1", sid)
        pts = await c.fetch("SELECT * FROM cal_point WHERE session_id=$1 ORDER BY kind, seq", sid) \
            if with_points else []
    ses = _row(r)
    ses["id"] = ses.pop("session_id")
    ses["created"], ses["ended"] = ses.get("created_at"), ses.get("ended_at")
    ses["saved"] = {t: ses.get("saved_at") for t in ses.get("saved_types") or []}
    tables_ = {}
    for t in tb:
        tables_.setdefault(t["stage"], {})[T.TYPE_NAME[t["cal_type"]]] = dict(x=list(t["x"]), y=list(t["y"]))
    out = dict(session=ses, tables=tables_, points=[], verify_points=[], jog=[])
    key = dict(sweep="points", verify="verify_points", jog="jog")
    for p in pts:
        d = _row(p)
        if d.get("extra"):
            d.update(json.loads(d["extra"]) if isinstance(d["extra"], str) else d["extra"])
        d.pop("extra", None)
        d.pop("session_id", None)
        out[key[d.pop("kind")]].append(d)
    return out


def _json_history(device_id, sn, verdict, saved_only, limit):
    rows = []
    for f in sorted(_dir().glob("*.json"), reverse=True):
        try:
            d = json.loads(f.read_text())
        except Exception:                            # noqa: BLE001
            continue
        if (device_id and d.get("device_id") != device_id) or (sn and d.get("sn") != sn) \
                or (verdict and d.get("verdict") != verdict) or (saved_only and not d.get("saved")):
            continue
        rows.append(dict(id=d["id"], device_id=d["device_id"], target=d.get("target"), sn=d.get("sn"), adc=d.get("adc"),
                         mode=d.get("mode"), actor=d.get("actor"),
                         status="closed" if d.get("ended") else "open",
                         initialized=d.get("initialized"), saved_types=list(d.get("saved") or {}),
                         verify_summary=d.get("verify_summary"), verdict=d.get("verdict"),
                         memo=d.get("memo"), created=d.get("created"), ended=d.get("ended"),
                         points=len(d.get("points") or [])))
        if len(rows) >= limit:
            break
    return rows


def _json_get(sid):
    f = _dir() / f"{sid}.json"
    if not f.is_file():
        raise NotFound(sid)
    d = json.loads(f.read_text())
    ses = {k: v for k, v in d.items() if k not in ("points", "verify_points", "jog_log", "tables",
                                                    "backup", "fw", "new", "events")}
    ses["saved_types"] = list(d.get("saved") or {})
    return dict(session=ses, tables=d.get("tables") or {}, points=d.get("points") or [],
                verify_points=d.get("verify_points") or [], jog=d.get("jog_log") or [])


# ── 비교 (5-6) ───────────────────────────────────────────────────────

def _final(rec, tname):
    """비교에 쓸 테이블 — F/W 에 저장한 것 → 측정으로 만든 것 → (일부 구간 보정에서 손대지 않은
    테이블은) 세션 시작 때 백업 = 그때 F/W 가 쓰던 값"""
    stages = ("saved", "new", "backup") if rec["session"].get("mode") == "partial" else ("saved", "new")
    for st in stages:
        t = (rec["tables"].get(st) or {}).get(tname)
        if t:
            return st, t
    return None, None


def _curve(tname, t, adc):
    """테이블 → [(공칭, 실측)]  — DAC 형은 DAC 의 공칭 V, VS 형은 raw 의 공칭 V"""
    ty = NAME2TYPE[tname]
    out = []
    if T.is_dac(ty):
        for x, y in zip(t["x"], t["y"]):
            if y <= 0 and ty == T.HV_DAC:
                continue                                  # 0 기준점
            out.append((T._nominal_v(ty, y), x))
    else:
        fs = T.ADC_FS.get(adc, 4095)
        for x, y in zip(t["x"], t["y"]):
            if x <= 0:
                continue
            out.append((x * 200.0 / fs, y))
    return out


def _fit(pts):
    n = len(pts)
    if n < 2:
        return None, None
    mx = sum(p[0] for p in pts) / n
    my = sum(p[1] for p in pts) / n
    sxx = sum((p[0] - mx) ** 2 for p in pts)
    if sxx == 0:
        return None, None
    k = sum((p[0] - mx) * (p[1] - my) for p in pts) / sxx
    return k, my - k * mx


def _interp(pts, x):
    if not pts:
        return None
    if x <= pts[0][0]:
        i = 0
    elif x >= pts[-1][0]:
        i = len(pts) - 2
    else:
        i = next(k for k in range(1, len(pts)) if x <= pts[k][0]) - 1
    if len(pts) < 2:
        return pts[0][1]
    (x1, y1), (x2, y2) = pts[i], pts[i + 1]
    return y1 if x2 == x1 else y1 + (x - x1) * (y2 - y1) / (x2 - x1)


async def compare(ids, tname="HV_DAC", base="nominal", unit="V"):
    """여러 세션의 테이블을 공칭 대비(또는 기준 세션 대비) 편차 곡선으로.
    @return dict(type, base, unit, series=[{id, device_id, sn, created, stage, points:[{nom, meas, dev}]}],
                 summary=[{id, slope, offset, max_dev, start_v, verify_max_err, ...}])"""
    if tname not in NAME2TYPE:
        raise ValueError("type 은 HV_DAC | HV_VS | CV_DAC")
    recs = []
    for sid in ids:
        recs.append(await get(sid, with_points=False))
    curves = {}
    for r in recs:
        st, t = _final(r, tname)
        curves[r["session"]["id"]] = (st, _curve(tname, t, r["session"].get("adc")) if t else [])
    base_pts = None
    if base != "nominal":
        if base not in curves:
            raise ValueError("기준 세션이 비교 목록에 없음")
        base_pts = curves[base][1]
        if len(base_pts) < 2:
            raise ValueError(f"기준 세션에 {tname} 테이블이 없음")
    series, summary = [], []
    for r in recs:
        ses = r["session"]
        st, pts = curves[ses["id"]]
        rows = []
        for nom, meas in pts:
            ref = nom if base_pts is None else _interp(base_pts, nom)
            dev = meas - ref
            if unit == "%":
                dev = dev / ref * 100 if ref else None
            rows.append(dict(nom=nom, meas=meas, dev=dev))
        k, b = _fit(pts)
        devs = [p["dev"] for p in rows if p["dev"] is not None and not math.isnan(p["dev"])]
        vs = ses.get("verify_summary") or {}
        tg = "cv" if tname == "CV_DAC" else "hv"
        summary.append(dict(
            id=ses["id"], device_id=ses["device_id"], sn=ses.get("sn"), created=ses.get("created"),
            verdict=ses.get("verdict"), stage=st, no=len(pts), slope=k, offset=b,
            max_dev=max(devs, key=abs) if devs else None,
            start_v=min((m for _, m in pts), default=None) if tname == "HV_DAC" else None,
            verify_max_err=(vs.get(tg) or {}).get("max_err"),
            verify_max_disp_err=(vs.get("hv") or {}).get("max_disp_err") if tname == "HV_VS" else None))
        series.append(dict(id=ses["id"], device_id=ses["device_id"], sn=ses.get("sn"),
                           created=ses.get("created"), stage=st, points=rows))
    return dict(type=tname, base=base, unit=unit, series=series, summary=summary)


def csv_rows(rec):
    """세션 상세 → CSV 줄 (측정 원시 + 검증)"""
    yield ["kind", "target", "seq", "nominal_v", "set_v", "dac", "dmm_v", "dmm_sd", "hv_vs", "adc_raw",
           "err_v", "disp_err_v"]
    for kind, key in (("sweep", "points"), ("verify", "verify_points")):
        for i, p in enumerate(rec[key]):
            yield [kind, p.get("target"), p.get("seq", i + 1), p.get("nominal"), p.get("setv", p.get("set")),
                   p.get("dac"), p.get("meas"), p.get("sd"), p.get("hv_vs"), p.get("raw"), p.get("err"),
                   p.get("disp_err")]
