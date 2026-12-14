#!/usr/bin/env python3
"""
aos_sim.py — AOS ID=1 브리지 흉내내기 (ESP32 없이 서버를 검증할 때)

    python3 aos_sim.py [서버IP] [DID] [로컬포트]
    python3 aos_sim.py 192.168.0.6 1
    python3 aos_sim.py 127.0.0.1 1 6500   # 서버와 같은 PC 에서 돌릴 때

콘솔 P4 Manual 7종 — HV·FRQ·DUTY·CV·LF On/Off·LF_FRQ·LF_VOLT.
캘리브레이션 0x46~0x4E (2026-09-27) — STM32 보정 테이블·HV/CV 출력 모델 포함.
DMM 흉내: 환경변수 AOS_SIM_DMM=5025 이면 TCP 로 Keysight 34461A SCPI 를 흉내 낸다
  (CONF:VOLT:DC 1000 → HV 출력, 10 → CV 출력을 읽음).  서버 .env 에 GTS_DMM_HOST=127.0.0.1
  AOS_SIM_CALNO=40 이면 F/W CAL_NO 40 (지금 F/W) — 101 포인트 쓰기가 되읽기에서 틀어진다
서버가 0x40~0x43 을 내려보내면 섀도를 갱신하고 0x44 AOS_PARAMS 로 되올린다
(실제 브리지가 STM32 0x2A/0x52 를 쏘고 0x02 로 되읽는 자리다).
"""
import socket
import os
import struct
import sys
import time

sys.path.insert(0, ".")
from udp_server import (gfc_build, gfc_parse, AOS_PARAMS_FMT, AOS_STATUS_FMT,
                        A_HELLO, A_ACK, A_EVENT, A_PING, A_PARAM_SET,
                        A_LF_MODE, A_LF_SHAPE, A_PARAMS_QUERY, A_PARAMS,
                        A_STATUS, AOS_CMD_NAME, PARAM_NAME,
                        AOS_FLAG_LF_ON, AOS_FLAG_APPLIED, AOS_FLAG_UART_OK,
                        DTYPE_AOS, A_CAL_MODE, A_CAL_WRITE, A_CAL_QUERY, A_CAL_TABLE,
                        A_CAL_SENSE_Q, A_CAL_SENSE, AOS_CAL_SENSE_FMT,
                        A_HMAP_CFG_Q, A_HMAP_CFG, A_HMAP_SAMPLE, A_HMAP_START, A_HMAP_CTRL,
                        A_HMAP_STATUS, A_HMAP_QUERY, A_HMAP_DATA, A_HMAP_ACK, A_HMAP_DONE,
                        AOS_HMAP_STATUS_FMT, AOS_FLAG_HMAP_RUN)
import math
import random
import threading
from gts import caltable as CT

SERVER = sys.argv[1] if len(sys.argv) > 1 else "192.168.0.6"
DID = int(sys.argv[2]) if len(sys.argv) > 2 else 1
PORT = 5500
LOCAL_PORT = int(sys.argv[3]) if len(sys.argv) > 3 else PORT

# 섀도 — aos_ctrl.c 의 기본값과 같다
P = [50.0, 500.0, 50.0, 0.0, 200.0, 2.5]        # HV FRQ DUTY CV LF_FRQ LF_VOLT
RANGE = [(0, 200), (200, 800), (20, 80), (-5, 5), (50, 200), (0, 5)]
lf_on, lf_shape, applied = 0, 0, False
# 펌웨어의 AOS_LF_SHAPE_FIXED 와 같다 — STM32 파형은 6(eSquare) 고정이라
# 콘솔이 무엇을 고르든 SQUARE(0) 로 보고한다.
LF_SHAPE_FIXED = True
seq = 0


def nseq():
    global seq
    seq = (seq + 1) & 0xFFFF
    return seq


def params_bytes():
    return struct.pack(AOS_PARAMS_FMT, P[0], P[1], P[2], P[3], P[4], P[5],
                       lf_on, lf_shape)


# ── STM32 보정 테이블 + 하드웨어 모델 (캘리브레이션 시험용) ─────────────────
CAL_NO = int(os.environ.get("AOS_SIM_CALNO", "101"))
TBL = {   # 소스 기본값 흉내 (예전 수동 입력 테이블 모양)
    0: ([0.0] + [51.2 + i * 6 for i in range(24)] + [198.6],
        [0, 1] + [int((51.2 + i * 6 + 1.2) * 300) for i in range(1, 24)] + [60000]),
    1: ([0] + [int(200 + i * 85) for i in range(23)], [0.0] + [30.0 + i * 6.6 for i in range(23)]),   # MCP3202 12 bit
    2: ([0, 65535], [0.0, 10.0]),
    3: ([0, 65535], [0.0, 10.0]),
    4: ([-5.02 + i * 0.3347 for i in range(31)], [int(i * 2184.5) for i in range(31)]),
    5: ([0, 65535], [0.0, 10.0]),
}
cal_mode = False


