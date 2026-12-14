"""Keysight 34461A — LAN SCPI raw socket (TCP 5025)

  - 명령 끝은 '\\n'. 34461A 는 동시에 한 접속만 받는다 → 서버가 접속 하나를 계속 들고 있는다.
  - 레인지 고정 (2026-09-27 결정): HV 측정 1000 V, CV 측정 10 V  (config.DMM_RANGE_*)
  - 평균: SAMP:COUN n → READ? 가 n 개를 쉼표로 돌려준다 → 서버에서 평균
  - 2026-11-14 "2~3 번 전 값이 나온다" 대응
      ① READ? 전에 소켓에 남은 응답 줄을 비운다 (늦게 온 앞 응답을 이번 값으로 읽지 않게)
      ② ABOR · *CLS 로 진행 중이던 측정·오류 큐를 정리하고 READ? (= INIT + FETCH, 새 측정)
      ③ 안정 대기: NPLC 1 로 1 회씩 빠르게 재다가 연속 두 값 차이가 허용치 안이면 그때 평균 측정
         (HV 램프·충전이 끝나기 전 값을 평균에 넣지 않는다).  config.DMM_STABLE_*

연결 확인 (iMac):  printf '*IDN?\\n' | nc -w 2 192.168.0.12 5025
"""
from __future__ import annotations

import asyncio
import statistics
import time

from . import config


class DmmError(Exception):
    pass


