"""heatmap 측정 — 서버 ↔ 브리지(UDP 0x50~0x5B) ↔ STM32 측정 엔진(0x85~0x8F)   2026-09-27

STM32 F/W 가 측정 순회를 스스로 돈다 (DOC/AOS_H753_V1_Single_프로그램_수정_사항_정리.md 5장).
서버가 하는 일
  시작  : 상태 조회 → 격자(LFV·CV) 확인 → 샘플 세트(0x54) → 측정 시작(0x55), 각각 0x57 상태로 확인
  수신  : 0x59 heatmap → runs.ingest_heatmap() → 적재되면 0x5A ACK (브리지는 ACK 까지 재전송)
          0x5B 완료    → run 자동 종료 (status 0 = done, 1 = 중단)
  제어  : 일시정지 / 재개 / 중단 → 0x56.  STM32 는 **지금 찍는 1장(≈17 s)을 끝낸 뒤** 반영한다
지금은 Sample(fast) 만 장비로 보낸다.  Full · 1hour 는 서버 격자(섹션 X=HV, Y=Frq)와
F/W(섹션 X=Frq, Y=HV)의 축 배치를 맞춘 뒤에 연다.
"""
from __future__ import annotations

import asyncio
import struct
import time

import udp_server as S

from . import hooks, live
from . import runs
from .db import store

MODE_FW = {"full8": 0, "hour1": 1, "fast": 2}
FW_MODE = {v: k for k, v in MODE_FW.items()}
ST_NAME = {0: "idle", 1: "running", 2: "paused", 3: "done", 4: "aborted"}
ENABLED_MODES = ("fast",)              # 장비로 보내는 모드
CTRL = {"abort": 0, "pause": 1, "resume": 2}
TIMEOUT = 2.0                          # 대기 중인 STM32 는 수백 ms 안에 0x8E 를 돌려준다


class HmapDev:
    def __init__(self, did):
        self.did = did
        self.run_id = None
        self.mode = None
        self.want = None               # 사용자가 원하는 상태: running | paused | stopped
        self.status: dict | None = None
        self.status_t = 0.0
        self.cfg: bytes | None = None
        self.got = 0                   # 이번 run 에서 적재한 장수
        self.last_hm_t = 0.0
        self.last_err = None
        self.done_hseq: set = set()    # 처리 끝난 hseq (브리지 재전송 중복)
        self.inflight: set = set()


DEVS: dict[int, HmapDev] = {}


def dev_of(did) -> HmapDev:
    d = DEVS.get(did)
    if d is None:
        d = DEVS[did] = HmapDev(did)
    return d


# ── 송수신 ─────────────────────────────────────────────────────────────

class IO:
    def __init__(self):
        self.acks: dict = {}           # (did, seq) -> future
        self.resp: dict = {}           # (did, cmd) -> [(pred, future)]

    def on_ack(self, dev, ack_cmd, result, ack_seq):
        f = self.acks.pop((dev.did, ack_seq), None)
        if f and not f.done():
            f.set_result(result)

    def deliver(self, did, cmd, value):
        for pred, f in list(self.resp.get((did, cmd), [])):
            if not f.done() and (pred is None or pred(value)):
                f.set_result(value)

    def send(self, did, cmd, payload=b""):
        proto = S.HOLDER.get("aos")
        dev = S.AOSES.get(did)
        if proto is None:
            raise runs.RunError("UDP 서버 준비 안 됨", 503)
        if dev is None or not dev.online:
            raise runs.RunError(f"AOS {did:02d} 오프라인 — 장비로 측정 명령을 보낼 수 없습니다", 409)
        seq = proto.send(dev, cmd, payload)
        if not seq:
            raise runs.RunError(f"AOS {did:02d} 주소 미확인", 409)
        return seq

    async def ack(self, did, cmd, payload=b"", retries=2):
        loop = asyncio.get_running_loop()
        for _ in range(retries + 1):
            seq = self.send(did, cmd, payload)
            f = loop.create_future()
            self.acks[(did, seq)] = f
            try:
                res = await asyncio.wait_for(f, TIMEOUT)
            except asyncio.TimeoutError:
                self.acks.pop((did, seq), None)
                continue
            if res == 1:
                raise runs.RunError(f"브리지가 {S.AOS_CMD_NAME.get(cmd, hex(cmd))} 명령을 모릅니다 — 브리지 F/W 갱신 필요", 502)
            if res:
                raise runs.RunError(f"브리지가 {S.AOS_CMD_NAME.get(cmd, hex(cmd))} 거부 (result={res})", 502)
            return
        raise runs.RunError(f"브리지 무응답 — {S.AOS_CMD_NAME.get(cmd, hex(cmd))}", 504)

    async def call(self, did, cmd, payload, resp_cmd, pred=None, retries=2, what="", timeout=TIMEOUT):
        """명령을 보내고 STM32 응답(resp_cmd)이 pred 를 만족할 때까지 기다린다"""
        loop = asyncio.get_running_loop()
        last = None
        for _ in range(retries + 1):
            f = loop.create_future()
            key = (did, resp_cmd)
            ent = (lambda v: (pred is None or pred(v)), f)
            self.resp.setdefault(key, []).append(ent)
            try:
                await self.ack(did, cmd, payload)
                last = await asyncio.wait_for(f, timeout)
                return last
            except asyncio.TimeoutError:
                continue
            finally:
                lst = self.resp.get(key, [])
                if ent in lst:
                    lst.remove(ent)
        st = dev_of(did).status
        raise runs.RunError(f"STM32 응답 없음 — {what or S.AOS_CMD_NAME.get(cmd, hex(cmd))}"
                            + (f" (장비 상태 {ST_NAME.get(st['state'], st['state'])})" if st else ""), 504)


