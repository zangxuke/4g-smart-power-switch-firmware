#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""v1.1 烧录后验收（两阶段）

Phase A:  setting 16 字段 / power 无 temperature / 电量累积->energyClear->归零且不复位
Phase B:  重启后再读 energyTotal 仍为 0（验证落盘）

用法:
    python tools/verify_v13.py --host <broker> --user <user> --pwd <pwd> --did <SN> --phase a
    # 跑完会提示去重启设备
    python tools/verify_v13.py --host <broker> --user <user> --pwd <pwd> --did <SN> --phase b
"""
import argparse
import json
import sys
import time

import paho.mqtt.client as mqtt

try:
    sys.stdout.reconfigure(encoding="utf-8")
except Exception:
    pass

ap = argparse.ArgumentParser()
ap.add_argument("--phase", default="a", choices=["a", "b"])
ap.add_argument("--host", default="broker.example.com", help="MQTT broker host")
ap.add_argument("--port", type=int, default=1883)
ap.add_argument("--user", default="demo_user")
ap.add_argument("--pwd", default="demo_password")
ap.add_argument("--did", default="DEMO00000001", help="deviceId / SN")
ap.add_argument("--pid", default="breaker220v", help="productId")
ARGS = ap.parse_args()

HOST, PORT, USER, PWD = ARGS.host, ARGS.port, ARGS.user, ARGS.pwd
DEV, PROD = ARGS.did, ARGS.pid
BASE = "4gswitch/%s/%s" % (PROD, DEV)

msgs = []
dup_keys = []
RESULT = {}


def dup_hook(pairs):
    seen = set()
    for k, _ in pairs:
        if k in seen:
            dup_keys.append(k)
        seen.add(k)
    return dict(pairs)


def on_connect(c, u, f, rc, p=None):
    print("[conn] rc=%s" % rc, flush=True)
    c.subscribe(BASE + "/#", qos=1)


def on_message(c, u, m):
    topic = m.topic.replace(BASE + "/", "")
    msgs.append((time.time(), topic, m.payload.decode("utf-8", "replace")))


def pub(mid, method, payload, path):
    body = {"msgId": mid, "version": "1.1", "timestamp": int(time.time() * 1000),
            "deviceId": DEV, "method": method, "payload": payload}
    c.publish(BASE + "/" + path,
              json.dumps(body, ensure_ascii=False, separators=(",", ":")), qos=1)
    print("  >>> %s %s %s" % (path, method, json.dumps(payload, ensure_ascii=False)), flush=True)


def wait_up(since, pred, timeout=15.0):
    """只在 up/ 上行里找，避免收到自己下发的 down/ 回显"""
    t0 = time.time()
    while time.time() - t0 < timeout:
        for ts, topic, text in msgs:
            if ts <= since or not topic.startswith("up/"):
                continue
            try:
                doc = json.loads(text, object_pairs_hook=dup_hook)
            except Exception:
                continue
            if pred(topic, doc):
                return topic, doc
        time.sleep(0.2)
    return None, None


def power_of(doc):
    pl = (doc or {}).get("payload") or {}
    return (pl.get("data") or {}).get("power") or pl.get("power") or {}


def ask_status(mid, timeout=15):
    t = time.time()
    pub(mid, "get", {"type": "status"}, "down/request")
    return wait_up(t, lambda tp, d: bool(power_of(d)), timeout)[1]


c = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id="wb_v13_%d" % (time.time() % 100000))
c.username_pw_set(USER, PWD)
c.on_connect = on_connect
c.on_message = on_message
c.connect(HOST, PORT, 60)
c.loop_start()
time.sleep(3)

# ---------- 上线 ----------
print("\n===== 等设备上线 =====", flush=True)
doc = None
for i in range(9):
    doc = ask_status("p0")
    if doc:
        break
    print("  无响应，再等 10s (%d/9)" % (i + 1), flush=True)
if not doc:
    print("设备未上线，退出。", flush=True)
    c.loop_stop(); c.disconnect(); sys.exit(1)
print("  在线 OK", flush=True)


if ARGS.phase == "a":
    # ---------- 1. setting ----------
    print("\n===== 1. setting 字段 =====", flush=True)
    dup_keys.clear()
    t = time.time()
    pub("p1", "get", {"type": "setting"}, "down/request")
    _, d = wait_up(t, lambda tp, x: "setting" in ((x.get("payload") or {}).get("data") or {}))
    if d:
        st = ((d.get("payload") or {}).get("data") or {}).get("setting") or {}
        print("  字段数 %d : %s" % (len(st), ", ".join(st.keys())), flush=True)
        RESULT["setting_16"] = (len(st) == 16)
        RESULT["setting_nodup"] = (len(dup_keys) == 0)
        if dup_keys:
            print("  !! 重复键 %s" % dup_keys, flush=True)
    else:
        print("  !! 无响应", flush=True)
        RESULT["setting_16"] = RESULT["setting_nodup"] = False

    # ---------- 2. power 无 temperature ----------
    print("\n===== 2. power 无 temperature =====", flush=True)
    pw = power_of(ask_status("p2"))
    print("  %s" % json.dumps(pw, ensure_ascii=False), flush=True)
    bad = [k for k in pw if "temp" in k.lower()]
    RESULT["no_temperature"] = (len(bad) == 0)
    print("  含温度字段: %s" % (bad or "无"), flush=True)

    # ---------- 3. 注入功率让电量累积 ----------
    # 电量积分只在周期上报(cx_sw_report_property)里跑，默认 60s 一次，
    # 且第一次调用只建立时间基准，所以至少要看满 2 个周期才会出第一笔电量。
    print("\n===== 3. 注入 230V/5A/1150W 并合闸，累积 140s（2 个上报周期）=====", flush=True)
    t = time.time()
    pub("p3", "control", {"type": "simPower", "voltage": 230, "current": 5, "power": 1150}, "down/property")
    tp, d = wait_up(t, lambda tp, x: ((x.get("payload") or {}).get("data") or {}).get("sim") is not None, 10)
    if d:
        print("  sim 应答: %s" % json.dumps((d.get("payload") or {}).get("data"), ensure_ascii=False), flush=True)
    t = time.time()
    pub("p4", "control", {"switch": "on"}, "down/property")
    wait_up(t, lambda tp, x: ((x.get("payload") or {}).get("data") or {}).get("switch") == "on", 10)

    e_run = 0
    for seg in range(14):
        time.sleep(10)
        pw = power_of(ask_status("p5_%d" % seg))
        e_run = pw.get("energyTotal")
        print("  +%3ds  power=%s  energyTotal=%s" % ((seg + 1) * 10, pw.get("power"), e_run), flush=True)
        if e_run is not None and float(e_run) > 0:
            break

    print("  累积后 energyTotal = %s" % e_run, flush=True)
    RESULT["energy_grew"] = (e_run is not None and float(e_run) >= 0.01)

    # ---------- 4. energyClear ----------
    print("\n===== 4. energyClear =====", flush=True)
    t = time.time()
    pub("p6", "control", {"type": "energyClear"}, "down/property")
    tp, d = wait_up(t, lambda tp, x: tp == "up/response" and (x.get("payload") or {}).get("method") == "control", 15)
    if d:
        pl = d.get("payload") or {}
        print("  %s <<< %s" % (tp, json.dumps(pl, ensure_ascii=False)[:240]), flush=True)
        RESULT["clear_ack"] = (pl.get("code") == 0 and pl.get("message") == "success")
    else:
        print("  !! 无 up/response", flush=True)
        RESULT["clear_ack"] = False

    time.sleep(2)
    pw = power_of(ask_status("p7"))
    e0 = pw.get("energyTotal")
    print("  清零后立即读 energyTotal = %s" % e0, flush=True)
    RESULT["clear_zero"] = (e0 is not None and float(e0) < 0.01)

    # ---------- 5. 停止累积后观察是否跳回旧值 ----------
    print("\n===== 5. simclear + 分闸，保持 40s 看是否跳回旧值 =====", flush=True)
    pub("p9", "control", {"type": "simPower", "clear": True}, "down/property")
    time.sleep(1)
    pub("pa", "control", {"switch": "off"}, "down/property")
    time.sleep(3)
    for left in range(40, 0, -10):
        time.sleep(10)
        print("  观察中 ... 剩 %ds" % (left - 10), flush=True)
    pw = power_of(ask_status("p8"))
    e1 = pw.get("energyTotal")
    print("  40s 后 energyTotal = %s  (开关 %s)" % (e1, pw.get("switch")), flush=True)
    RESULT["clear_stable"] = (e1 is not None and float(e1) < 0.01)

    print("\n================ Phase A 汇总 ================", flush=True)
    for k in ("setting_16", "setting_nodup", "no_temperature", "energy_grew",
              "clear_ack", "clear_zero", "clear_stable"):
        print("  %-15s %s" % (k, "PASS" if RESULT.get(k) else "FAIL"), flush=True)
    print("  下一步：给设备断电 10s 再上电（或软重启），然后跑 --phase b", flush=True)
    print("=============================================", flush=True)

else:
    # ---------- Phase B: 重启后仍为 0 ----------
    print("\n===== Phase B: 重启后 energyTotal =====", flush=True)
    pw = power_of(ask_status("q1"))
    e = pw.get("energyTotal")
    print("  %s" % json.dumps(pw, ensure_ascii=False), flush=True)
    RESULT["persist_zero"] = (e is not None and float(e) < 0.01)
    print("\n  %-15s %s   (energyTotal=%s)" % ("persist_zero",
          "PASS" if RESULT["persist_zero"] else "FAIL", e), flush=True)

c.loop_stop()
c.disconnect()
