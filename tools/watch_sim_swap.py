# -*- coding: utf-8 -*-
"""插拔卡全过程监听：串口日志 + MQTT 上行，双通道打时间戳

用法:
    python watch_sim_swap.py --serial COM18 --host <broker> --user <user> --pwd <pwd> --did <SN>
"""
import argparse
import threading
import time
import sys

import serial
import paho.mqtt.client as mqtt

ap = argparse.ArgumentParser()
ap.add_argument("--serial", default="COM18", help="USB CDC log port")
ap.add_argument("--baud", type=int, default=115200)
ap.add_argument("--host", default="broker.example.com")
ap.add_argument("--port", type=int, default=1883)
ap.add_argument("--user", default="demo_user")
ap.add_argument("--pwd", default="demo_password")
ap.add_argument("--pid", default="breaker220v")
ap.add_argument("--did", default="DEMO00000001")
ap.add_argument("--duration", type=int, default=150)
ARGS = ap.parse_args()

B = "4gswitch/%s/%s" % (ARGS.pid, ARGS.did)
DURATION = ARGS.duration

try:
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
except Exception:
    pass

STOP = False
LOG = []
LOCK = threading.Lock()


def stamp():
    return time.strftime("%H:%M:%S")


def serial_reader():
    while not STOP:
        try:
            s = serial.Serial(ARGS.serial, ARGS.baud, timeout=0.2)
        except Exception:
            time.sleep(0.3)
            continue
        try:
            while not STOP:
                try:
                    d = s.read(4096)
                except Exception:
                    break
                if d:
                    for line in d.decode("utf-8", "replace").splitlines():
                        line = line.strip()
                        if not line:
                            continue
                        if ("dbg" in line or "mqtt" in line.lower() or "SIM" in line
                                or "sim]" in line or "data call" in line or "IPv4" in line
                                or "register" in line.lower() or "PDP" in line):
                            with LOCK:
                                LOG.append((stamp(), "SER", line))
        finally:
            try:
                s.close()
            except Exception:
                pass
        time.sleep(0.1)


def mqtt_reader():
    c = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2,
                    client_id="wb_pl%d" % (time.time() % 9999))
    c.username_pw_set(ARGS.user, ARGS.pwd)
    c.on_connect = lambda cl, u, f, rc, p=None: cl.subscribe(B + "/#", qos=1)

    def om(cl, u, m):
        t = m.topic.replace(B + "/", "")
        if t.startswith("up/"):
            body = m.payload.decode("utf-8", "replace")
            with LOCK:
                LOG.append((stamp(), "MQTT", "%s %s" % (t, body[:120])))

    c.on_message = om
    try:
        c.connect(ARGS.host, ARGS.port, 60)
        c.loop_start()
    except Exception as e:
        with LOCK:
            LOG.append((stamp(), "MQTT", "connect err %s" % e))
        return
    while not STOP:
        time.sleep(0.3)
    c.loop_stop()
    c.disconnect()


threading.Thread(target=serial_reader, daemon=True).start()
threading.Thread(target=mqtt_reader, daemon=True).start()

print(">>> 开始监听 %ds —— 现在请拔卡，约 20s 后插回 <<<" % DURATION, flush=True)
print("", flush=True)

emitted = 0
end = time.time() + DURATION
while time.time() < end:
    time.sleep(0.3)
    with LOCK:
        pending = LOG[emitted:]
        emitted = len(LOG)
    for ts, src, line in pending:
        print("[%s][%s] %s" % (ts, src, line[:180]), flush=True)

STOP = True
time.sleep(0.4)
print("\n=== 监听结束 ===", flush=True)
