# 固件源码（应用层核心节选）

本目录是从完整工程 `qos_applications/apps/cx_tracker_app/` 中整理出的 **4G 智能电源开关业务核心源码**（约 6,800 行，含头文件与配置），路径与原工程保持一致，便于对照 [../docs/code-guide.md](../docs/code-guide.md) 阅读。

> 依赖 Quectel EG800Z-CN UniRTOS CSDK（`qosa_*` 驱动与 `qcm_mqtt_*` 中间件），**不能独立编译**。
> 与原工程相比：去掉了历史 GNSS 追踪器模块、按键/音频/蓝牙/OTA 等无关业务；`config/cx_auto_config.c` 中的 broker、账号、密码、product key 已替换为占位符。

## 文件说明

| 文件 | 说明 |
|---|---|
| `protocol/cx_switch_proto.h` | 协议常量、`setting` / `protect` / `timer` 结构体、对 MQTT 层的发布接口 |
| `protocol/cx_switch_proto.c` | 业务核心：下行分发、报文组装、16 条定时引擎、保护状态机与重合闸、电量积分、配置落盘 |
| `mqtt/user_mqtt.c` | MQTT 连接状态机、订阅/发布、LWT 遗嘱、链路巡检、断链重试、SIM 恢复调度 |
| `mqtt/user_mqtt.h` | 重连与巡检参数（节拍 1 s、退避 5–30 s、发布/驻网失败阈值 3 次等） |
| `core/cx_mqtt_task.c` | MQTT 任务：1 s 超时等待消息队列 + 调用链路巡检；任务栈 10 KB |
| `user/cx_switch_hal.c` | 硬件抽象：继电器/指示灯 GPIO、电参量读取、调试用模拟注入 |
| `user/cx_meter.c` | HLW8032 驱动：UART1 4800-8E1、24 字节流式解析、Kv/Ki 标定、空载死区、诊断探测 |
| `user/cx_datacall.c` | PDP 拨号、SIM 就绪判定（实时状态查询）、驻网判定、`cfun0→cfun1` 重扫恢复 |
| `user/cx_uart.c` | 日志输出双通道（ACM0 + NMEA），保证调试日志在主机可见 |
| `config/cx_auto_config.c` | 默认 MQTT 配置（占位符，实际地址在私有环境配置） |

## 阅读顺序

1. `protocol/cx_switch_proto.h` —— 先看常量、结构体与对外接口；
2. `protocol/cx_switch_proto.c` —— 按「配置加载 → 上行上报 → 电量 → 保护 → 下行解析 → 定时线程 → init」顺序读；
3. `mqtt/user_mqtt.c` —— 重点看 `cx_mqtt_link_monitor()`、`Mqtt_InitConnect_Start()` 与事件回调；
4. `user/cx_meter.c`、`user/cx_datacall.c` —— 两个最容易出整机问题的驱动/网络模块；
5. `user/cx_switch_hal.c`、`core/cx_mqtt_task.c`。