def hv_real():
    """HV 실제 출력 [V] — DAC 9650 아래는 출력 없음, 위는 약간의 이득·오프셋·굴곡"""
    if P[0] <= 0:
        return 0.0
    dac = CT.fw_dac(*TBL[0], P[0])
    if dac < 8840:                      # 출력 시작 ≈ 29.5 V
        return 0.003
    vn = dac * 200 / 60000              # 2026-11-12: 200 V = DAC 60000
    return vn * 0.9986 + 0.31 + 0.22 * math.sin(vn / 17) + 0.06 * math.sin(vn / 3.1)


def hv_raw():
    # MCP3202 12 bit — 대략 (200 → 30 V) · (2000 → 170 V) 직선 + 이득 오차·잡음
    return max(0, min(4095, int(round(hv_real() * 12.857 * 1.004 - 185.7 + 3 + random.gauss(0, 0.4)))))


def hv_vs():
    return CT.fw_sense(*TBL[1], hv_raw())


def cv_real():
    dac = CT.fw_dac(*TBL[4], P[3])
    return ((dac + 1) * 10 / 65536 - 5) * 1.002 + 0.013 + 0.004 * math.sin(dac / 5000)


# 출력이 따라오는 시간 흉내 — AOS_SIM_DMM_TAU 초 (1차 지연, 기본 0 = 즉시)
DMM_TAU = float(os.environ.get("AOS_SIM_DMM_TAU", "0"))
_lag = {True: [0.0, 0.0], False: [0.0, 0.0]}      # hv? -> [값, 시각]


def dmm_lag(hv, target):
    if DMM_TAU <= 0:
        return target
    v, t = _lag[hv]
    now = time.time()
    v = target + (v - target) * math.exp(-(now - t) / DMM_TAU)
    _lag[hv] = [v, now]
    return v


def dmm_server(port):
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("0.0.0.0", port))
    srv.listen(1)
    print(f"[SIM] DMM 34461A 흉내 TCP {port}")
    while True:
        c, a = srv.accept()
        rng, cnt, f = 1000.0, 1, c.makefile("rwb")
        try:
            for line in f:
                cmd = line.decode().strip().upper()
                if cmd == "*IDN?":
                    f.write(b"Keysight Technologies,34461A,SIM00001,A.03.03-sim\n")
                elif cmd.startswith("CONF:VOLT:DC"):
                    rng = float(cmd.split()[1])
                elif cmd.startswith("SAMP:COUN"):
                    cnt = int(cmd.split()[1])
                elif cmd == "READ?":
                    time.sleep(0.02 * cnt)
                    base = dmm_lag(rng >= 100, hv_real() if rng >= 100 else cv_real())
                    nz = 0.0004 if rng >= 100 else 0.00002
                    vals = [base + random.gauss(0, nz) for _ in range(cnt)]
                    if rng < 100 and abs(base) > 12:
                        vals = [9.9e37] * cnt
                    f.write((",".join(f"{v:+.8E}" for v in vals) + "\n").encode())
                f.flush()
        except OSError:
            pass
        c.close()


if os.environ.get("AOS_SIM_DMM"):
    threading.Thread(target=dmm_server, args=(int(os.environ["AOS_SIM_DMM"]),), daemon=True).start()


