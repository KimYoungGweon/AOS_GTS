#!/usr/bin/env python3
"""
id_util.py — GTS ESP32 보드(GFC / Main Controller Bridge) 장치 ID 확인·설정 도구

USB 시리얼(UART0, 115200)로 펌웨어의 dev_id 콘솔에 명령을 보낸다.
규격: esp32/dev_id.h

사용법
    python3 id_util.py list                       # 시리얼 포트 목록
    python3 id_util.py check  [-p PORT]           # 현재 ID 확인
    python3 id_util.py set N  [-p PORT]           # ID 를 N(1~20) 으로 설정 (보드 재부팅됨)
    python3 id_util.py reboot [-p PORT]
    python3 id_util.py wifi   [-p PORT]           # AP 목록 → 번호 선택 → 비번 입력 → 저장 (재부팅)
    python3 id_util.py wifi --ssid NAME --pass PW # 대화 없이 바로 저장
    python3 id_util.py wifi-status                # 접속 상태 / IP / RSSI
    python3 id_util.py wifi-clear                 # 저장된 WiFi 삭제 → 컴파일 기본값

-p 를 생략하면 usbserial / SLAB / CP210 / wchusb 이름의 포트를 자동으로 고른다.
"""
import argparse
import sys
import time

try:
    import serial
    from serial.tools import list_ports
except ImportError:
    sys.exit("pyserial 이 필요합니다:  pip3 install pyserial")

BAUD      = 115200
PREFIX    = "#ID "
TIMEOUT_S = 3.0      # 응답 대기
RETRY     = 3        # 명령 재전송 횟수


# ── 포트 ─────────────────────────────────────────────────────────────

def find_ports():
    return list(list_ports.comports())


def auto_port():
    keys = ("usbserial", "SLAB", "CP210", "wchusb", "ttyUSB", "ttyACM", "COM")
    cands = [p for p in find_ports() if any(k.lower() in (p.device + p.description).lower() for k in keys)]
    if len(cands) == 1:
        return cands[0].device
    if not cands:
        sys.exit("시리얼 포트를 찾지 못했습니다. -p 로 지정하세요. ('list' 로 목록 확인)")
    print("포트가 여러 개입니다. -p 로 지정하세요:")
    for p in cands:
        print(f"  {p.device:28s} {p.description}")
    sys.exit(1)


def open_port(port):
    """DTR/RTS 를 내려 둔 채로 열어 보드가 리셋되지 않게 한다."""
    ser = serial.Serial()
    ser.port = port
    ser.baudrate = BAUD
    ser.timeout = 0.1
    ser.dtr = False
    ser.rts = False
    ser.open()
    ser.reset_input_buffer()
    return ser


# ── 명령 ─────────────────────────────────────────────────────────────

def command(ser, cmd, timeout=TIMEOUT_S, retry=RETRY):
    """cmd 를 보내고 '#ID ' 로 시작하는 첫 줄을 돌려준다. 로그 줄은 버린다."""
    for attempt in range(1, retry + 1):
        ser.reset_input_buffer()
        ser.write((cmd + "\n").encode())
        ser.flush()
        deadline = time.time() + timeout
        while time.time() < deadline:
            raw = ser.readline()
            if not raw:
                continue
            line = raw.decode("utf-8", "replace").strip()
            if line.startswith(PREFIX):
                return line[len(PREFIX):]
        if attempt < retry:
            print(f"  (응답 없음, 재시도 {attempt}/{retry - 1})")
    return None


def parse_kv(s):
    """'K=V K=V ... SSID=rest of line' — SSID 는 공백 포함 가능하므로 마지막 필드로 취급."""
    out = {}
    if " SSID=" in s or s.startswith("SSID="):
        head, _, ssid = s.partition("SSID=")
        out["SSID"] = ssid
        s = head
    for tok in s.split():
        if "=" in tok:
            k, v = tok.split("=", 1)
            out[k] = v
    return out


def command_multi(ser, cmd, end_prefix, timeout=12.0):
    """cmd 를 보내고 '#ID ' 줄들을 end_prefix 로 시작하는 줄까지 모아 돌려준다 (WSCAN 용)."""
    ser.reset_input_buffer()
    ser.write((cmd + "\n").encode())
    ser.flush()
    lines = []
    deadline = time.time() + timeout
    while time.time() < deadline:
        raw = ser.readline()
        if not raw:
            continue
        line = raw.decode("utf-8", "replace").strip()
        if not line.startswith(PREFIX):
            continue
        body = line[len(PREFIX):]
        lines.append(body)
        if body.startswith(end_prefix) or body.startswith("ERR"):
            return lines
    return lines


