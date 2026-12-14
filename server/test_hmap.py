#!/usr/bin/env python3
"""heatmap 측정 (Sample) 통합 시험 — aos_sim.py 와 DB 가 켜진 서버로.  ⚠ 실제 장비에 쓰지 말 것

    AOS_SIM_HMAP_S=0.5 AOS_SIM_HMAP_DROP=0.3 python3 aos_sim.py 127.0.0.1 1 6500
    python3 test_hmap.py [host] [token]
"""
import json
import sys
import time
import urllib.error
import urllib.request

HOST = sys.argv[1] if len(sys.argv) > 1 else "localhost"
TOKEN = sys.argv[2] if len(sys.argv) > 2 else "t"
BASE = f"http://{HOST}:8081/api"
ok = fail = 0
SETS = [dict(hv=100 + 10 * i, frq=200 + 50 * i, duty=55, lff=100) for i in range(8)]


def req(method, path, body=None, expect=200):
    data = json.dumps(body).encode() if body is not None else None
    r = urllib.request.Request(BASE + path, data=data, method=method)
    r.add_header("Authorization", f"Bearer {TOKEN}")
    if data:
        r.add_header("Content-Type", "application/json")
    try:
        with urllib.request.urlopen(r, timeout=30) as resp:
            code, out = resp.status, json.loads(resp.read() or b"null")
    except urllib.error.HTTPError as e:
        code, out = e.code, json.loads(e.read() or b"null")
    if code != expect:
        check(f"{method} {path} → {code}", False, out)
    return out


def check(name, cond, info=""):
    global ok, fail
    if cond:
        ok += 1
        print(f"PASS  {name}  {info}")
    else:
        fail += 1
        print(f"FAIL  {name}  {info}")


def wait_run(rid, cond, sec=40):
    t0 = time.time()
    while time.time() - t0 < sec:
        r = req("GET", f"/runs/{rid}")
        if cond(r):
            return r
        time.sleep(0.5)
    return r


# 남은 run 정리
for x in req("GET", "/runs?device_id=1&limit=20")["rows"]:
    if x["status"] in ("running", "paused"):
        req("POST", f"/runs/{x['run_id']}/abort", {})
time.sleep(1)
st = req("GET", "/aos/1/hmap")
check("장비 상태 조회", st["status"]["state_name"] in ("idle", "done", "aborted"), st["status"]["state_name"])

# 1) 끝까지
r = req("POST", "/runs", dict(device_id=1, kind="gas", mode="fast", label="sim-hmap", param_sets=SETS))
check("Sample 시작", r.get("device_command") == "started" and r["status"] == "running", r.get("device_command"))
rid = r["run_id"]
pr = req("POST", "/aos/1/params", dict(hv=80), expect=409)
check("측정 중 웹 파라미터 변경 거부", "측정" in json.dumps(pr, ensure_ascii=False), pr)
done = wait_run(rid, lambda x: x["status"] != "running")
check("8장 수신 후 자동 완료", done["status"] == "done" and done["received_heatmaps"] == 8,
      f"{done['status']} {done['received_heatmaps']}/{done['expected_heatmaps']}")
hm = req("GET", f"/runs/{rid}/heatmaps")
check("heatmap 조회 (fast · param_no)", len(hm["heatmaps"]) == 8 and hm["heatmaps"][0]["param_no"] == 1,
      [h["param_no"] for h in hm["heatmaps"]])
h0 = hm["heatmaps"][0]
check("조건값 = 샘플 세트", abs(h0["hv"] - 100) < 1e-3 and abs(h0["frq"] - 200) < 1e-3, (h0["hv"], h0["frq"]))

# 2) 일시정지 → 재개 → 완료
r = req("POST", "/runs", dict(device_id=1, kind="gas", mode="fast", label="sim-pause", param_sets=SETS))
rid = r["run_id"]
wait_run(rid, lambda x: x["received_heatmaps"] >= 2)
p = req("POST", f"/runs/{rid}/pause", {})
check("일시정지", p["status"] == "paused", p["status"])
time.sleep(2.5)
st = req("GET", "/aos/1/hmap")["status"]
check("장비도 일시정지", st["state_name"] == "paused", st)
n_paused = req("GET", f"/runs/{rid}")["received_heatmaps"]
time.sleep(1.5)
check("일시정지 중 추가 수신 없음", req("GET", f"/runs/{rid}")["received_heatmaps"] == n_paused, n_paused)
req("POST", f"/runs/{rid}/resume", {})
done = wait_run(rid, lambda x: x["status"] != "running")
check("재개 후 완료", done["status"] == "done" and done["received_heatmaps"] == 8,
      f"{done['status']} {done['received_heatmaps']}")

# 3) 중단
r = req("POST", "/runs", dict(device_id=1, kind="gas", mode="fast", label="sim-abort", param_sets=SETS))
rid = r["run_id"]
wait_run(rid, lambda x: x["received_heatmaps"] >= 1)
a = req("POST", f"/runs/{rid}/abort", {"reason": "시험"})
check("중단", a["status"] == "aborted", a["status"])
time.sleep(2.5)
st = req("GET", "/aos/1/hmap")["status"]
check("장비도 중단", st["state_name"] == "aborted", st["state_name"])

# 4) 장비가 이미 측정 중이면 거부
r = req("POST", "/runs", dict(device_id=1, kind="gas", mode="fast", label="sim-busy", param_sets=SETS))
rid = r["run_id"]
r2 = req("POST", "/runs", dict(device_id=1, kind="gas", mode="fast", param_sets=SETS), expect=409)
check("같은 AOS 동시 시작 거부", "진행" in json.dumps(r2, ensure_ascii=False), r2)
req("POST", f"/runs/{rid}/finish", {})
time.sleep(2)
v = req("GET", "/aos/1/hmap")["status"]
check("종료(저장) → 장비 멈춤", v["state_name"] in ("aborted", "done"), v["state_name"])
f = req("GET", f"/runs/{rid}")
check("종료(저장) run 은 done", f["status"] == "done", f"{f['status']} {f['received_heatmaps']}")

print(f"\n{ok} PASS / {fail} FAIL")
sys.exit(1 if fail else 0)
