#!/usr/bin/env python3
"""캘리브레이션 API 통합 시험 — aos_sim.py (AOS_SIM_DMM) 와 함께 돌린다.  ⚠ 실제 장비에 쓰지 말 것

    # 터미널 A (서버, DB 없이)
    GTS_BOOT_TOKEN=t GTS_DB_DISABLE=1 GTS_DMM_HOST=127.0.0.1 GTS_CAL_RAMP_DELAY=0.05 \\
        GTS_CAL_DIR=/tmp/gts_cal python3 gts_server.py
    # 터미널 B (AOS 브리지 + DMM 흉내)
    AOS_SIM_DMM=5025 python3 aos_sim.py 127.0.0.1 1 6500
    # 터미널 C
    python3 test_cal.py [host] [token] [cv|hv|db|both]
"""
import json
import sys
import time
import urllib.error
import urllib.request

HOST = sys.argv[1] if len(sys.argv) > 1 else "localhost"
TOKEN = sys.argv[2] if len(sys.argv) > 2 else "t"
WHAT = sys.argv[3] if len(sys.argv) > 3 else "both"
BASE = f"http://{HOST}:8081/api/cal"
ok = fail = 0


def req(method, path, body=None, expect=200):
    data = json.dumps(body).encode() if body is not None else None
    r = urllib.request.Request(BASE + path, data=data, method=method)
    r.add_header("Authorization", f"Bearer {TOKEN}")
    if data:
        r.add_header("Content-Type", "application/json")
    try:
        with urllib.request.urlopen(r, timeout=120) as resp:
            code, out = resp.status, json.loads(resp.read() or b"null")
    except urllib.error.HTTPError as e:
        code, out = e.code, json.loads(e.read() or b"null")
    if code != expect:
        raise SystemExit(f"FAIL {method} {path} → {code} {out}")
    return out


def check(name, cond, info=""):
    global ok, fail
    ok, fail = (ok + 1, fail) if cond else (ok, fail + 1)
    print(f"{'PASS' if cond else 'FAIL'}  {name}  {info}")


def wait_job(kind):
    while True:
        st = req("GET", "")["session"]
        j = st["job"]
        if j["state"] == "wait_user":
            print(f"      … {j['wait']} → continue")
            req("POST", "/job/continue")
        elif j["state"] in ("done", "aborted", "failed"):
            return st
        time.sleep(0.5)


def begin(target, mode):
    if req("GET", "")["session"]:
        req("DELETE", "/session")
    s = req("POST", "/session", dict(device_id=1, target=target, sn="SIM-0001", mode=mode))
    check("세션 시작", s["target"] == ("HV_VS" if target == "HV_ADC" else target) and s["mode"] == mode, s["target"])
    req("POST", "/session", dict(device_id=1), expect=409)
    st = req("GET", "")["session"]
    exp = 3000 if target != "CV_DAC" else 2000
    check("초기 안정화 기본값", st["plan"].get("first_settle_ms") == exp, st["plan"].get("first_settle_ms"))
    req("PUT", "/plan", dict(first_settle_ms=1000), expect=422)
    if target == "CV_DAC":                                   # 백업 전 조그 — F/W 테이블을 알아서 읽어야 한다
        j = req("POST", "/jog", dict(target="cv", delta=-1))
        check("백업 전 조그 (-1 V)", j.get("meas") is not None and abs(j["setv"] + 1) < 1e-6, j.get("setv"))
        req("POST", "/jog", dict(target="cv", volt=0))
    pc = req("POST", "/precheck", dict(user_checks=dict(wiring=True, cv=True, load=True)))
    check("사전 점검", pc["ok"], [c["key"] for c in pc["checks"] if not c["ok"]])
    b = req("POST", "/backup")
    check("백업", len(b) >= 1, {k: v["no"] for k, v in b.items()})
    return s


