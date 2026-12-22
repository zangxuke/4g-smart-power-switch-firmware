#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
paho 交互式调试终端 —— 手动发 JSON 指令、看设备回复。

用法：
  python tools/paho_shell.py --host <broker> --user <user> --pwd <pwd> --did <SN>
  python tools/paho_shell.py --host test.mosquitto.org --port 1883 --user "" --pwd ""

启动后自动订阅 4gswitch/{pid}/{did}/#，所有上行（report/event/response）实时打印。
在提示符下输入：

  快捷命令
    status        触发一次属性上报  get{type:status}
    setting       读配置            get{type:setting}
    on / off      开关合闸/分闸     control{switch}
    sim 230,5       注入模拟电压电流  control{simPower}（CX_SW_SIM_ENABLE=1 时有效）
    simclear      清除模拟注入
    reset         复位解锁          control{type:reset}
    unbind        解绑              control{type:unbind}
    factory       恢复出厂（会重启设备）
    q             退出

  通用方式
    control {"switch":"on"}              -> 发 down/property
    get     {"type":"setting"}           -> 发 down/request
    setTimers {"action":"add",...}       -> 发 down/property
    raw <后缀> <完整JSON>                -> 原样发布，如 raw up/event {...}（测试平台侧）
    rawn <后缀> <JSON>                   -> 同 raw 但自动包 msgId 信封

任何不以快捷命令开头、也不带命令动词的纯 JSON（如 {"switch":"on"}），
默认按 control 发到 down/property。
"""

import argparse
import json
import sys
import threading
import time

import paho.mqtt.client as mqtt

try:
    sys.stdout.reconfigure(encoding="utf-8")
except Exception:
    pass

ap = argparse.ArgumentParser()
ap.add_argument("--host", default="broker.example.com")
ap.add_argument("--port", type=int, default=1883)
ap.add_argument("--user", default="demo_user")
ap.add_argument("--pwd", default="demo_password")
ap.add_argument("--pid", default="breaker220v")
ap.add_argument("--did", default="DEMO00000001")
ap.add_argument("--ver", default="1.1")
ARGS = ap.parse_args()

BASE = "4gswitch/%s/%s" % (ARGS.pid, ARGS.did)
SEQ = 0
lock = threading.Lock()


def next_id():
    global SEQ
    SEQ += 1
    return "sh%04d" % SEQ


def envelope(method, payload):
    return {
        "msgId": next_id(),
        "version": ARGS.ver,
        "timestamp": int(time.time() * 1000),
        "deviceId": ARGS.did,
        "method": method,
        "payload": payload,
    }


def on_connect(c, u, f, rc, p=None):
    print("== 已连接 %s:%d  rc=%s" % (ARGS.host, ARGS.port, rc))
    c.subscribe(BASE + "/#", qos=1)
    print("== 订阅 %s/#  （等待设备上行，60 秒周期 report）" % BASE)


def on_disconnect(c, u, f, rc, p=None):
    print("== 连接断开 rc=%s" % rc)


def on_message(c, u, m):
    body = m.payload.decode("utf-8", "replace")
    suffix = m.topic.replace(BASE + "/", "")
    stamp = time.strftime("%H:%M:%S")
    with lock:
        print("\n[%s] <<< %s" % (stamp, suffix))
        try:
            print(json.dumps(json.loads(body), ensure_ascii=False, indent=2))
        except Exception:
            print(body)
        prompt()


def prompt():
    sys.stdout.write("> ")
    sys.stdout.flush()


def publish(c, suffix, obj, qos=1):
    body = obj if isinstance(obj, str) else json.dumps(obj, ensure_ascii=False)
    c.publish(BASE + "/" + suffix, body, qos=qos)
    with lock:
        print("[%s] >>> %s | %s" % (time.strftime("%H:%M:%S"), suffix, body[:400]))
        prompt()


def send_method(c, method, payload, suffix="down/property"):
    publish(c, suffix, envelope(method, payload))


def handle(c, line):
    line = line.strip()
    if not line:
        return
    low = line.lower()

    # 快捷命令
    if low in ("q", "quit", "exit"):
        raise KeyboardInterrupt
    if low == "status":
        send_method(c, "get", {"type": "status"}, "down/request")
        return
    if low == "setting":
        send_method(c, "get", {"type": "setting"}, "down/request")
        return
    if low in ("on", "off"):
        send_method(c, "control", {"switch": low})
        return
    if low == "simclear":
        send_method(c, "control", {"type": "simPower", "clear": True})
        return
    if low.startswith("sim "):
        parts = [p.strip() for p in line[4:].split(",") if p.strip()]
        p = {"type": "simPower"}
        for k, v in zip(("voltage", "current", "power"), parts):
            try:
                p[k] = float(v) if "." in v else int(v)
            except ValueError:
                pass
        send_method(c, "control", p)
        return
    if low == "reset":
        send_method(c, "control", {"type": "reset"})
        return
    if low == "unbind":
        send_method(c, "control", {"type": "unbind"})
        return
    if low in ("factory", "factoryreset"):
        send_method(c, "control", {"type": "factoryReset"})
        return

    # raw 原样发布
    if low.startswith("raw "):
        rest = line[4:].strip()
        sfx, _, body = rest.partition(" ")
        sfx, body = sfx.strip(), body.strip()
        if not sfx or not body:
            print("!! 用法: raw <后缀> <JSON>")
            prompt()
            return
        publish(c, sfx, body)
        return
    if low.startswith("rawn "):
        rest = line[5:].strip()
        sfx, _, body = rest.partition(" ")
        sfx, body = sfx.strip(), body.strip()
        try:
            payload = json.loads(body)
        except Exception as e:
            print("!! JSON 解析失败: %s" % e)
            prompt()
            return
        if "method" not in payload:
            payload["method"] = "control"
        send_method(c, payload.pop("method"), payload.pop("payload", payload), sfx or "down/property")
        return

    # method <JSON>  /  JSON
    for verb, sfx in (("control", "down/property"),
                      ("get", "down/request"),
                      ("settimers", "down/property"),
                      ("response", "down/request")):
        if low.startswith(verb + " "):
            try:
                payload = json.loads(line[len(verb):].strip())
            except Exception as e:
                print("!! JSON 解析失败: %s" % e)
                prompt()
                return
            send_method(c, verb, payload, sfx)
            return

    # 纯 JSON 默认按 control 发
    if line.startswith("{"):
        try:
            payload = json.loads(line)
        except Exception as e:
            print("!! JSON 解析失败: %s" % e)
            prompt()
            return
        send_method(c, "control", payload)
        return

    print("!! 不认识的命令，输入 help 看用法")
    prompt()


c = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2,
                client_id="wb_shell_%d" % (time.time() % 100000))
c.on_connect = on_connect
c.on_disconnect = on_disconnect
c.on_message = on_message
if ARGS.user:
    c.username_pw_set(ARGS.user, ARGS.pwd or None)

print("连接 %s:%d ..." % (ARGS.host, ARGS.port))
c.connect(ARGS.host, ARGS.port, 60)
c.loop_start()
time.sleep(1.5)
prompt()

try:
    while True:
        line = input()
        handle(c, line)
except (KeyboardInterrupt, EOFError):
    if isinstance(sys.exc_info()[1], EOFError):
        print("\n输入结束，等待回复 3 秒...")
        time.sleep(3)
    print("\n退出")
finally:
    c.loop_stop()
    c.disconnect()