DTYPE_NAME = {"1": "AOS (Main Controller Bridge)", "2": "GFC (Gas Flow Controller)", "3": "CONTROL"}


def show_status(kv):
    dt = kv.get("DTYPE", "?")
    print(f"  장치     : {DTYPE_NAME.get(dt, dt)}  (DTYPE={dt})")
    print(f"  ID (DID) : {kv.get('DID', '?')}")
    print(f"  MAC      : {kv.get('MAC', '?')}")
    print(f"  모델/FW  : {kv.get('MODEL', '?')} / {kv.get('FW', '?')}")


# ── 서브커맨드 ────────────────────────────────────────────────────────

def cmd_list(_):
    ports = find_ports()
    if not ports:
        print("시리얼 포트 없음")
    for p in ports:
        print(f"  {p.device:28s} {p.description}")


def cmd_check(args):
    port = args.port or auto_port()
    print(f"포트 {port}")
    with open_port(port) as ser:
        r = command(ser, "ID?")
    if r is None:
        sys.exit("응답이 없습니다. 보드 전원/케이블, 그리고 펌웨어에 dev_id 콘솔이 들어 있는지 확인하세요.")
    show_status(parse_kv(r))


def cmd_set(args):
    did = args.id
    if not 1 <= did <= 20:
        sys.exit("ID 는 1~20 범위여야 합니다.")
    port = args.port or auto_port()
    print(f"포트 {port}")
    with open_port(port) as ser:
        before = command(ser, "ID?")
        if before is None:
            sys.exit("응답이 없습니다. 보드 전원/케이블/펌웨어를 확인하세요.")
        kv = parse_kv(before)
        print("현재:")
        show_status(kv)
        if kv.get("DID") == str(did):
            print(f"이미 ID={did} 입니다. 변경하지 않습니다.")
            return
        if not args.yes:
            ans = input(f"ID 를 {kv.get('DID')} → {did} 로 바꿀까요? [y/N] ").strip().lower()
            if ans != "y":
                print("취소")
                return
        r = command(ser, f"ID={did}", retry=1)
        if r is None or not r.startswith("OK"):
            sys.exit(f"설정 실패: {r}")
        print(f"  {r}  — 보드가 재부팅됩니다...")
        time.sleep(3.0)
        after = command(ser, "ID?", timeout=4.0)
    if after is None:
        print("재부팅 후 응답이 없습니다. 'check' 로 다시 확인하세요.")
        return
    kv2 = parse_kv(after)
    print("변경 후:")
    show_status(kv2)
    if kv2.get("DID") != str(did):
        sys.exit("경고: 저장된 ID 가 기대값과 다릅니다.")
    print("완료.")


# ── WiFi ─────────────────────────────────────────────────────────────

AUTH_NAME = {"0": "OPEN", "1": "WEP", "2": "WPA", "3": "WPA2", "4": "WPA/2", "5": "WPA2-ENT",
             "6": "WPA3", "7": "WPA2/3", "8": "WAPI", "9": "OWE", "10": "WPA3-ENT", "11": "WPA3-EXT"}


def show_wifi(kv):
    print(f"  상태  : {kv.get('STATE', '?')}   (설정 출처: {kv.get('SRC', '?')})")
    print(f"  SSID  : {kv.get('SSID', '')}")
    print(f"  IP    : {kv.get('IP', '?')}   RSSI {kv.get('RSSI', '?')} dBm")


def wifi_status(ser, timeout=TIMEOUT_S):
    r = command(ser, "WIFI?", timeout=timeout)
    return parse_kv(r) if r else None


def cmd_wifi_status(args):
    port = args.port or auto_port()
    print(f"포트 {port}")
    with open_port(port) as ser:
        kv = wifi_status(ser)
    if kv is None:
        sys.exit("응답이 없습니다.")
    show_wifi(kv)


def wifi_scan(ser):
    print("AP 검색 중... (수 초)")
    lines = command_multi(ser, "WSCAN", "SCAN END")
    aps = []
    for b in lines:
        if b.startswith("ERR"):
            sys.exit(f"검색 실패: {b}")
        if b.startswith("AP "):
            kv = parse_kv(b[3:].split(" ", 1)[1])
            aps.append(kv)
    if not lines or not lines[-1].startswith("SCAN END"):
        sys.exit("검색 응답이 끝나지 않았습니다. 다시 시도하세요.")
    return aps