def finish(s, vcfg):
    tg = s["tg"]
    bi = req("POST", "/build")
    for n, inf in bi["info"].items():
        check(f"테이블 {n}", all(c["level"] != "err" for c in inf["checks"]),
              f"{inf['new_no']}p  " + ", ".join(f"{c['label']}={c['value']}" for c in inf["checks"]))
    check("대상 테이블만", list(bi["new"]) == [s["target"]], list(bi["new"]))
    sv = req("POST", "/save", dict(memo="sim"))
    check("저장·되읽기", sv["saved"] == [s["target"]], sv["saved"])
    req("POST", "/verify", dict(**{tg: vcfg}, settle_ms=0, avg_n=2, sense_ms=100))
    st = wait_job("verify")
    vs = st["verify_summary"]
    check("검증 완료", st["job"]["state"] == "done" and list(vs) == [tg], json.dumps(vs, ensure_ascii=False)[:160])
    if s["target"] == "HV_DAC":
        check("HV 출력 오차 < 0.1 V", abs(vs["hv"]["max_err"]) < 0.1, f"{vs['hv']['max_err']:+.4f}")
    if s["target"] == "HV_VS":
        check("HV 표시 오차 < 0.3 V", abs(vs["hv"]["max_disp_err"]) < 0.3, f"{vs['hv']['max_disp_err']:+.4f}")
        vp = req("GET", "/points?kind=verify")["rows"]
        check("검증 포인트 ADC raw", vp and all(p.get("raw") is not None and 0 < p["raw"] < 4095 for p in vp),
              [round(p["raw"], 1) for p in vp[:4] if p.get("raw") is not None])
    if s["target"] == "CV_DAC":
        check("CV 출력 오차 < 0.01 V", abs(vs["cv"]["max_err"]) < 0.01, f"{vs['cv']['max_err']:+.5f}")
    req("POST", "/judge", dict(verdict="pass", memo="시뮬레이터"))
    req("POST", "/estop")
    sid = req("GET", "")["session"]["id"]
    req("DELETE", "/session")
    for _ in range(10):                        # DB 기록은 writer 큐를 거친다 — 잠깐 기다림
        h = req("GET", "/history?device_id=1")["rows"]
        if any(r["id"] == sid and r["verdict"] == "pass" and r["status"] == "closed" for r in h):
            break
        time.sleep(0.3)
    check("이력 기록", any(r["id"] == sid and r["verdict"] == "pass" and r.get("target") == s["target"] for r in h))


def run_cv():
    print("\n=== CV_DAC 전체 · 자동 ===")
    s = begin("CV_DAC", "full")
    i = req("POST", "/init")
    check("선형 초기화 (CV 만)", list(i) == ["CV_DAC"] and i["CV_DAC"]["no"] == 2, list(i))
    j = req("POST", "/jog", dict(target="cv", volt=1.0))
    check("조그 CV 1 V", 0.9 < j["meas"] < 1.1, f"meas={j['meas']:.4f}")
    req("POST", "/jog", dict(target="hv", volt=10), expect=400)
    pv = req("PUT", "/plan", dict(cv=dict(start=-5, end=5, step=0.1), hv=dict(enabled=True), settle_ms=0, avg_n=2))
    check("계획 CV 101 · HV 꺼짐", pv["cv"]["count"] == 101 and not pv["hv"]["enabled"])
    req("POST", "/sweep")
    st = wait_job("sweep")
    pts = req("GET", "/points?kind=sweep")["rows"]
    check("측정 완료 (HV 안 움직임)", st["job"]["state"] == "done" and all(p["target"] == "cv" for p in pts)
          and st["out"]["hv"] == 0, f"{len(pts)} 점")
    finish(s, dict(start=-4.5, end=4.5, step=1.5))


def run_cv_step():
    print("\n=== CV_DAC 한 점씩 ===")
    s = begin("CV_DAC", "full")
    req("POST", "/init")
    req("PUT", "/plan", dict(cv=dict(start=-1, end=1, step=0.5), settle_ms=0, avg_n=2))
    req("POST", "/sweep?mode=step")

    def wait_state(want):
        for _ in range(60):
            j = req("GET", "")["session"]["job"]
            if j["state"] == want:
                return j
            time.sleep(0.2)
        raise SystemExit(f"상태 {want} 안 됨: {j}")
    j = wait_state("wait_point")
    check("첫 점 대기", j["point"]["nominal"] == -1 and j["mode"] == "step", j["point"])
    req("POST", "/job/next", expect=400)                 # 측정 전에는 next 불가
    req("POST", "/job/measure")
    j = wait_state("wait_next")
    check("측정 결과 표시", j["last"] and abs(j["last"]["meas"] + 1) < 0.1, j["last"] and j["last"]["meas"])
    req("POST", "/job/redo")
    j = wait_state("wait_point")
    check("다시 측정 → 같은 점", j["point"]["nominal"] == -1)
    req("POST", "/job/measure"); wait_state("wait_next"); req("POST", "/job/next")
    j = wait_state("wait_point")
    check("다음 점", j["point"]["nominal"] == -0.5)
    req("POST", "/job/skip")
    j = wait_state("wait_point")
    check("건너뛰기", j["point"]["nominal"] == 0)
    req("POST", "/job/auto")
    st = wait_job("sweep")
    pts = req("GET", "/points?kind=sweep")["rows"]
    check("자동으로 계속 → 완료", st["job"]["state"] == "done" and [p["nominal"] for p in pts] == [-1, 0, 0.5, 1],
          [p["nominal"] for p in pts])
    req("POST", "/estop")
    req("DELETE", "/session")


