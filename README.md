# 4G 智能电源开关固件 · 从 0 到 1 的产品交付

**4G Cat.1 Smart Power Switch Firmware — Product Definition · Protocol · Firmware · Validation**

`C` · `Quectel EG800Z-CN` · `UniRTOS OpenCPU` · `MQTT v1.1` · `HLW8032` · `Python / paho-mqtt`

---

![4G 智能电源开关产品形态](https://gcore.jsdelivr.net/gh/zangxuke/4g-smart-power-switch-firmware@main/docs/images/product-photo.png)

<p align="center"><i>产品形态：220V 单相 4G 远程控制电源开关（插座式）</i></p>

---

## 0. 三十秒读懂这个项目

这是一款 **220V 单相 4G 智能电源开关（断路器形态）** 的完整固件交付：不用 Wi-Fi、插上 SIM 卡即可联网，通过 MQTT 与物联网平台双向通信，实现远程分合闸、16 条本地定时、电压/电流/功率/电量计量、过流/过压/欠压/超功率保护与自动重合闸，以及断电记忆、上电策略、断网/拔卡自动重连。

项目由我**从 0 独立完成固件侧全部工作**：竞品与产品定义、硬件选型、协议制定与推动落地、驱动与业务编码、烧录联调、自动化验收与量产自检。硬件以 Quectel **EG800Z-CN**（Cat.1，OpenCPU 单芯片方案）搭配外购 **HLW8032** 计量模块在 EVB 上完成打样验证。

**交付结果**

| 指标 | 结果 |
|---|---|
| 应用层核心代码 | 约 **6,800 行** C（协议 / MQTT / 计量 / 硬件抽象 / 网络恢复） |
| 功能范围 | 实现 F03 开关、F05 定时、F06 计量、F07 保护、F08 心跳、F09 上电策略 |
| 平台侧联调用例 | **35 项：通过 30，失败 0，待真实负载 4，已移除 1**（记录见 `docs/fw-test-report.txt`） |
| 烧录后专项验收 | `verify_v13.py` 两阶段 **8/8 PASS**（字段、电量累积、清零、掉电落盘） |
| 可靠性验证 | 实测断链自动重连；定位并修复拔卡/插回后 SIM 状态缓存不刷新、驻网不恢复的问题 |
| 产品交付物 | 产品书（PRD + 技术方案）、MQTT 协议 v1.1、代码导读、联调记录、测试脚本 |

> **关于本仓库**：这是**应用层核心代码节选**，已脱敏（broker、账号、密码、设备 SN 均为占位符），依赖 Quectel UniRTOS CSDK，**不能脱离 SDK 独立编译**。完整工程约 3.2 GB（含厂商二进制库、工具链与历史 GNSS 追踪器业务），未纳入仓库；README 第 8 节列出了代码之外的关键工程经验。

---

## 1. 产品定义与范围

### 1.1 目标产品

| 项 | 内容 |
|---|---|
| 产品 | 4G 智能电源开关 / 远程断路器（productId：`breaker220v`） |
| 适用场景 | 商铺招牌灯、水泵/增氧机、热水器、基站/路灯等无人值守设备 |
| 主控 | Quectel EG800Z-CN，Cat.1，OpenCPU 单芯片直接跑业务，不外挂 MCU |
| 联网 | 4G Cat.1 → MQTT（QoS 1）→ 平台；`SN` 作为 clientId 与设备唯一标识 |
| 计量 | 外挂 HLW8032 电能计量模块（UART，4800-8E1，50A 穿心互感器） |
| 执行 | 单路继电器（GPIO 驱动，高电平吸合） |
| 协议 | 自研 MQTT 协议 v1.1，5 个 Topic，向后兼容 v1.0 |
| 配置存储 | Flash blob：`magic` + `version` + setting + protect + timers |

### 1.2 实际交付范围（与立项 PRD 的差异）

| 编号 | 功能 | 状态 | 说明 |
|---|---|---|---|
| F03 | 远程开关 / 延时开关 | ✅ 已实现 | 远程分合闸、延时执行、状态回执与事件 |
| F05 | 多条本地定时 | ✅ 已实现 | 16 条，支持 daily / weekly / once，断网照常执行 |
| F06 | 电能计量 | ✅ 已实现 | HLW8032 驱动、标定系数、空载死区、电量积分与落盘 |
| F07 | 保护与跳闸 | ✅ 已实现 | 过流 / 过压 / 欠压(仅告警) / 超功率，自动重合闸与锁定 |
| F08 | 上报与心跳 | ✅ 已实现 | 周期上报、轻量心跳、事件、遗嘱 `commLost` |
| F09 | 上电策略 | ✅ 已实现 | `on` / `off` / `last` + 上电延时，保护态强制分闸 |
| — | MQTT 断链重连 / 拔卡恢复 | ✅ 已实现 | 1s 链路巡检、指数退避、SIM 实时查询、cfun 重扫 |
| F04 | 本地按键 | ❌ 未实现 | 当前硬件无按键，相关指令从测试清单剔除 |
| F10 | 指示灯 | ❌ 未实现 | EVB 阶段未焊 LED，协议保留 `ledMode` 占位字段 |
| F11 | OTA 远程升级 | ❌ 未实现 | 本期范围外 |
| F14 | 弱网离线队列 | ❌ 未实现 | 断网直接丢弃，重连后只报当前值 |
| F16 | 过温保护 | ❌ 已删除 | 本板未焊 NTC，无温度采样通道；固件中字段与判定已整体删除 |

> 立项初期的完整规划（含 18 项功能、竞品拆解、硬件与协议方案）见 **[docs/product-book.md](docs/product-book.md)**；工程结构与阅读地图见 **[docs/code-guide.md](docs/code-guide.md)**。

---

## 2. 我的职责与贡献

我独立负责这款产品 **固件侧从 0 到 1 的全部环节**，并参与产品定义与硬件选型。按交付阶段拆解：

### 2.1 产品定义与竞品拆解

- 调研同形态市售 4G 智能插座（10A / 16A / 63A 三档），拆解其规格矩阵、卖点与能力缺口，形成产品定位与 SKU 规划；
- 输出完整的 **产品书**（`docs/product-book.md`）：目标用户、KPI、18 项功能清单、端-管-云架构、硬件框图、存储布局、MQTT 数据模型、协议缺口清单（22 项，明确设备端/平台端责任边界）；
- 结合 EVB 硬件条件收敛交付范围：明确砍掉按键、指示灯、OTA、弱网队列与过温保护，把有限工期集中在开关、定时、计量、保护、心跳、上电策略六条主链路上。

### 2.2 技术选型与硬件方案

- **单芯片 OpenCPU**：EG800Z-CN 直接承载业务，省掉外挂 MCU，降低 BOM、功耗与故障点；
- **专用计量 IC 而非 ADC 采样**：选用 HLW8032（UART 输出有效值/功率/脉冲），精度与 CPU 开销都优于 ADC 方案；
- 完成 EVB 与计量模块的接线、引脚复用排查、计量模块标定方法设计（`Kv` / `Ki` 反解）。

### 2.3 协议设计与落地

- 在既有平台协议规范上完成 **v1.0 → v1.1** 增量设计，保持向后兼容：
  - `setting` 新增保护使能、额定功率、重合闸次数/间隔、上电状态/延时、灯语模式；
  - `power` 上报新增 `protectState` / `tripReason` / `recoverCount`；
  - 新增 `control{type:"reset/unbind/factoryReset/energyClear"}` 与 7 类事件；
  - 新增错误码 `-8`（保护锁定）；
- 输出完整协议文档 **[docs/mqtt-protocol.md](docs/mqtt-protocol.md)** 与交互时序图。

### 2.4 固件架构与编码

- 设计并实现分层架构：**协议核心 (`cx_switch_proto`) / 网络层 (`user_mqtt`) / 硬件抽象 (`cx_switch_hal`) / 计量驱动 (`cx_meter`) / 网络恢复 (`cx_datacall`) / 任务调度 (`cx_mqtt_task`)**；
- 实现 16 条本地定时引擎、保护状态机与自动重合闸、电量积分与跨天切分、心跳补发、配置持久化与版本校验；
- 实现 MQTT 连接状态机、链路巡检、指数退避重连、遗嘱消息、发布失败计数、SIM 热插拔恢复；
- 设计调试与诊断手段：串口命令行、引脚电平采样诊断、模拟电参量注入（仅调试版本开启）。

### 2.5 联调、验证与问题闭环

- 搭建 `paho-mqtt` 自动化验收脚本（`tools/`），设计 **T01–T35 共 35 项平台侧验收用例**，全部只走 MQTT 报文；
- 完成两轮烧录后专项验收（字段数、重复键、无温度字段、电量累积、清零、落盘），8/8 通过；
- 全程定位并修复 9 类软硬件问题（见第 8 节），包括引脚复用、宏顺序裁剪、Flash 结构体错位、日志不可见、SIM 缓存不刷新等典型嵌入式问题。

---

## 3. 系统架构

### 3.1 端 · 管 · 云

```mermaid
flowchart LR
    subgraph Cloud["云平台"]
        App["手机 App / 小程序"] --> Platform["IoT 平台<br/>设备管理 / 定时 / 统计"]
    end
    Platform <-->|"MQTT over 4G"| Broker[("MQTT Broker")]

    subgraph Device["EG800Z-CN OpenCPU（单芯片）"]
        MQTT["MQTT 任务<br/>user_mqtt.c<br/>1s 链路巡检 + 重连"]
        Proto["协议核心<br/>cx_switch_proto.c<br/>控制 / 保护 / 定时 / 电量"]
        HAL["硬件抽象<br/>cx_switch_hal.c"]
        Meter["计量驱动<br/>cx_meter.c"]
        Timer["定时线程<br/>1s tick"]

        MQTT <-->|"发布回调 / 下行分发"| Proto
        Proto --> HAL
        Proto --> Meter
        Timer --> Proto
        HAL --> Relay["继电器 GPIO"]
        Meter -->|"UART1 4800-8E1"| HLW["HLW8032 计量模块<br/>电压 / 电流 / 功率 / 脉冲"]
    end

    Broker -->|"down/property<br/>down/request"| MQTT
    MQTT -->|"up/property<br/>up/event<br/>up/response"| Broker
```

### 3.2 任务与并发模型

| 任务 / 上下文 | 周期 | 职责 | 关键设计 |
|---|---|---|---|
| `cx_sw_timer` | 1 s | 定时任务判定、上电延时、延时控制、保护判定、重合闸、周期上报、心跳 | 与网络解耦，**先于联网初始化**，断网仍执行定时 |
| `cx_mqtt_pthread` | 1 s 巡检 | 消费消息队列；`cx_mqtt_link_monitor()` 做链路健康检查与重连 | 消息等待从“永久阻塞”改为 1 s 超时，避免断链后永久卡死 |
| SDK MQTT 回调 | 事件驱动 | 收下行 → `cx_sw_on_downlink()` 同步处理；连接状态回调 | 回调内不做长耗时；断链事件置标志并释放信号量 |
| 主任务 / 其他 | — | 历史追踪器遗留模块，本产品不参与业务 | 共存于同一固件，互不干扰 |

**并发要点**：上报可能同时发生在 MQTT 回调、定时线程、网络任务三个上下文，`s_pub_buf` 与 `msgId` 用互斥锁串行化；发布走无锁回调直发，避免阻塞 1 s 定时线程。

### 3.3 代码分层

| 层 | 文件 | 行数 | 职责 |
|---|---|---:|---|
| 协议核心 | `protocol/cx_switch_proto.c/.h` | 2,870 | MQTT 报文组装/解析、定时引擎、保护状态机、电量积分、配置落盘 |
| 网络层 | `mqtt/user_mqtt.c/.h` | 1,429 | 连接状态机、订阅、发布、链路巡检、退避重连、遗嘱 |
| 硬件抽象 | `user/cx_switch_hal.c/.h` | 348 | 继电器/指示灯 GPIO、电参量读取、调试注入 |
| 计量驱动 | `user/cx_meter.c/.h` | 784 | HLW8032 串口驱动、帧解析、标定、诊断 |
| 网络恢复 | `user/cx_datacall.c/.h` | 556 | PDP 拨号、SIM 实时状态、驻网判定、cfun 重扫恢复 |
| 任务调度 | `core/cx_mqtt_task.c/.h` | 152 | MQTT 任务创建、1 s 巡检循环 |
| 其他 | `cx_uart.c/.h`、`cx_auto_config.c/.h` | 698 | 日志双通道输出、默认 MQTT 配置（已脱敏） |

---

## 4. MQTT 协议一览

### 4.1 Topic 与报文信封

```
4gswitch/{productId}/{deviceId}/up/property      属性 / 心跳上报
4gswitch/{productId}/{deviceId}/up/event         事件上报
4gswitch/{productId}/{deviceId}/up/response      指令应答 / 设备请求
4gswitch/{productId}/{deviceId}/down/property    控制、定时设置
4gswitch/{productId}/{deviceId}/down/request     平台查询、服务器应答
```

统一信封：`{ msgId, version, timestamp, deviceId, method, payload }`。设备按 `msgId` 做 4 条滑动去重，同一 `msgId` 重复下发会被静默丢弃；平台侧仅需保证同一条命令不重用 `msgId`。

### 4.2 方法矩阵

| method | 方向 | 用途 |
|---|---|---|
| `get` | 下行 | 读取 `setting` / `status` / `timers` |
| `control` | 下行 | `switch`（含 `delay`）、`reset`、`unbind`、`factoryReset`、`energyClear`；调试版支持 `simPower` |
| `setTimers` | 下行 | 定时表 `replace / add / update / delete / clear`，最多 16 条 |
| `response` | 下行 | 平台对设备 `request` 的应答（如 `getAll` 回填配置） |
| `report` | 上行 | 属性上报 / 心跳 |
| `event` | 上行 | 开关、跳闸、重合闸、锁定、复位、定时触发、上下线等 |
| `response` | 上行 | `get` / `control` / `setTimers` 的应答，带 `code` + `message` |
| `request` | 上行 | 设备上线后主动向平台拉取配置 |

![MQTT 交互时序图](https://gcore.jsdelivr.net/gh/zangxuke/4g-smart-power-switch-firmware@main/docs/images/mqtt-sequence.png)

<p align="center"><i>MQTT 协议交互时序：上线、控制、定时、事件与上报</i></p>

### 4.3 报文示例

```json
// 下行：延时 10 秒合闸
{"msgId":"t05","method":"control","payload":{"switch":"on","delay":10}}

// 上行：属性上报（节选）
{"msgId":"D0000001","version":"1.1","timestamp":1794794771000,
 "deviceId":"DEMO00000001","method":"report",
 "payload":{"power":{"switch":"on","voltage":214.2,"current":0.08,"power":0,
   "frequency":50,"energyToday":0.02,"energyTotal":0.31,
   "protectState":"normal","tripReason":"none","recoverCount":0}}}
```

---

## 5. 关键实现细节

### 5.1 远程开关与延时执行

- `control{switch:"on"/"off"}` 同步驱动继电器、落盘、发送 `response`，并立即上报属性；
- `control{switch:"on","delay":N}` 使用系统 uptime 计时，不依赖 RTC 校时；到点在 1 s 定时线程执行，来源标记为 `remote-delay`；
- 保护态（`tripped` / `locked`）下所有合闸请求返回 `code=-8`，包括 `setting.switch=on` 与定时任务，避免“带故障合闸”；
- 所有开关动作携带 `source`（`remote` / `remote-delay` / `timer` / `setting` / `recover` / `reset` / `power-on`），便于事件追溯。

### 5.2 保护状态机与自动重合闸

保护判定在 1 s 节拍里运行，只有“合闸且采样有效”时才计数；采用**滑动窗口计数**避免电网波动/浪涌误跳闸：

| 保护 | 使能字段 | 判定条件 | 窗口 | 结果 |
|---|---|---|---|---|
| 过流 | `ocEnable` | `current > overCurrentThreshold` | 1 s | 跳闸 |
| 过压 | `ovEnable` | `voltage > overVoltageThreshold` | 1 s | 跳闸 |
| 超功率 | `ratedPower > 0` | `power > ratedPower × 1.1` | 2 s | 跳闸 |
| 欠压 | `uvEnable` | `voltage < underVoltageThreshold` | 5 s | **仅告警**，不跳闸 |
| 过温 | — | 无 NTC，已删除 | — | — |

状态机：`normal → tripped → （到点重合闸）→ normal`，次数用尽或 `recoverTimes=0` 进入 `locked`，需 `control{type:"reset"}` 或硬件复位解锁。

```mermaid
stateDiagram-v2
    [*] --> normal
    normal --> tripped: 过流 / 过压 / 超功率 · 连续越限达到窗口
    tripped --> normal: 到点自动重合闸 · 延时 = 第 n 次 × recoverInterval
    tripped --> locked: 次数用尽 / recoverTimes = 0
    locked --> normal: control{type:"reset"} 或本地复位
    tripped --> locked: 上电恢复且次数已用尽
    note right of tripped
        recoverCount 每小时清零
        跳闸即分闸并上报事件
    end note
    note right of locked
        所有合闸请求返回 code=-8
        上电保持分闸
    end note
```

- **第 n 次重合闸延时 = n × `recoverInterval`**，`recoverCount` 每小时（按 `timezone` 切分小时键）自动清零；
- 跳闸时先分闸、写状态、上报 `tripped`，再决定锁定或排期重合闸，保证平台看到事件时设备状态已经一致；
- 重合闸成功后把 `tripReason` 清回 `none`（事件里保留历史原因），避免“normal 却一直带着 overPower”；
- 上电自愈：若 Flash 里是 `tripped`，重启后按剩余次数继续重合闸或转 `locked`；若 `normal` 但残留旧 `tripReason`，启动时清掉。

### 5.3 16 条本地定时引擎

```json
{"id":1,"enable":true,"action":"on","mode":"weekly","time":"18:00","days":[1,2,3,4,5],"name":"工作日开灯"}
```

- **三种模式**：`daily`（每天）、`weekly`（按 `days` 选星期，1=周一…7=周日）、`once`（一次性 `yyyyMMddHHmmss`，触发后置失效标记）；
- **防重复**：每条定时记录 `last_fire_key = MMDDHHMM`，同一分钟最多触发一次；
- **时区**：所有时间判定、日电量切分、每小时重合闸计数统一按 `setting.timezone`（默认 `+08:00`）本地时间计算；RTC 未同步（早于 1973 年）时跳过定时，避免误动作；
- **断网可用**：定时任务存在 Flash，掉电不丢；到点直接驱动继电器，不依赖云端；触发后上报 `timerTriggered` 事件并带任务名；
- **容量**：配置上限 16 条，第 17 条返回 `code=-6 timer pool full`；测试覆盖 2 → 16 条 `replace` 与超限拒绝。

### 5.4 HLW8032 计量链路

**接线与串口配置**：模块 P1 三针（5V / GND / TX，只发不收）→ EVB 5V / GND / RXD2（模组 17 脚）；`UART1`，TX/RX = 18/17，功能号 func 1，**4800 bps、8 数据位、偶校验、1 停止位（8E1）**。

**24 字节帧解析**（高字节在前）：

| 字节 | 字段 | 说明 |
|---|---|---|
| [0] | State | `0x55` 正常 / `0xAA` 误差修正失效 / `0xFx` 对应路溢出 |
| [1] | `0x5A` | 固定帧头 |
| [2..4] | VP | 电压参数寄存器（出厂常数） |
| [5..7] | V | 电压寄存器 |
| [8..10] | CP | 电流参数寄存器 |
| [11..13] | C | 电流寄存器 |
| [14..16] | PP | 功率参数寄存器 |
| [17..19] | P | 功率寄存器 |
| [20] | Update | bit7 = PF 进位；bit6/5/4 = 电压/电流/功率已更新 |
| [21..22] | PF | 脉冲计数 0~65535 |
| [23] | CheckSum | [2]..[22] 之和的低 8 位 |

换算公式：

```
V = (VP / V) × Kv          I = (CP / C) × Ki          P = (PP / P) × Kv × Ki
```

- `Kv` 默认 537（由厂家示例帧反解），支持万用表实测反解标定；`Ki` 与互感器变比有关，默认 1.0 仅保证量级，需穿真实负载标定；
- 串口接收采用**流式状态机**：逐字节喂入，搜索 `State + 0x5A` 帧头，校验失败丢首字节重同步，兼容逐字节回调与粘包；
- PF 进位：跟踪 `Update.bit7` 翻转次数，累计脉冲 = 进位次数 × 65536 + PF；
- 3 秒未收到合格帧判离线（`valid=0`），保护判定自动退出、不误动作；
- **空载死区**：`current < 0.12A` 时功率/PF 归零（保留电流显示），解决未标定 Ki 时空载 0.08A 算出 209W 的噪声；PF 钳位到 `[0, 1]`；
- 实测约 **107 ms/帧**（手册标称 50 ms）；4800-8E1 下单帧约 56 ms 传输时间。

### 5.5 电量统计与持久化

- 积分公式：`kWh = P(W) × elapsed(ms) / 3600000 / 1000`，同时累加 `energyToday` 与 `energyTotal`；
- 积分条件严格：**合闸 + 采样有效 + P ≥ 1W + 时间间隔 ≤ 10 分钟**；不满足时把时间基准同步到当前时刻，防止停机/分闸期间被“补算”；
- 跨天：按 `timezone` 计算 `yyyymmdd`，日期变化时 `energyToday` 清零、`energyTotal` 继续累加；
- 时间未同步（`time < 100000000`）不做日切分，避免 1970 年把当日电量误清；
- **清零不重启**：`control{type:"energyClear"}` 只清内存并置脏标志，由协议线程下一次积分时统一落盘（实测在串口任务里直接写 Flash 会触发复位）；
- 重启后从 Flash 恢复 `energyTotal` / `energyToday`，专项验收通过。

### 5.6 上报、心跳与事件

- **周期上报**：默认 `reportInterval = 60s`，`power` 字段包含 `switch / voltage / current / power / frequency / energyToday / energyTotal / protectState / tripReason / recoverCount`；
- **心跳补发**：平台以 90 s 无上行判离线；当平台把 `reportInterval` 调大（最长 3600 s）时，协议线程每 60 s 补一条 `{heartbeat:true, online:true}` 的轻量 `report`，避免被误判离线（T25 验证：`reportInterval=300` 时 59 s 补心跳）；
- **事件**：`powerOn`、`switch`、`overCurrent`、`overVoltage`、`underVoltage`、`overPower`、`recover`、`tripLocked`、`manualReset`、`timerTriggered`、`energyClear`、`unbind`、`factoryReset`、`commLost`（LWT 遗嘱）；
- **MQTT 遗嘱**：设备异常掉线时由 broker 代发 `commLost`（critical）事件；重连上线后发 `powerOn` → 属性上报 → `request{getAll}` 拉配置。

### 5.7 上电策略与配置持久化

- **上电策略**：`on`（上电合闸）/ `off`（保持分闸）/ `last`（恢复断电前状态），支持 `powerOnDelay`（默认 8 s），避开上电浪涌；
- 保护态（`tripped` / `locked`）上电一律强制分闸，不带故障合闸；
- **存储结构**：`cx_sw_blob_t { magic, version, timer_count, product_id, bind_token, setting, protect, timers[16] }`，magic = `"SWB1"`，version = `0x0103`；
- 加载校验：magic / version / 长度任一不符即回出厂默认并重建；加载后对 `protect.state/reason`、`power_on_state`、`led_mode` 做合法性兜底，越界立即复位并落盘；
- 版本演进：v1.1 删除过温三个字段导致结构体尺寸变化，版本号从 `0x0102` 升到 `0x0103`，强制旧 blob 作废，避免布局错位（见第 8 节）。

### 5.8 断网 / 拔卡自动重连（核心可靠性设计）

**为什么原来的“连不上就永远连不上”**：旧 MQTT 任务用 `qosa_msgq_wait(..., FOREVER)` 永久阻塞，只有收到启动消息才走一次连接状态机；一旦断网或拔卡，没有任何重试入口。

改造后的机制：

1. **1 s 巡检节拍**：消息等待改为 1 s 超时，每拍调用 `cx_mqtt_link_monitor()`；
2. **已连接健康检查**（每 10 s）：`SIM 就绪` + `PDP 激活` + `PS 驻网`；连续 3 次驻网失败判掉线；发布连续失败 3 次也判掉线；
3. **断链处理**：释放客户端（补上断链回调里缺失的信号量释放，避免白等 3 s 握手），等 3 s 后从 SIM/拨号重新走完整连接状态机；
4. **指数退避**：连接失败重试间隔 5 s 起，×2 递增，上限 30 s（`CX_MQTT_RETRY_MIN/MAX_MS`）；
5. **拔卡场景**：SIM 不在位时不拨号、查询降频到 5 s 一次；卡插回后自动恢复连接，并标记 PDP 过期，重连前先停再激活，清除“假激活”；
6. **SIM 实时状态**：`qosa_sim_read_status()` 只返回缓存值，实测拔卡后缓存变 `NOT_INSERTED`，插回后十几分钟都不刷新；改为异步 `qosa_sim_get_status()` 实时查询（在飞去重 + 30 拍超时兜底），插拔检测脚恒为 `REMOVED` 不再作为唯一判据；
7. **驻网不恢复的兜底**：SIM 就绪但网络不健康持续 20 s，依次下发 `cfun0` → 下一拍 `cfun1`，强制模组重新初始化 SIM 状态机与搜网；持续故障时阈值 20s→40s→…→300s 指数退避；
8. **遗嘱与发布失败检测**：MQTT CONNECT 带 LWT；`qcm_mqtt_client_publish()` 返回失败累加计数，达到阈值主动断链重连，不等 keepalive 超时。

---

## 6. 硬件平台与接线

| 组成 | 型号 / 规格 | 说明 |
|---|---|---|
| 主控模组 | Quectel EG800Z-CN（Cat.1） | OpenCPU，UniRTOS CSDK |
| 开发板 | EG800X EVB V1.1 | 半孔焊盘，丝印 Pxx = 模组脚号 |
| 计量模块 | HLW8032 + 50A 穿心互感器 | 外购紫色/蓝色模块，UART 只发不收 |
| 计量接线 | 模块 P1 → EVB `5V / GND / RXD2` | 对应模组 17 脚；UART1 功能号 1 |
| 调试串口 | USB CDC（ACM0）+ AT 口 + 下载口 | 日志输出到 ACM0，烧录走 QDLoader |

![硬件接线与通信链路](https://gcore.jsdelivr.net/gh/zangxuke/4g-smart-power-switch-firmware@main/docs/images/hardware-wiring.png)

<p align="center"><i>硬件接线与通信链路：UART1（P17 RX / P18 TX，func 1）连接 HLW8032，模组只发不收</i></p>

**引脚复用权威表**（来自 SDK `uart_demos/uart_demo.h`）：

| UART | RX / TX 引脚 | 功能号 |
|---|---|---|
| UART0 | 38 / 39 | 1 |
| **UART1** | **17 / 18** | **1** |
| UART2 | 28 / 29 | 3 |
| UART3 | 63 / 62 | 3 |

> EVB 阶段继电器与指示灯引脚仍为 `-1`（未焊），逻辑层、协议层与保护判定均通过模拟电参量完成验证；接到底板后只需在 `cx_switch_hal.h` 填入实际引脚宏。

---

## 7. 联调与验证

### 7.1 验证方法

- **平台侧纯 MQTT 验证**：所有用例只使用 `down/property`、`down/request` 下发，接收 `up/property`、`up/event`、`up/response`，不写任何本地串口命令，保证测试路径与真实平台一致；
- **自动化脚本**：`tools/paho_shell.py`（交互式调试终端）、`tools/verify_v13.py`（烧录后两阶段验收）、`tools/watch_sim_swap.py`（插拔卡双通道监听）；
- **模拟电参量注入**：调试构建通过 `control{type:"simPower"}` 注入电压/电流/功率，验证保护与电量（量产构建 `CX_SW_SIM_ENABLE=0` 关闭）。

### 7.2 联调结果（T01–T35）

完整报文记录见 **[docs/fw-test-report.txt](docs/fw-test-report.txt)**。

| 分类 | 用例 | 结果 |
|---|---|---|
| 配置读写 | T01 读 setting（16 字段）；T06/T07 写 9 字段含小数阈值并回读 | ✅ PASS |
| 开关控制 | T02 状态上报；T03 合闸；T04 分闸；T05 延时合闸 10s（实测 10.3s） | ✅ PASS |
| 保护与重合闸 | T08 过流跳闸；T09 跳闸期拒合闸(-8)；T10–T13 重合闸×3 → 锁定；T14 复位解锁；T19 过压；T20 欠压仅告警；T22 超功率 | ✅ PASS |
| 定时任务 | T15 定时 2→16 条；T16 第 17 条满池拒绝(-6)；T24 daily 到点触发 | ✅ PASS |
| 运维 | T17 解绑保留定时表；T18 恢复出厂并重启回默认 | ✅ PASS |
| 上报与心跳 | T25 `reportInterval=300` 时 59s 补轻量心跳 | ✅ PASS |
| 上电策略 | T26 on / T27 last / T28 off（物理断电重启验证） | ✅ PASS |
| 电量 | T23 注入 2000W 电量累计（eToday、eTotal 增长） | ✅ PASS |
| 计量链路 | T29 数据流出；T30 电压稳定性（波动 <1V）；T31 空载死区（I≈0.05A，P=0） | ✅ PASS |
| 真实负载 | T32 CT 带载；T33 带载电量累计；T35 真实过流跳闸 | ⏳ 待穿真实交流负载 |
| 过温保护 | T21 | ➖ 已移除（无 NTC） |

**小计：35 项，通过 30，失败 0，待真实负载 4，已移除 1。**

> 说明：报告快照中 T34（`energyClear` 落盘）列为待测，随后由 `verify_v13.py` 专项补测并通过。

### 7.3 烧录后专项验收（`tools/verify_v13.py`）

| 阶段 | 判据 | 结果 |
|---|---|---|
| A | `get{type:"setting"}` 返回 16 字段且无重复键 | ✅ PASS |
| A | 属性上报含 `energyClear` 后的字段，无任何 `temperature` 字段 | ✅ PASS |
| A | 注入 230V/5A/1150W 并合闸，电量累积到 ≥0.01 kWh | ✅ PASS |
| A | `control{type:"energyClear"}` 返回 `code=0, message=success` | ✅ PASS |
| A | 清零后立即读 `energyTotal = 0` | ✅ PASS |
| A | 继续观察 40s 不回跳旧值 | ✅ PASS |
| B | 软重启后 `energyTotal` 仍为 0（已落盘） | ✅ PASS |

### 7.4 断链 / 拔卡恢复验证

通过串口日志 + MQTT 上行双通道监听：

- 拔卡瞬间：MQTT 收到断链事件 → 3 s 后释放客户端 → 巡检打印 `SIM not ready, waiting for card insert`，不再无效拨号；
- 插回卡后：实时状态识别到 SIM READY → 驻网恢复 → 自动走完拨号、MQTT 连接、订阅并重新上报上线；
- 网络长期不健康时：日志出现 `force cfun0 to rescan` → `restore cfun1, rescan SIM/network`，随后恢复 `sta=6 conn=1 tcp=1 sim=1 reg=1 pdp=1`。

---

## 8. 工程踩坑复盘

这些是项目中最有价值的部分：每个问题都来自真实整机联调，且症状与根因往往不在同一层。

| # | 现象 | 根因 | 修复 |
|---|---|---|---|
| 1 | 计量串口一个字节都收不到 | 端口、引脚、功能号三者不匹配：开了 UART2 却配 17/18，或只配 28/29 而模块实际接在 17 脚 | 用 `$$rxlevel` 采样引脚跳变（pin17 flip=92 有数据）定位；按 SDK PINMUX 表改为 `UART1 + 17/18 + func1`，并显式 `qosa_pin_set_func` |
| 2 | 本地 `$$meter` 有电压，MQTT 上报电压恒 0 | 宏顺序陷阱：`.c` 中 `#if CX_SW_METER_ENABLE` 早于宏定义，整段计量代码被预处理器裁掉 | 所有开关宏默认值统一定义在 `cx_switch_hal.h`，`.c` 无条件包含；烧录前用 `strings *.obj` 自检符号 |
| 3 | 空载时上报功率 209W，误触发超功率 | 未标定 Ki 时小电流下功率寄存器噪声大 | 增加 0.12A 空载死区（功率/PF 归零，保留电流）；PF 钳位 ≤1.0 |
| 4 | 电量清零后设备当场重启 | 在串口命令任务上下文里直接做 Flash 写 + fsync | 改为清内存 + 置脏标志，协议线程下一次积分时落盘 |
| 5 | 停机几分钟后电量突增 0.11 kWh | 分闸期间未前移积分时间基准，恢复瞬间按当前功率补算整段离线时间 | 不满足积分条件时同步 `s_last_energy_ms`；加 P<1W 下限与 10 分钟间隔保护 |
| 6 | 保护态上报 `normal`，但所有合闸回 `-8` | 删除过温三字段后 `cx_sw_setting_t` 变小，但 Flash 版本号没升，旧 blob 按新布局错位解析，`protect` 读到垃圾值 | 版本号 `0x0102 → 0x0103` 强制重建 + 加载后运行态合法性兜底 |
| 7 | 合闸成功一次后 `tripReason` 一直是旧值 | 重合闸/复位只改 `state` 没清 `reason`；旧固件还把 `normal + overPower` 写进 Flash | 重合闸成功、手动复位、启动 load 后三处清理 + 上电自愈 |
| 8 | 所有 `cx_uart_log` 调试日志在主机不可见 | 日志只写 NMEA 口，该口在 Windows 上未枚举；`mprintf` 写 ACM0 所以部分日志可见 | `cx_uart_log` 同时写 ACM0 与 NMEA；MQTT 任务栈从 6 KB 恢复到 10 KB |
| 9 | 拔卡后再也连不上；插回卡也没反应 | ① 插拔检测脚恒报 `REMOVED`，旧逻辑直接判“无卡”；② `qosa_sim_read_status` 是缓存，插回后长期不刷新；③ 断链回调未释放信号量，每次释放白等 3 s | 实时异步查询 SIM 状态；不再依赖插拔脚；`cfun0→cfun1` 强制重扫；补齐信号量释放 |

---

## 9. 仓库结构

```text
.
├── README.md                        # 本文件
├── firmware/
│   ├── README.md                    # 源码阅读顺序与文件说明
│   └── cx_tracker_app/              # 应用层核心源码（节选，已脱敏）
│       ├── protocol/cx_switch_proto.{c,h}
│       ├── mqtt/user_mqtt.{c,h}
│       ├── user/cx_switch_hal.{c,h}
│       ├── user/cx_meter.{c,h}
│       ├── user/cx_datacall.{c,h}
│       ├── user/cx_uart.{c,h}
│       ├── core/cx_mqtt_task.{c,h}
│       └── config/cx_auto_config.{c,h}
├── docs/
│   ├── product-book.md              # 产品书：PRD + 技术方案（v1.0 草案）
│   ├── mqtt-protocol.md             # MQTT 协议 v1.1 完整规范
│   ├── code-guide.md                # 代码导读（启动流程 / 任务 / 目录地图）
│   ├── fw-test-report.txt           # 35 项联调记录（脱敏）
│   └── images/                      # 产品图、硬件接线图、协议时序图
└── tools/
    ├── README.md
    ├── paho_shell.py                # paho 交互式调试终端
    ├── verify_v13.py                # 烧录后两阶段验收脚本
    └── watch_sim_swap.py            # 插拔卡双通道监听
```

**推荐阅读顺序**：`README.md` → `docs/product-book.md` 第 0/5/6 节 → `firmware/cx_tracker_app/protocol/cx_switch_proto.h` → `cx_switch_proto.c` → `mqtt/user_mqtt.c` → `user/cx_meter.c` → `user/cx_datacall.c`。

---

## 10. 文档索引

| 文档 | 内容 |
|---|---|
| [docs/product-book.md](docs/product-book.md) | 竞品拆解、SKU 与 KPI、18 项功能清单与方案、端-管-云架构、硬件选型、存储布局、协议数据模型、22 项协议缺口与责任划分 |
| [docs/mqtt-protocol.md](docs/mqtt-protocol.md) | Topic、信封、字段定义、`get/control/setTimers/response` 全量报文、错误码、状态机与时序 |
| [docs/code-guide.md](docs/code-guide.md) | 工程结构、启动流程、任务模型、消息机制、下行链路、设计决策记录 |
| [docs/fw-test-report.txt](docs/fw-test-report.txt) | T01–T35 完整收发报文与判定、备注与踩坑档案 |
| [tools/README.md](tools/README.md) | 测试脚本用法与参数说明 |

---

## 11. 已知限制与后续路线

- **硬件引脚待接入**：EVB 上继电器（默认 `-1`）与指示灯未焊，逻辑与协议已完整验证，接底板时填宏即可；
- **计量标定**：`Ki` 当前为 1.0（量级正确，精度依赖标定）；`T32/T33/T35` 需穿真实交流负载完成 CT 带载、电量精度与真实过流验证；
- **量产开关**：`CX_SW_SIM_ENABLE` 当前为 1（调试注入），量产构建必须置 0；
- **未实现功能**：按键、指示灯、OTA、弱网离线队列、过温保护（无 NTC）；
- **后续可做**：CT 标定与温漂、离线事件补报、差分 OTA、多 SKU（10A/16A/63A 磁保持继电器）、平台侧报表联调。

---

## 12. 说明

- 本仓库用于个人求职作品展示，代码为**应用层核心节选**，已去除与产品无关的历史 GNSS 追踪器模块及厂商 SDK；
- 所有服务器地址、账号、密码、设备 SN 已替换为占位符；截图与文档中的平台地址已脱敏；
- 产品外观图为产品形态展示；硬件连接与协议时序图为项目重绘的示意图。

如果这个项目对你有参考价值，欢迎点个 Star ⭐，也欢迎交流嵌入式与 IoT 产品开发。