class Dmm:
    def __init__(self, host=None, port=None):
        self.host = host or config.DMM_HOST
        self.port = port or config.DMM_PORT
        self.reader = self.writer = None
        self.idn = None
        self.lock = asyncio.Lock()
        self._cfg = None               # (range, nplc, count) — 같으면 다시 보내지 않는다
        self.last_error = None
        self.last_read = None          # dict(v, n, sd, range, t)
        self.stale_drops = 0           # 버린 늦은 응답 줄 수 (진단용)

    @property
    def connected(self):
        return self.writer is not None and not self.writer.is_closing()

    def status(self):
        return dict(host=self.host, port=self.port, connected=self.connected, idn=self.idn,
                    range_hv=config.DMM_RANGE_HV, range_cv=config.DMM_RANGE_CV, nplc=config.DMM_NPLC,
                    stable=config.DMM_STABLE, stale_drops=self.stale_drops,
                    last_error=self.last_error, last_read=self.last_read)

    async def connect(self, host=None, port=None):
        async with self.lock:
            await self._close()
            if host:
                self.host = host
            if port:
                self.port = int(port)
            try:
                self.reader, self.writer = await asyncio.wait_for(
                    asyncio.open_connection(self.host, self.port), config.DMM_TIMEOUT)
                self._cfg = None
                await self._write("*CLS")
                self.idn = (await self._query("*IDN?")).strip()
                self.last_error = None
            except (OSError, asyncio.TimeoutError, DmmError) as e:
                await self._close()
                self.last_error = f"접속 실패 {self.host}:{self.port} — {e!r}"
                raise DmmError(self.last_error) from e
            return self.idn

    async def close(self):
        async with self.lock:
            await self._close()

    async def _close(self):
        if self.writer:
            try:
                self.writer.close()
            except Exception:           # noqa: BLE001
                pass
        self.reader = self.writer = None

    async def _write(self, cmd):
        if not self.connected:
            raise DmmError("DMM 미연결")
        self.writer.write((cmd + "\n").encode())
        await self.writer.drain()

    async def _query(self, cmd, timeout=None):
        await self._write(cmd)
        try:
            line = await asyncio.wait_for(self.reader.readline(), timeout or config.DMM_TIMEOUT)
        except asyncio.TimeoutError as e:
            await self._close()          # 응답이 섞이지 않게 끊는다. 다음 호출에서 재접속
            raise DmmError(f"DMM 무응답 ({cmd})") from e
        if not line:
            await self._close()
            raise DmmError("DMM 접속 끊김")
        return line.decode(errors="replace")

    async def _ensure(self):
        if not self.connected:
            self.reader = self.writer = None
            try:
                self.reader, self.writer = await asyncio.wait_for(
                    asyncio.open_connection(self.host, self.port), config.DMM_TIMEOUT)
                self._cfg = None
                self.idn = (await self._query("*IDN?")).strip()
            except (OSError, asyncio.TimeoutError) as e:
                self.last_error = f"접속 실패 {self.host}:{self.port} — {e!r}"
                raise DmmError(self.last_error) from e

    async def _drain(self):
        """소켓에 남은 응답 줄을 버린다 (앞선 READ? 의 늦은 응답 등)"""
        n = 0
        while self.reader is not None:
            try:
                line = await asyncio.wait_for(self.reader.readline(), 0.03)
            except asyncio.TimeoutError:
                break
            if not line:
                await self._close()
                break
            n += 1
        return n

    async def _setup(self, rng, nplc, n):
        cfg = (rng, nplc, n)
        if cfg != self._cfg:
            await self._write(f"CONF:VOLT:DC {rng:g}")
            await self._write(f"VOLT:DC:NPLC {nplc:g}")
            await self._write("VOLT:DC:ZERO:AUTO ON")
            await self._write("TRIG:SOUR IMM")
            await self._write("TRIG:COUN 1")
            await self._write(f"SAMP:COUN {n}")
            self._cfg = cfg

    async def _read_vals(self, rng, nplc, n):
        await self._setup(rng, nplc, n)
        stale = await self._drain()
        if stale:
            self.stale_drops += stale
        await self._write("ABOR")
        await self._write("*CLS")
        # 1 PLC = 20 ms (50 Hz 기준 여유), auto-zero 로 ×2
        tmo = config.DMM_TIMEOUT + n * nplc * 0.02 * 2.5
        return [float(x) for x in (await self._query("READ?", tmo)).strip().split(",") if x]

    async def read(self, target: str, n: int = 5, stable: bool | None = None):
        """target 'hv' → 1000 V 레인지, 'cv' → 10 V 레인지.  n 회 평균.
        stable(기본 config.DMM_STABLE) — 값이 자리 잡을 때까지 빠른 1 회 측정을 반복한 뒤 평균.
        @return dict(v=평균, n, sd, min, max, range, settle_reads, settled)"""
        rng = config.DMM_RANGE_HV if target == "hv" else config.DMM_RANGE_CV
        n = max(1, min(int(n), 100))
        stable = config.DMM_STABLE if stable is None else stable
        tol = config.DMM_STABLE_TOL_HV if target == "hv" else config.DMM_STABLE_TOL_CV
        pre, settled = [], True
        async with self.lock:
            try:
                await self._ensure()
                if stable:
                    settled = False
                    t0 = time.monotonic()
                    while True:
                        v1 = (await self._read_vals(rng, config.DMM_STABLE_NPLC, 1))[0]
                        if abs(v1) > 9e37:
                            break                    # 과입력 — 아래 평균 측정에서 오류로
                        if pre and abs(v1 - pre[-1]) <= tol:
                            pre.append(v1)
                            settled = True
                            break
                        pre.append(v1)
                        if time.monotonic() - t0 > config.DMM_STABLE_MAX_S:
                            break
                        await asyncio.sleep(config.DMM_STABLE_GAP_S)
                vals = await self._read_vals(rng, config.DMM_NPLC, n)
            except (DmmError, ValueError, IndexError) as e:
                self.last_error = str(e)
                raise DmmError(str(e)) from e
        if not vals:
            raise DmmError("DMM 응답 비어 있음")
        if any(abs(v) > 9e37 for v in vals):           # 34461A overload = ±9.9E37
            raise DmmError(f"DMM 과입력 (레인지 {rng:g} V)")
        r = dict(v=statistics.fmean(vals), n=len(vals),
                 sd=statistics.pstdev(vals) if len(vals) > 1 else 0.0,
                 min=min(vals), max=max(vals), range=rng, t=time.time(),
                 settle_reads=len(pre), settled=settled, pre=[round(x, 5) for x in pre])
        self.last_read = r
        return r


dmm = Dmm()