def run_hv(target, mode):
    print(f"\n=== {target} {mode} ===")
    s = begin(target, mode)
    if mode == "full":
        if target == "HV_ADC":                               # 2026-11-14: 2 점 수정 가능
            check("ADC = MCP3202 고정", s["adc"] == "mcp3202", s["adc"])
            i = req("POST", "/init", dict(adc_min=250, adc_max=2100, v_min=35, v_max=175))
            vs = i["HV_VS"]
            check("HV_ADC 2 점 초기화 (예상 ADC)", vs["x"] == [250, 2100] and vs["y"] == [35, 175], (vs["x"], vs["y"]))
            req("POST", "/init", dict(adc_min=100, adc_max=5000), expect=422)      # 4095 초과
            i = req("POST", "/init")                             # 마지막 값 유지
            check("2 점 값 유지", i["HV_VS"]["x"] == [250, 2100], i["HV_VS"]["x"])
            v = req("PUT", "/vs-init", dict(adc_min=200, adc_max=2000, v_min=30, v_max=170))
            check("2 점 저장 (200,30)·(2000,170)", v == dict(adc_min=200, adc_max=2000, v_min=30, v_max=170), v)
            g = req("GET", "/vs-init")
            check("다음 장비 기본값", (g["adc_min"], g["adc_max"], g["v_min"], g["v_max"]) == (200, 2000, 30, 170), g)
            i = req("POST", "/init")
            check("초기화 = 저장된 2 점", i["HV_VS"]["x"] == [200, 2000] and i["HV_VS"]["y"] == [30, 170], (i["HV_VS"]["x"], i["HV_VS"]["y"]))
        else:
            i = req("POST", "/init")
        check("선형 초기화 (대상만)", i[s["target"]]["no"] == 2, {k: v["no"] for k, v in i.items()})
        if target == "HV_DAC":
            check("HV_DAC 세션은 HV_VS 를 읽지 않음", "HV_VS" not in i, list(i))
        if target == "HV_DAC":
            j = req("POST", "/jog", dict(target="hv", volt=29.0))
            check("조그 29 V (출력 없음 구간)", j["meas"] < 1, f"meas={j['meas']:.3f}")
            check("조그에 HV_Vs 없음 (HV_DAC 분리)", "hv_vs" not in j and "sense_error" not in j, sorted(j))
            j = req("POST", "/jog", dict(target="hv", delta=+2))
            check("조그 +2 → 31 V", 29 < j["meas"] < 33, f"meas={j['meas']:.3f}")
            req("POST", "/range-mark", dict(target="hv", which="min", volt=30))
            pv = req("PUT", "/plan", dict(hv=dict(step=0.5), settle_ms=0, avg_n=2, sense_ms=100))
            check("101 초과 차단", pv["hv"]["error"] is not None, pv["hv"]["error"])
            req("POST", "/sweep", expect=400)
            req("POST", "/jog", dict(target="hv", volt=0))
        pv = req("PUT", "/plan", dict(hv=dict(start=30, end=200, step=2), settle_ms=0, avg_n=2, sense_ms=100))
        check("계획 HV 87", pv["hv"]["count"] == 87 and not pv["cv"]["enabled"])
    else:
        pv = req("PUT", "/plan", dict(hv=dict(start=150, end=200, step=2), settle_ms=0, avg_n=2, sense_ms=100))
        check("일부 구간 계획", pv["hv"]["count"] == 26, pv["hv"]["count"])
        req("POST", "/init", expect=409)
    req("POST", "/sweep")
    st = wait_job("sweep")
    check("측정 완료", st["job"]["state"] == "done", st["job"].get("error"))
    finish(s, dict(start=35, end=195, step=10))