io = IO()


def parse_status(pl: bytes) -> dict:
    (state, mode, total, done, index, sy, sx, hy, hx, el, scan, nsample, _r) = struct.unpack(
        S.AOS_HMAP_STATUS_FMT, pl[:20])
    return dict(state=state, state_name=ST_NAME.get(state, str(state)), mode=FW_MODE.get(mode, mode),
                total=total, done=done, index=index, sy=sy, sx=sx, hy=hy, hx=hx,
                elapsed_s=round(el / 1000, 1), scan_running=bool(scan), sample_count=nsample)


def parse_cfg(pl: bytes) -> dict | None:
    if len(pl) < 236:
        return None
    no_lfv, no_cv = pl[12], pl[13]
    f = lambda off, n: [round(v, 4) for v in struct.unpack_from(f"<{n}f", pl, off)]  # noqa: E731
    return dict(no_sx=pl[8], no_sy=pl[9], no_hx=pl[10], no_hy=pl[11], no_lfv=no_lfv, no_cv=no_cv,
                delay_ms=struct.unpack_from("<H", pl, 14)[0],
                frq_list=f(16, 10), hv_list=f(56, 10), duty_list=f(96, 4), lff_list=f(112, 4),
                lfv_list=f(128, 16)[:no_lfv], cv_list=f(192, 11)[:no_cv])


# ── 시작 · 제어 ───────────────────────────────────────────────────────

def _block(did, on):
    (S.HMAP_BLOCK.add if on else S.HMAP_BLOCK.discard)(did)


async def query(did) -> dict:
    return await io.call(did, S.A_HMAP_QUERY, b"", S.A_HMAP_STATUS, what="상태 조회 (0x8D)")