def cal_handle(f, addr):
    """캘리브레이션 명령 — 응답했으면 True (ACK 는 호출부가)"""
    global cal_mode
    cmd, pl = f["cmd"], bytes(f["payload"])
    if cmd == A_CAL_MODE:
        cal_mode = bool(pl[0])
        print(f"      -> CAL_MODE {'ON' if cal_mode else 'OFF'}")
        return False
    if cmd == A_CAL_WRITE:
        t, xs, ys = CT.unpack(pl)
        n = min(len(xs), CAL_NO)            # F/W 는 검사 없이 CAL_NO 를 넘겨 쓴다 → 여기선 잘림으로 흉내
        TBL[t] = (xs[:n], ys[:n])
        print(f"      -> CAL_WRITE type {t} {len(xs)} point (저장 {n})")
        return False
    if cmd == A_CAL_QUERY:
        t = pl[0]
        s.sendto(gfc_build(DTYPE_AOS, DID, A_CAL_TABLE, f["seq"], CT.pack(t, *TBL[t])), addr)
        return True
    if cmd == A_CAL_SENSE_Q:
        win = struct.unpack_from("<H", pl, 0)[0]
        n = max(1, win // 25)                  # STM32 0x03 는 25 ms 마다
        v = [hv_vs() for _ in range(n)]
        time.sleep(min(win, 2000) / 1000)
        s.sendto(gfc_build(DTYPE_AOS, DID, A_CAL_SENSE, f["seq"],
                           struct.pack(AOS_CAL_SENSE_FMT, sum(v) / n, min(v), max(v), n, 0, 10)), addr)
        return True
    return None


# ── heatmap 측정 엔진 흉내 (STM32 Hmap_Run.c + 브리지 aos_hmap.c 재전송 큐) ──────────
#   AOS_SIM_HMAP_S = 장당 초 (기본 1.0, 실제 ≈17 s) · AOS_SIM_HMAP_DROP = 0x59 첫 송신을 버릴 확률
HM_SEC = float(os.environ.get("AOS_SIM_HMAP_S", "1.0"))
HM_DROP = float(os.environ.get("AOS_SIM_HMAP_DROP", "0"))
HM = dict(state=0, mode=0, total=0, done=0, index=0, t0=0.0, samples=[], pause=False, abort=False,
          next_t=0.0)
HQ = {}                  # hseq -> [cmd, payload, t_sent, tries]
hseq_n = 0
CFG_LFV = [round(0.2 * i, 1) for i in range(16)]
CFG_CV = [round(-1 + 0.2 * i, 1) for i in range(11)]


def hm_cfg_bytes():
    b = struct.pack("<IHH6BH", 0x484D4131, 1, 240, 10, 10, 4, 4, len(CFG_LFV), len(CFG_CV), 100)
    b += struct.pack("<10f", *[200 + 600 / 9 * i for i in range(10)])
    b += struct.pack("<10f", *[45 + 15 * i for i in range(10)])
    b += struct.pack("<4f", 50, 55, 60, 65) + struct.pack("<4f", 50, 100, 150, 200)
    b += struct.pack("<16f", *CFG_LFV) + struct.pack("<11f", *CFG_CV)
    return b + bytes(240 - len(b))


def hm_status():
    el = int((time.time() - HM["t0"]) * 1000) if HM["state"] else 0
    i = HM["index"]
    return struct.pack(AOS_HMAP_STATUS_FMT, HM["state"], HM["mode"], HM["total"], HM["done"], i,
                       0, min(i, 255), 0, 0, el, 1 if HM["state"] == 1 else 0, len(HM["samples"]), 0)


def hm_push(cmd, pl):
    global hseq_n
    hseq_n = (hseq_n % 0xFFFF) + 1
    HQ[hseq_n] = [cmd, struct.pack("<HH", hseq_n, 0) + pl, 0.0, 0]


def hm_map(i):
    hv, frq, duty, lff = HM["samples"][i]
    vals = []
    for iy in range(len(CFG_CV)):
        for ix in range(len(CFG_LFV)):
            cv, lfv = CFG_CV[iy], CFG_LFV[ix]
            peak = 0.3 + 0.1 * (hv / 100)
            # MCP3202 12 bit raw (0~4095) — 실제 F/W 와 같은 범위
            v = 800 + 2200 * math.exp(-((cv - (lfv * 0.2 - 0.3)) / peak) ** 2) * (0.5 + lfv / 6)
            vals.append(max(0, min(4095, int(v + random.gauss(0, 20)))))
    return struct.pack("<BBHHBB", 0, i, len(CFG_CV), len(CFG_LFV), 0, 0) + struct.pack(f"<{len(vals)}H", *vals)


def hm_tick():
    now = time.time()
    if HM["state"] == 1 and now >= HM["next_t"]:
        if HM["abort"]:
            HM["state"], HM["abort"] = 4, False
            hm_push(A_HMAP_DONE, struct.pack("<BBHI", 1, 0, 0, 0))
            print("[SIM] HMAP 중단 (0x85 status 1)")
        elif HM["pause"]:
            HM["state"], HM["pause"] = 2, False
            print("[SIM] HMAP 일시정지")
        elif HM["index"] >= HM["total"]:
            HM["state"] = 3
            hm_push(A_HMAP_DONE, struct.pack("<BBHI", 0, 0, 11, int((now - HM["t0"]) * 1000)))
            print("[SIM] HMAP 완료 (0x85)")
        else:
            hm_push(A_HMAP_DATA, hm_map(HM["index"]))
            print(f"[SIM] HMAP 0x86 #{HM['index']}")
            HM["index"] += 1
            HM["done"] += 1
            HM["next_t"] = now + HM_SEC
            s.sendto(gfc_build(DTYPE_AOS, DID, A_HMAP_STATUS, nseq(), hm_status()), dest)
    for h, it in sorted(HQ.items()):
        if it[0] == A_HMAP_DONE and any(k < h and v[0] == A_HMAP_DATA for k, v in HQ.items()):
            continue                                # 브리지와 같이 — 완료는 앞선 heatmap ACK 뒤
        if now - it[2] >= 1.5:
            it[2], it[3] = now, it[3] + 1
            if it[3] == 1 and random.random() < HM_DROP:
                print(f"[SIM] (0x59 hseq={h} 첫 송신 유실 흉내)")
                continue
            s.sendto(gfc_build(DTYPE_AOS, DID, it[0], nseq(), it[1]), dest)


def hm_handle(f, addr):
    cmd, pl = f["cmd"], bytes(f["payload"])
    reply = None
    if cmd == A_HMAP_ACK:
        HQ.pop(struct.unpack_from("<H", pl, 0)[0], None)
        return True                                 # ACK 에는 ACK 하지 않는다
    if cmd == A_HMAP_CFG_Q:
        reply = (A_HMAP_CFG, hm_cfg_bytes())
    elif cmd == A_HMAP_QUERY:
        reply = (A_HMAP_STATUS, hm_status())
    elif cmd == A_HMAP_SAMPLE:
        n = pl[0]
        if HM["state"] != 1 and 0 < n <= 16 and len(pl) >= 2 + 16 * n:
            HM["samples"] = [struct.unpack_from("<4f", pl, 2 + 16 * i) for i in range(n)]
            print(f"      -> 샘플 세트 {n}")
        reply = (A_HMAP_STATUS, hm_status())
    elif cmd == A_HMAP_START:
        mode = pl[0]
        if HM["state"] == 2 and HM["mode"] == mode:
            HM["state"] = 1
        elif HM["state"] != 1 and mode == 2 and HM["samples"]:
            HM.update(state=1, mode=2, total=len(HM["samples"]), done=0, index=0, t0=time.time(),
                      pause=False, abort=False, next_t=time.time() + HM_SEC)
            print(f"      -> HMAP 시작 Sample {HM['total']}")
            if os.environ.get("AOS_SIM_OLDFW"):         # 예전 F/W: 시작 때 Bias 3 s 뒤에 회신
                time.sleep(3.0)
        reply = (A_HMAP_STATUS, hm_status())
    elif cmd == A_HMAP_CTRL:
        a = pl[0]
        if a == 0 and HM["state"] in (1, 2):
            if HM["state"] == 2:
                HM["state"] = 4
                hm_push(A_HMAP_DONE, struct.pack("<BBHI", 1, 0, 0, 0))
            else:
                HM["abort"] = True
        elif a == 1 and HM["state"] == 1:
            HM["pause"] = True
        elif a == 2 and HM["state"] == 2:
            HM["state"], HM["next_t"] = 1, time.time() + HM_SEC
        print(f"      -> HMAP 제어 {['abort', 'pause', 'resume'][a] if a < 3 else a}")
        reply = (A_HMAP_STATUS, hm_status())
    else:
        return None
    ack = struct.pack("<BBH", cmd, 0, f["seq"])
    s.sendto(gfc_build(DTYPE_AOS, DID, A_ACK, f["seq"], ack), addr)
    if reply:
        time.sleep(0.05)                            # STM32 가 메인 루프에서 처리하는 시간
        s.sendto(gfc_build(DTYPE_AOS, DID, reply[0], nseq(), reply[1]), dest)
    return True


def status_bytes():
    up = int(time.time() - boot)
    flags = AOS_FLAG_UART_OK
    if HM["state"] == 1:
        flags |= AOS_FLAG_HMAP_RUN
    if lf_on:
        flags |= AOS_FLAG_LF_ON
    if applied:
        flags |= AOS_FLAG_APPLIED
    # 시험용: 환경변수 AOS_SIM_CUR=zero → 옛 브리지처럼 0 만, nocur → err 0x2000(전류 미수신)
    if HM["state"] == 1:                        # 브리지와 같이 — 측정 중에는 1초 전류를 싣지 않는다
        return struct.pack(AOS_STATUS_FMT, up, up, 0, 0, 0, 0, 0, flags, -48, 0x2000)
    mode = os.environ.get("AOS_SIM_CUR", "")
    if mode == "zero":
        return struct.pack(AOS_STATUS_FMT, up, up, 0, 0, 0, 0, 0, flags, -48, 0)
    if mode == "nocur":
        return struct.pack(AOS_STATUS_FMT, up, up, 0, 0, 0, 0, 0, flags, -48, 0x2000)
    return struct.pack(AOS_STATUS_FMT, up, up, 1000, 0, 2000, 0, 0,
                       flags, -48, 0)


s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.bind(("0.0.0.0", LOCAL_PORT))
s.settimeout(0.1)
dest = (SERVER, PORT)
boot = time.time()

hello = (b"GTS-AOS".ljust(16, b"\0") + b"0.1.0-sim".ljust(16, b"\0")
         + bytes(6) + bytes([DTYPE_AOS, DID]) + struct.pack("<I", 0)
         + b"sim".ljust(16, b"\0") + bytes(4))
s.sendto(gfc_build(DTYPE_AOS, DID, A_HELLO, nseq(), hello), dest)
print(f"[SIM] AOS DID={DID} -> {SERVER}:{PORT}  (local {LOCAL_PORT})")
print(f"[SIM] HV={P[0]} FRQ={P[1]} DUTY={P[2]} CV={P[3]} "
      f"LF_FRQ={P[4]} LF_VOLT={P[5]} LF={'ON' if lf_on else 'OFF'}")

last = 0.0
while True:
    dirty = False
    try:
        data, addr = s.recvfrom(4096)
        f = gfc_parse(data)
        if f and f["cmd"] not in (A_ACK,):
            name = AOS_CMD_NAME.get(f["cmd"], hex(f["cmd"]))
            if f["cmd"] not in (A_CAL_SENSE_Q,):
                print(f"[SIM] RX {name} seq={f['seq']} "
                      f"{f['payload'].hex(' ') if len(f['payload']) < 40 else str(len(f['payload'])) + 'B'}")

            if f["cmd"] == A_PARAM_SET and len(f["payload"]) >= 8:
                pid = f["payload"][0]
                v = struct.unpack_from("<f", f["payload"], 4)[0]
                if pid < len(P):
                    lo, hi = RANGE[pid]
                    v2 = max(lo, min(hi, v))
                    if v2 != v:
                        print(f"      clamp {v:g} -> {v2:g}")
                    if P[pid] != v2:
                        P[pid] = v2
                        dirty = True
                    print(f"      -> {PARAM_NAME[pid]} = {v2:g}")
            elif f["cmd"] == A_LF_MODE and f["payload"]:
                nv = 1 if f["payload"][0] else 0
                if lf_on != nv:
                    lf_on = nv
                    dirty = True
                print(f"      -> LF {'ON' if lf_on else 'OFF'}")
            elif f["cmd"] == A_LF_SHAPE and f["payload"]:
                if LF_SHAPE_FIXED:
                    print(f"      -> LF shape 요청({f['payload'][0]}) 무시 "
                          f"— STM32 는 eSquare 고정")
                else:
                    if lf_shape != f["payload"][0]:
                        lf_shape = f["payload"][0]
                        dirty = True
                    print(f"      -> LF shape {lf_shape}")
            elif A_HMAP_CFG_Q <= f["cmd"] <= A_HMAP_DONE:
                if hm_handle(f, addr):
                    continue
            elif f["cmd"] in (A_CAL_MODE, A_CAL_WRITE, A_CAL_QUERY, A_CAL_SENSE_Q):
                if cal_handle(f, addr):
                    continue
            elif f["cmd"] == A_PARAMS_QUERY:
                s.sendto(gfc_build(DTYPE_AOS, DID, A_PARAMS, f["seq"],
                                   params_bytes()), addr)
                continue

            ack = struct.pack("<BBH", f["cmd"], 0, f["seq"])
            s.sendto(gfc_build(DTYPE_AOS, DID, A_ACK, f["seq"], ack), addr)

            if dirty:
                applied = True
                # 실제 브리지는 여기서 STM32 로 0x2A / 0x52 를 쏜다
                s.sendto(gfc_build(DTYPE_AOS, DID, A_PARAMS, nseq(),
                                   params_bytes()), dest)
    except socket.timeout:
        pass
    hm_tick()

    if time.time() - last >= 1.0:
        last = time.time()
        s.sendto(gfc_build(DTYPE_AOS, DID, A_STATUS, nseq(), status_bytes()), dest)