def raw(path):
    r = urllib.request.Request(BASE + path)
    r.add_header("Authorization", f"Bearer {TOKEN}")
    with urllib.request.urlopen(r, timeout=30) as resp:
        return resp.read().decode("utf-8-sig")


def db_checks():
    print("\n=== 이력 · 비교 ===")
    h = req("GET", "/history?device_id=1&saved_only=true&limit=5")["rows"]
    check("이력 조회", len(h) >= 1, [(r["id"], r["mode"], r["saved_types"], r["verdict"]) for r in h[:3]])
    d = req("GET", f"/history/{h[0]['id']}")
    check("상세 — 테이블 스냅샷", {"backup", "new", "saved"} <= set(d["tables"]), list(d["tables"]))
    check("상세 — 측정점", len(d["points"]) > 0 and len(d["verify_points"]) > 0,
          f"sweep {len(d['points'])} · verify {len(d['verify_points'])} · jog {len(d['jog'])}")
    c = raw(f"/history/{h[0]['id']}/export.csv")
    check("CSV", c.startswith("kind,target") and c.count("\n") > 20, f"{c.count(chr(10))} 줄")
    ids = ",".join(r["id"] for r in h[:3])
    for t in ("HV_DAC", "HV_VS", "CV_DAC"):
        cmp_ = req("GET", f"/compare?ids={ids}&type={t}")
        sm = cmp_["summary"]
        check(f"비교 {t}", len(cmp_["series"]) == len(h[:3]),
              "  ".join(f"{x['id'][-4:]}:{x['stage']} n={x['no']} k={x['slope'] and round(x['slope'], 4)} "
                        f"max={x['max_dev'] and round(x['max_dev'], 3)}" for x in sm))
    hd = [r for r in h if r.get("target") == "HV_DAC"][:2]
    if hd:
        ids2 = ",".join(r["id"] for r in hd)
        cmp_ = req("GET", f"/compare?ids={ids2}&type=HV_DAC&base={hd[0]['id']}")
        mx = max(abs(p["dev"]) for p in cmp_["series"][0]["points"])
        check("기준 세션 대비 (자기 자신 = 0)", mx < 1e-9, mx)
        other = [r for r in h if r.get("target") == "CV_DAC"][:1]
        if other:
            req("GET", f"/compare?ids={ids2},{other[0]['id']}&type=HV_DAC&base={other[0]['id']}", expect=400)
            check("기준 세션에 테이블 없음 → 400", True)
    dv = req("GET", "/devices")["rows"]
    check("장비별 마지막 보정", any(r["device_id"] == 1 for r in dv), [(r["device_id"], r["id"]) for r in dv])


def run_verify_only(target, tg, vcfg):
    """2026-11-14: 세션 시작 → 바로 검증 (점검·백업·초기화·범위 결정 없이)"""
    print(f"\n=== {target} 검증만 ===")
    if req("GET", "")["session"]:
        req("DELETE", "/session")
    req("POST", "/session", dict(device_id=1, target=target, sn="SIM-V", mode="full"))
    req("POST", "/verify", dict(**{tg: vcfg}, settle_ms=0, first_settle_ms=2000, avg_n=2, sense_ms=100))
    st = wait_job("verify")
    vs = st["verify_summary"]
    check(f"{target} 바로 검증", st["job"]["state"] == "done" and tg in vs, st["job"].get("error"))
    req("POST", "/estop")
    req("DELETE", "/session")


if WHAT in ("cv", "both"):
    run_cv()
    run_cv_step()
    run_verify_only("CV_DAC", "cv", dict(start=-2, end=2, step=1))
if WHAT in ("hv", "both"):
    run_hv("HV_DAC", "full")
    run_hv("HV_ADC", "full")
    run_hv("HV_DAC", "partial")
    run_verify_only("HV_DAC", "hv", dict(start=40, end=160, step=40))
    run_verify_only("HV_ADC", "hv", dict(start=40, end=160, step=40))
if WHAT in ("both", "db"):
    db_checks()
print(f"\n{ok} PASS / {fail} FAIL")
sys.exit(1 if fail else 0)