async def start(did, run: dict):
    """run(DB 에 막 만든 것)을 장비에서 시작한다.  실패하면 RunError (호출부가 run 을 abort)"""
    mode = run["mode"]
    if mode not in ENABLED_MODES:
        raise runs.RunError(f"{mode} 모드는 아직 장비로 보낼 수 없습니다 (Sample 만 지원)", 400)
    d = dev_of(did)
    st = await query(did)
    if st["state"] in (1, 2):
        raise runs.RunError(f"장비에서 이미 측정이 {'진행' if st['state'] == 1 else '일시정지'} 중입니다 "
                            f"({st['done']}/{st['total']}) — '장비 측정 중단' 뒤 다시 시작하세요", 409)
    # 격자 — F/W 의 LFV·CV 가 서버 격자와 같아야 heatmap 을 그대로 적재할 수 있다
    cfg = await io.call(did, S.A_HMAP_CFG_Q, b"", S.A_HMAP_CFG, what="격자 설정 조회 (0x87)")
    g = run["grid"]
    bad = []
    if cfg["no_lfv"] != g["no_lfv"] or any(abs(a - b) > 1e-3 for a, b in zip(cfg["lfv_list"], g["lfv_list"])):
        bad.append(f"LFV {cfg['no_lfv']}점 {cfg['lfv_list'][:1]}~{cfg['lfv_list'][-1:]}")
    if cfg["no_cv"] != g["no_cv"] or any(abs(a - b) > 1e-3 for a, b in zip(cfg["cv_list"], g["cv_list"])):
        bad.append(f"CV {cfg['no_cv']}점 {cfg['cv_list'][:1]}~{cfg['cv_list'][-1:]}")
    if bad:
        raise runs.RunError("F/W 측정 격자가 서버와 다릅니다 — " + ", ".join(bad), 409)
    if mode == "fast":
        ps = g["param_sets"]
        pl = bytes([len(ps), 0]) + b"".join(struct.pack("<4f", p["hv"], p["frq"], p["duty"], p["lff"])
                                              for p in ps)
        await io.call(did, S.A_HMAP_SAMPLE, pl, S.A_HMAP_STATUS,
                      pred=lambda v: v["sample_count"] == len(ps) and v["state"] != 1,
                      what=f"샘플 세트 {len(ps)}개 (0x8F)")
    d.run_id, d.mode, d.want, d.got = run["run_id"], mode, "running", 0
    d.done_hseq.clear()
    d.last_err = None
    _block(did, True)
    try:
        # 한 번만 보낸다 — 이미 시작했는데 다시 보내면 STM32 가 첫 장(≈17 s)을 찍는 동안 응답이 없다.
        # 예전 F/W 는 시작 때 Bias 3 s 뒤에 회신하므로 넉넉히 기다린다.
        await io.call(did, S.A_HMAP_START, bytes([MODE_FW[mode], 0, 0, 0]), S.A_HMAP_STATUS,
                      pred=lambda v: v["state"] == 1, what="측정 시작 (0x8B)", retries=0, timeout=6.0)
    except runs.RunError:
        st = d.status or {}
        if not (st.get("state") == 1 and time.time() - d.status_t < 10):
            d.run_id, d.want = None, None
            _block(did, False)
            raise
    live.add_event("info", "hmap_start", f"AOS {did:02d} · 장비 측정 시작 — Sample {len(g['param_sets'])}장 "
                                         f"(run #{run['run_id']})", S.DEV_AOS, did)


async def ctrl(did, action, run_id=None, force=False):
    """일시정지·재개·중단.  STM32 는 지금 찍는 1장을 끝낸 뒤 반영 → 응답을 기다리지 않는다.
    force=False 면 이 run 이 장비에서 돌고 있을 때만 보낸다 (DB 만 있는 run 은 조용히 넘어감)"""
    d = dev_of(did)
    if not force and (d.run_id is None or (run_id is not None and d.run_id != run_id)):
        return False
    d.want = {"abort": "stopped", "pause": "paused", "resume": "running"}[action]
    await io.ack(did, S.A_HMAP_CTRL, bytes([CTRL[action], 0, 0, 0]))
    if action == "abort":
        _block(did, False)
    return True


# ── 수신 (udp_server 훅 — 블로킹 금지) ────────────────────────────────

def on_hmap(dev, cmd, seq, pl):
    d = dev_of(dev.did)
    if cmd == S.A_HMAP_STATUS and len(pl) >= 20:
        st = parse_status(pl)
        d.status, d.status_t = st, time.time()
        io.deliver(dev.did, cmd, st)
        if st["state"] == 1 and d.want != "stopped":
            _block(dev.did, True)
        elif st["state"] in (0, 3, 4):
            _block(dev.did, False)
        # 재개를 눌렀는데 STM32 가 그 사이 일시정지로 들어갔다 → 한 번 더
        if d.want == "running" and st["state"] == 2:
            asyncio.get_event_loop().create_task(_safe(io.ack(dev.did, S.A_HMAP_CTRL, bytes([2, 0, 0, 0]))))
    elif cmd == S.A_HMAP_CFG:
        c = parse_cfg(pl)
        if c:
            d.cfg = c
            io.deliver(dev.did, cmd, c)
    elif cmd in (S.A_HMAP_DATA, S.A_HMAP_DONE) and len(pl) >= 4:
        hseq = struct.unpack_from("<H", pl, 0)[0]
        if hseq in d.done_hseq:
            _ack(dev.did, hseq)                     # 이미 처리함 — ACK 가 유실됐었다
            return
        if hseq in d.inflight:
            return
        d.inflight.add(hseq)
        fn = _on_data if cmd == S.A_HMAP_DATA else _on_done
        asyncio.get_event_loop().create_task(_guard(d, hseq, fn(d, hseq, pl[4:])))


async def _safe(coro):
    try:
        await coro
    except Exception:                               # noqa: BLE001
        pass