def wifi_apply(ser, ssid, pw):
    r = command(ser, f"WSET={ssid}|{pw}", retry=1)
    if r is None or not r.startswith("OK"):
        sys.exit(f"저장 실패: {r}")
    print(f"  {r}  — 저장됨, 보드가 재부팅됩니다. 접속 대기...")
    time.sleep(3.0)
    for i in range(10):                       # 최대 ~20초
        kv = wifi_status(ser, timeout=2.0)
        if kv and kv.get("STATE") == "CONNECTED":
            print("접속 성공:")
            show_wifi(kv)
            return
        print(f"  ... {kv.get('STATE') if kv else '응답 없음'}")
    print("20초 내에 접속되지 않았습니다. SSID/비밀번호를 확인하세요. (wifi-status 로 재확인 가능)")
    if kv:
        show_wifi(kv)


def cmd_wifi(args):
    port = args.port or auto_port()
    print(f"포트 {port}")
    with open_port(port) as ser:
        kv = wifi_status(ser)
        if kv is None:
            sys.exit("응답이 없습니다. 보드 전원/케이블/펌웨어를 확인하세요.")
        print("현재:")
        show_wifi(kv)

        if args.ssid is not None:                    # 비대화식
            wifi_apply(ser, args.ssid, args.password or "")
            return

        aps = wifi_scan(ser)
        if not aps:
            sys.exit("검색된 AP 가 없습니다.")
        print()
        print("  번호  신호     보안      SSID")
        for i, ap in enumerate(aps, 1):
            print(f"  {i:3d}  {ap.get('RSSI', '?'):>4} dBm  {AUTH_NAME.get(ap.get('AUTH', ''), ap.get('AUTH', '?')):8s}  {ap.get('SSID', '')}")
        print("    0  (목록에 없는 SSID 직접 입력)")
        while True:
            sel = input("번호 선택: ").strip()
            if sel.isdigit() and 0 <= int(sel) <= len(aps):
                break
            print("  0 ~ %d 사이 숫자를 입력하세요." % len(aps))
        if int(sel) == 0:
            ssid = input("SSID: ").strip()
            auth = "?"
        else:
            ap = aps[int(sel) - 1]
            ssid = ap.get("SSID", "")
            auth = ap.get("AUTH", "")
        if not ssid:
            sys.exit("SSID 가 비어 있습니다.")
        if auth == "0":
            pw = ""
            print("개방 AP — 비밀번호 없음")
        else:
            pw = input(f"'{ssid}' 비밀번호: ")
            if pw and len(pw) < 8:
                sys.exit("WPA 비밀번호는 8자 이상입니다.")
        print(f"SSID='{ssid}' 로 저장합니다.")
        wifi_apply(ser, ssid, pw)


def cmd_wifi_clear(args):
    port = args.port or auto_port()
    with open_port(port) as ser:
        r = command(ser, "WCLR", retry=1)
    print(r or "응답 없음")
    if r and r.startswith("OK"):
        print("저장된 WiFi 가 삭제되었습니다. 재부팅 후 펌웨어의 컴파일 기본값(wifi_secrets.h)으로 접속합니다.")


def cmd_reboot(args):
    port = args.port or auto_port()
    with open_port(port) as ser:
        r = command(ser, "REBOOT", retry=1)
    print(r or "응답 없음")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("-p", "--port", help="시리얼 포트 (생략 시 자동 탐색)")
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("list", help="시리얼 포트 목록").set_defaults(fn=cmd_list)
    sub.add_parser("check", help="현재 ID 확인").set_defaults(fn=cmd_check)
    s = sub.add_parser("set", help="ID 설정 (1~20)")
    s.add_argument("id", type=int)
    s.add_argument("-y", "--yes", action="store_true", help="확인 없이 진행")
    s.set_defaults(fn=cmd_set)
    sub.add_parser("reboot", help="보드 재부팅").set_defaults(fn=cmd_reboot)
    w = sub.add_parser("wifi", help="WiFi 설정 (AP 목록 → 번호 선택 → 비번 → 저장)")
    w.add_argument("--ssid", help="대화 없이 이 SSID 로 저장")
    w.add_argument("--pass", dest="password", help="--ssid 와 함께 쓰는 비밀번호 (개방 AP 면 생략)")
    w.set_defaults(fn=cmd_wifi)
    sub.add_parser("wifi-status", help="WiFi 접속 상태").set_defaults(fn=cmd_wifi_status)
    sub.add_parser("wifi-clear", help="저장된 WiFi 삭제").set_defaults(fn=cmd_wifi_clear)
    args = ap.parse_args()
    try:
        args.fn(args)
    except serial.SerialException as e:
        sys.exit(f"시리얼 오류: {e}")
    except KeyboardInterrupt:
        sys.exit("\n중단")


if __name__ == "__main__":
    main()