async def _guard(d, hseq, coro):
    try:
        ok = await coro
        if ok:
            d.done_hseq.add(hseq)
            if len(d.done_hseq) > 4000:
                d.done_hseq = set(sorted(d.done_hseq)[-2000:])
            _ack(d.did, hseq)
    except Exception as e:                          # noqa: BLE001 — ACK 하지 않으면 브리지가 다시 보낸다
        d.last_err = repr(e)
        print(f"[HMAP] AOS {d.did} hseq={hseq} 처리 실패 (재전송 대기): {e!r}", flush=True)
    finally:
        d.inflight.discard(hseq)


def _ack(did, hseq):
    try:
        io.send(did, S.A_HMAP_ACK, struct.pack("<HH", hseq, 0))
    except runs.RunError:
        pass


async def _run_for(d) -> int | None:
    if d.run_id:
        return d.run_id
    rid = store.active_run.get(d.did)
    if rid:
        return rid
    if not store.ok:
        return None
    async with store.pool.acquire() as c:          # 서버 재시작 뒤 — 일시정지된 run 까지
        return await c.fetchval("""SELECT run_id FROM run WHERE device_id=$1 AND status IN ('running','paused')
                                   ORDER BY started_at DESC LIMIT 1""", d.did)


async def _on_data(d, hseq, pl) -> bool:
    if len(pl) < 8:
        return True
    sy, sx, ncv, nlfv, hy, hx = struct.unpack_from("<BBHHBB", pl, 0)
    data = pl[8:]
    rid = await _run_for(d)
    if rid is None:
        live.add_event("warn", "hmap_orphan", f"AOS {d.did:02d} · heatmap 수신했으나 진행 중인 run 없음 — 버림",
                       S.DEV_AOS, d.did)
        return True
    if len(data) != ncv * nlfv * 2:
        d.last_err = f"heatmap 크기 불일치 {len(data)}B ≠ {ncv}×{nlfv}×2"
        return True
    run = await runs.get_run(rid)
    try:
        if run["mode"] == "fast":
            res, ci = await runs.ingest_heatmap(rid, payload=data, fmt=0, param_no=sx + 1)
        else:
            res, ci = await runs.ingest_heatmap(rid, payload=data, fmt=0, sy=sy, sx=sx, hy=hy, hx=hx)
    except runs.RunError as e:
        # 닫힌 run · 격자 불일치 — 다시 보내도 같다 → ACK 하고 버린다
        d.last_err = e.msg
        live.add_event("warn", "hmap_reject", f"AOS {d.did:02d} · heatmap 버림 — {e.msg}", S.DEV_AOS, d.did)
        return True
    if res == "ok":
        d.got += 1
        # 전류 그래프 — 측정 순서(CV 바깥 · LFV 안쪽) 그대로 1점 100 ms
        live.push_hmap_curve(d.did, struct.unpack(f"<{ncv * nlfv}H", data))
    d.last_hm_t = time.time()
    from . import api                               # 진행률 캐시 즉시 갱신
    await api.refresh_cache()
    return True


async def _on_done(d, hseq, pl) -> bool:
    status = pl[0] if pl else 0
    rid = await _run_for(d)
    _block(d.did, False)
    want = d.want
    d.run_id, d.want = None, None
    if rid is None:
        return True
    run = await runs.get_run(rid)
    if run["status"] not in ("running", "paused"):
        return True                                 # 사용자가 이미 종료/중단
    # 장비가 찍은 장수보다 적게 들어왔으면 늦게 오는 재전송을 잠시 기다린다
    fw_done = (d.status or {}).get("done") or 0
    t0 = time.time()
    while run["received_heatmaps"] < min(fw_done, run["expected_heatmaps"]) and time.time() - t0 < 8:
        await asyncio.sleep(0.5)
        run = await runs.get_run(rid)
    if status == 0:
        await runs.finish_run(rid, "device")
    else:
        await runs.abort_run(rid, "device", "사용자 중단" if want == "stopped" else "장비에서 측정 중단")
    from . import api
    await api.refresh_cache()
    return True


# ── 화면용 ────────────────────────────────────────────────────────────

def view(did):
    d = DEVS.get(did)
    if d is None or d.status is None:
        return None
    st = d.status
    return dict(state=st["state_name"], mode=st["mode"], done=st["done"], total=st["total"],
                elapsed_s=st["elapsed_s"], scan=st["scan_running"], age_s=round(time.time() - d.status_t, 1),
                run_id=d.run_id, want=d.want, error=d.last_err)


def install_hooks():
    hooks.register("aos_ack", io.on_ack)
    hooks.register("aos_hmap", on_hmap)
