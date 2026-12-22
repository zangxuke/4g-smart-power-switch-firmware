> **仓库说明**：本文写于联调初期，用于快速理解工程结构；文中行数、路径统计为当时数据，最新实现以 `firmware/` 源码为准。
> 原有 GNSS 追踪器模块未纳入本仓库，本仓库仅保留 4G 智能电源开关业务相关源码。服务器地址与设备号已脱敏。

---

# cx_tracker_app 代码导读

> 目的：让你在跟老板/同事讨论时，能准确说出「这个功能在哪、怎么实现、现在做到哪一步」。
> 阅读对象：不熟悉这份代码的人；也适合当交接文档。
> 代码规模：36 个 `.c` + 33 个 `.h`，约 22600 行。**真正需要读懂的是 5 个文件、约 3300 行**。

---

## 0. 一句话说清这个工程是什么

这是一份**"GPS 追踪器"起家的固件**（`cx` = 项目代号，`tracker` = 追踪器），原本做 GNSS 定位、NTRIP 差分、蓝牙、音频对讲、传感器采集；后来在这套骨架上**长出了一个"4G 断路器远程开关"的业务模块**（`cx_switch_*`）。

所以整个工程是"两层皮"：

| 层 | 内容 | 占比 |
|----|------|------|
| 原有追踪器业务 | GNSS / NTRIP / 蓝牙 / TTS 语音 / 传感器 / FOTA | ~18000 行（本产品基本不用，但会一起编译、一起跑） |
| **新增开关业务** | `cx_switch_proto.c` + `cx_switch_hal.c` + `user_mqtt.c` 改造 + 按键/串口改造 | **~3300 行（要读懂的就是这些）** |

构建方式：整个 App 编译成一个静态库 `cx_tracker_app`，通过 `demo.manifest.json` 里的 entry（`order: 600`）在系统启动时调用 `cx_app_init()` 进入。依赖只有两条：`CONFIG_QCM_MQTT_FUNC=y`、`CONFIG_QCM_VTLS_FUNC=y`。

---

## 1. 先记住这 6 个文件

| 文件 | 行数 | 一句话职责 |
|------|------|-----------|
| `core/cx_main.c` | 509 | 启动入口 `cx_app_init()`，按顺序初始化各模块、建主任务 |
| **`protocol/cx_switch_proto.c`** | **1578** | **业务核心**：MQTT 报文组装/解析、定时引擎、电量累计、配置落盘 |
| **`mqtt/user_mqtt.c`** | **1023** | **网络层**：连 broker、订阅、收消息 → 交给协议层、提供发布通道 |
| `user/cx_switch_hal.c` | 111 | **硬件层**：继电器拉 GPIO、读电参量（换硬件只改这里） |
| `core/cx_key_task.c` | 297 | 按键任务：短按本地开关、长按语音/复位 |
| `user/cx_uart_cmd.c` | 942 | 串口调试命令（`$$sw?` `$$swon` `$$swoff` `$$setproduct`） |

其余目录（`ntrip/` `sensor/` `user/cx_gps.c` `user/cx_tts.c` `fota/` `bus/`）是原追踪器的遗产，本产品暂时用不到，**先不用读**。

---

## 2. 目录地图

| 目录 | 行数 | 干什么 | 要不要读 |
|------|------|--------|---------|
| `core/` | ~2600 | 各任务线程（main / key / mqtt / netdata / nmea / ntrip / fota / ble / audio） | **读 cx_main.c、cx_key_task.c** |
| `protocol/` | ~3500 | `cx_switch_proto.c`（开关协议）+ `cx_protocol_json.c`（老追踪器 JSON 协议）+ cJSON | **读 cx_switch_proto.c** |
| `mqtt/` | 1023 | MQTT 客户端封装与业务分发 | **通读** |
| `user/` | ~5800 | 驱动封装 + 业务工具：`cx_switch_hal` `cx_gpio` `cx_uart` `cx_system`（配置结构）`cx_flash` | **读 cx_switch_hal.c、cx_system.h** |
| `lte/` | 289 | 离线数据缓存（GNSS 轨迹用，20 条） | 不读 |
| `ntrip/` | ~2100 | RTK 差分（GPS 基站数据） | 不读 |
| `sensor/` | ~1400 | BMA255 加速度计 / BMP280 气压 / AP3426 光感 | 不读 |
| `fota/` | 843 | FTP 升级（老方案） | 需要升级时再读 |
| `bus/` `tcp/` `http/` `uart/` `inc/` `config/` | ~1200 | IIC 软驱动 / TCP socket / 空目录 / 自动配置 | 不读（`config/cx_auto_config.c` 例外，里面写死了 MQTT 服务器） |

---

## 3. 启动流程（`cx_app_init()`，cx_main.c:462）

```
cx_app_init()                                  ← 系统启动后由 entry order=600 调用
  ├─ mprintf("MY CX_TRACKER_APP IS RUNNING")
  ├─ qosa_usb_init()                +1s        ← 先起 USB 虚拟串口，方便看日志
  ├─ cx_read_flash_params(&systemset)          ← 读全局配置（SN/APN/MQTT/间隔…）
  ├─ cx_switch_proto_init()        ★核心      ← 加载开关配置+定时表、初始化继电器、起定时线程
  ├─ cx_key_task_init()                        ← 按键任务
  ├─ cx_usb_detect_init()
  ├─ cx_uart_init()   cx_gpio_init()  +1s      ← 串口/GPIO（注意：cx_gpio_init 被调了两次，476 和 506）
  ├─ cx_log_boot_cause()                       ← 打印开机原因（掉电/复位/看门狗）
  ├─ cx_uart_bitrate_check()
  ├─ cx_fota_task_init()
  ├─ cx_mqtt_task_init()                       ← MQTT 任务（只建队列，不连网）
  ├─ cx_net_data_task_init()                   ← 数据上报任务
  ├─ cx_ntrip_task_init()
  ├─ cx_audio_task_init()  cx_tts_task_init()
  ├─ cx_nmea_task_init()            +5s
  ├─ SendMsg2MainForMqttStart()     ★          ← 发消息启动 MQTT（异步）
  └─ cx_main_task_init()                       ← 建主队列、GNSS 定时器、传感器定时器、创建主任务
```

**关键点**：`cx_switch_proto_init()` 排在第 4 步，早于网络初始化——因为定时任务必须**先于联网**跑起来（断网也要执行定时），这是设计上刻意的顺序。

---

## 4. 五个线程（谁在跑、跑什么）

| 任务名 | 创建位置 | 栈 | 优先级 | 循环里干什么 |
|--------|---------|-----|--------|-------------|
| `main_task` | cx_main.c:437 | 4096 | NORMAL | 阻塞等 `cx_main_queue`，处理传感器/静默检测事件；**大部分时间是闲的** |
| **`cx_sw_timer`** | cx_switch_proto.c:1570 | 4096 | 14 | **每秒 tick**：执行定时任务、延时控制、周期上报（cx_switch_proto.c:1537） |
| `cx_key_task_func` | cx_key_task.c:286 | 3072 | 100 | 等按键事件，按"按下时长"分流短按/长按 |
| `cx_mqtt_pthread` | cx_mqtt_task.c:123 | 6144 | 12 | 等 `MSG_IOT_TASK_START_MQTT` → 进入 `Mqtt_InitConnect_Start()` 的连接状态机 |
| `cx_net_data_pthread` | cx_net_data_task.c:109 | 8192 | 12 | GNSS 定时器每 `systemset.Interval` 秒发一次，触发上报/告警 |

> MQTT 收包不在这几个线程里——它是 **SDK 的事件回调**（`cx_mqtt_event_cb`），在 SDK 自己的上下文里执行，收到消息后**直接同步调用** `cx_sw_on_downlink()`。这点很重要：意味着下行处理是在 MQTT 回调上下文里跑的，不能在里面做长耗时操作（现在没做，是对的）。

---

## 5. 消息机制（这是理解全局的钥匙）

统一定义在 `core/cx_quence_msg.h`：

```c
typedef struct {
    qosa_uint32_t id;      // 消息 ID，如 MSG_IOT_TASK_SENDDATA_MQTT
    qosa_uint32_t param1;  // 参数 1
    qosa_uint32_t param2;
    qosa_uint32_t param3;
} cx_event_t;
```

- 三个独立队列：`cx_main_queue`（主）、`cx_key_queue`（按键）、`cx_mqtt_queue`（网络）、`cx_net_data_queue`（数据）。
- 每个队列对应一个阻塞在 `qosa_msgq_wait()` 的线程。
- 发消息一律用 `SendMsg2XxxForYyy()` 系列函数（`cx_quence_msg.h` 里声明了几十个），**不要在中断或别的线程里直接调业务函数**。

**为什么这么设计**：模块之间零耦合，发消息的人不需要知道谁在处理。代价是消息名巨多、可读性差——老板问"这个功能怎么触发的"，你就顺着 `SendMsg2...` 找过去。

---

## 6. 四条主链路（背下这四条，沟通就够用了）

### 6.1 远程开关（最核心）★

```
手机小程序
   ↓ HTTPS
平台 → MQTT Broker(broker.example.com:1883)
   ↓ 下发给 topic: 4gswitch/{productId}/{SN}/down/property
SDK 事件回调 cx_mqtt_event_cb()                    user_mqtt.c:373
   ↓ 读到 payload 并转成 C 字符串
cx_sw_on_downlink(topic, json, len)                 cx_switch_proto.c:1298
   ├─ 打印原始报文（联调唯一依据）
   ├─ cJSON_Parse
   ├─ 取 method 字段（没有 method 就丢弃，防止误驱动继电器）
   ├─ msgId 去重（最近 4 条）                        cx_sw_dedup_check:1274
   └─ 按 method 分发：
        ├─ "control"   → cx_sw_handle_control()      :1013
        ├─ "setTimers" → cx_sw_handle_set_timers()   :1070
        ├─ "get"       → cx_sw_handle_get()          :1193
        └─ "response"  → cx_sw_handle_server_response():1219  ← 平台回给设备的应答
```

`cx_sw_handle_control()` 里做的事：

1. 取 `payload.switch`（也认 `power` 字段），用 `cx_sw_parse_onoff()` 兼容 `"on"/"off"/true/false/1/0/“open”/“close”` 六种写法；
2. 取 `payload.delay`，>0 就记到 `s_delay_target`，由每秒 tick 到点执行；
3. 立即调 `cx_sw_switch_set(target, "remote")`：
   - 改 `cx_sw_setting.switch_on`
   - **落盘** `cx_switch_proto_save()`（断电记忆）
   - 调 `cx_sw_relay_set(on)` 真正动继电器（HAL 层）
4. 回 `response` 报文（`code=0`）；
5. 再补一条 `report` 属性上报，让 App 状态立刻刷新。

**状态回执链路**：`cx_sw_switch_set` → `cx_switch_proto_save` → `cx_sw_relay_set` → `cx_sw_send_response` → `cx_sw_publish_json` → `cx_mqtt_pub_buf`（user_mqtt.c:943）→ `qcm_mqtt_client_publish`。

### 6.2 定时任务引擎 ★（老板最可能问"断网能不能定时"）

```
cx_sw_timer_thread（每秒）                        cx_switch_proto.c:1537
  └─ cx_sw_timer_tick()                          :1485
       ├─ 时间没同步（now < 1973年）→ 直接返回，不执行  ← 防误动作
       ├─ 处理延时控制（s_delay_target）
       ├─ 遍历定时表 s_timers[0..s_timer_count]
       │    └─ cx_sw_timer_due()                 :1421
       │         ├─ enable 判断
       │         ├─ expireTime 过期判断
       │         ├─ mode=once → cx_sw_once_reached() 比较 "yyyyMMddHHmmss"
       │         ├─ mode=daily/weekly → 比较时:分
       │         ├─ last_fire_key 防同一分钟重复触发
       │         └─ weekly → tm_wday 转换成 1=周一…7=周日，比对 days[]
       ├─ 到点 → cx_sw_switch_set(action,"timer") + 上报 timerTriggered 事件 + 落盘
       └─ 最后调 cx_sw_report_periodic() 做周期上报（兼心跳）
```

- **断网照跑**：定时表存在 Flash（`./sw_proto.bin`），tick 只依赖本地 RTC，与网络无关。这是这套代码最值钱的地方。
- **定时表结构**：`cx_sw_timer_t`（cx_switch_proto.h:54），最多 `CX_SW_MAX_TIMERS = 10` 条。
- **下发入口**：`cx_sw_handle_set_timers()` 支持 `replace / add / update / delete / clear` 五种动作，成功后**主动回传完整列表**给平台对账。

### 6.3 本地按键

```
GPIO 中断 → 发 MSG_IOT_TASK_KEY_REPLAY_DOWN/UP
  └─ cx_key_task_func()                       cx_key_task.c:198
       ├─ 按下时长 ≥ 3s → 长按：播语音（AUDIO_TTS_REPLAY）
       └─ 短按        → cx_sw_local_switch()   cx_switch_proto.c:764
                            ├─ 取反当前状态
                            ├─ cx_sw_switch_set()
                            ├─ 上报 manualSwitch 事件（QoS1）
                            └─ 上报属性（QoS0）
```

按键引脚 `GPIO_REPLAY = 5`（`user/cx_gpio.h:14`）。开关业务是否接管短按，由宏 `CX_SW_LOCAL_KEY_ENABLE`（默认 1）控制。

### 6.4 上电上线流程

```
MQTT 连上（user_mqtt.c:833 CONNECT，SN 作 clientId）
  → 订阅 down/property（QoS1）+ down/request（QoS1）      :864 / :885
  → cx_sw_set_publish(cx_mqtt_pub_buf)                    :904  ← 把发布通道注入协议层
  → 状态机走到 USER_MQTT_CLINT_OK
  → SendMsg2MqttForRegisterData                            :914
       └─ MqttPubUserRegisterData()                       :994
            ├─ 上报 event: powerOn    "device boot"
            ├─ 上报 report: 当前状态
            └─ 发 request: getAll     ← 主动向平台拉配置（拉模式）
```

平台收到 `request` 后回 `response`（含 setting + timers + serverTime），设备在 `cx_sw_handle_server_response()` 里应用配置并**用 serverTime 校时**（`qosa_rtc_set_time`）。

---

## 7. 数据存在哪

### 7.1 开关业务的配置文件：`./sw_proto.bin`

结构体 `cx_sw_blob_t`（cx_switch_proto.c:59），一把梭全存：

```
magic "SWB1" + version + timer_count + product_id[24]
+ setting（cx_sw_setting_t）+ timers[CX_SW_MAX_TIMERS]（cx_sw_timer_t）
```

- 写：`cx_switch_proto_save()`（:253）—— 加锁、VFS 写、`fsync`
- 读：`cx_switch_proto_load()`（:284）—— 校验 magic/version/timer_count，任何一个不对就**恢复默认并重写**
- 什么时候写：开关动作、定时变更、平台下发配置、定时触发，都会写一次

### 7.2 两个核心结构体（记住字段，讨论时能用）

`cx_sw_setting_t`（协议层配置，cx_switch_proto.h:69）：

| 字段 | 含义 | 默认 |
|------|------|------|
| `switch_on` | 当前开关状态 | 0（关） |
| `auto_recover` | 故障后自动重合闸 | 1 |
| `report_interval` | 上报周期（秒） | 60 |
| `over_current_th` | 过流阈值 | 16.0 A |
| `over_voltage_th` | 过压阈值 | 265.0 V |
| `under_voltage_th` | 欠压阈值 | 175.0 V |
| `timezone` | 时区 | "+08:00" |
| `energy_today / energy_total / energy_day` | 当日/累计电量、跨天清零用日期 | 0 |

`cx_sw_timer_t`（定时任务，cx_switch_proto.h:54）：`id / enable / action / mode / name[33] / time_str[16] / days[7] / day_cnt / expire_ms_h&l / last_fire_key`。

> `expire_ms` 拆成高低 32 位存，是为了避开结构体对齐问题——这种细节在嵌入式里很常见，看代码时不用奇怪。

### 7.3 全局配置 `systemset`（`user/cx_system.h:39`）

一个巨型结构体（约 60 个字段），本产品用到的只有：`SN`（设备 ID + MQTT clientId）、`Interval`（上报间隔）、`mqtt_static_addr` / `wf_mqtt_ip` / `wf_mqtt_port`（是否用固定服务器）、`silent_interval`。

---

## 8. 几个设计决策（被问到"为什么这么写"时用）

| 设计 | 代码位置 | 解决什么问题 |
|------|---------|-------------|
| 全局互斥锁 `s_mutex` | :111 / :94 注释 | 上报会同时发生在 3 个上下文（MQTT 回调 / 定时线程 / 数据任务），共用 `s_pub_buf` 会互相覆盖导致平台 JSON 解析失败 |
| `msgId` 自增也在锁里 | :392 | 重复 msgId 会被平台去重丢弃，报文静默消失 |
| 周期上报节流 `s_last_report_ms` | :511 | 老的 GNSS 定时器和新的协议 tick 都会触发上报，不加节流一个周期发两份 |
| 下行按 `method` 分发，不看 topic | :1326 | topic 只用于日志；没有 method 的报文直接丢，防误动作 |
| `cx_sw_parse_onoff` 兼容 6 种写法 | :960 | 换平台对接时"指令收到了但没动作"的高发点 |
| 时间未同步不执行定时 | :1494 | RTC 还是 1970 年时，所有定时都会"到点"，一上电全部误触发 |
| 电量积分超 10 分钟不累计 | :447 | 休眠唤醒后时间跳跃，会把电量一次算成天文数字 |
| 遗嘱消息 | user_mqtt.c:750 | 设备异常掉线时，broker 代发 `commLost` 事件 |

---

## 9. ★ 现在的真实完成度（这一节是跟老板对话的底气）

这是从代码里**实际核对**出来的，不是文档承诺：

| 功能 | 代码位置 | 真实状态 |
|------|---------|---------|
| MQTT 连接 / 重连 / 订阅 | user_mqtt.c | ✅ 已实现（MQTT 3.1.1，非 TLS） |
| 远程开关（逻辑） | :1013 → :746 | ✅ 已实现，含延时、去重、回执、上报 |
| **远程开关（物理动作）** | cx_switch_hal.h:24 `CX_SW_RELAY_PIN = -1` | ⚠️ **继电器引脚没配，现在是"逻辑模式"**：状态照变、定时照跑、报文照发，但**不会真的吸合继电器** |
| 定时任务（增删改查 + 执行） | :1070 / :1485 | ✅ 已实现，最多 10 条 |
| 电量计量 | cx_switch_hal.h:38 `CX_SW_ADC_ENABLE = 0` | ⚠️ **采样默认关闭**，`cx_sw_power_read()` 返回全 0，电量永远 0.00 |
| **过流/过压/欠压保护跳闸** | 阈值能存能下发（:812-823），但**没有判定与跳闸代码** | ❌ **未实现**。`auto_recover` 字段也只是存着，没有重合闸逻辑 |
| 心跳 | `cx_sw_report_heartbeat()` :531 | ⚠️ **函数存在但没有任何调用点**，实际靠 60s 周期 `report` 兼任 |
| 断电记忆 | :253 / :284 | ✅ 已实现（开关状态 + 定时表 + 阈值 + 电量） |
| OTA | `cx_sw_fota_task.c` + `fota/cx_fota_ftp.c` | ⚠️ 有 FTP 老方案，未接入新的下发链路 |
| 恢复出厂 / 解绑 | — | ❌ 未见实现（按键长按只播语音，没有清配置） |
| 指示灯 | — | ❌ 未见实现（无 LED 状态机） |
| 串口调试命令 | cx_uart_cmd.c:877-934 | ✅ `$$sw?` / `$$swon` / `$$swoff` / `$$setproduct` 可用 |

**另外 3 个需要提前知道的对齐问题**：

1. **keepalive 1800 秒**（user_mqtt.c:736 `kalive_time = 1800`）vs 协议文档写的"90 秒无上报判离线"。断网时遗嘱消息最坏要 30 分钟才触发，平台侧看到的离线状态会严重滞后。
2. **定时上限 10 条**（`CX_SW_MAX_TIMERS = 10`）vs 协议文档写的"≥16 条"。
3. **继电器引脚复用冲突**：注释里写明 `GPIO_REPLAY = 5` 是按键输入，不能当继电器输出用，所以默认 `-1`。**这是硬件没定下来，不是代码写错**。

---

## 10. 调试手段（现场排障全靠这个）

串口（USB 虚拟串口 ACM0）发命令，都以 `$$` 开头：

| 命令 | 作用 | 返回 |
|------|------|------|
| `$$sw?` | 查询协议层状态 | `+SW:switch=on autoRecover=1 report=60s timers=2 product=breaker220v device=xxx energyToday=0 energyTotal=0` |
| `$$swon` | 本地强制合闸（等同平台下发 control） | `+SW:on` |
| `$$swoff` | 本地强制分闸 | `+SW:off` |
| `$$setproduct?` | 查 productId | `+PRODUCT:breaker220v` |
| `$$setproduct=xxx` | 改 productId，立即重建 topic 并落盘，不用重启 | `+PRODUCT:xxx` |

日志关键字（`mprintf` 输出）：

```
[sw_proto] down rx [topic] {json}     ← 收到下行原始报文
[sw_proto] downlink method=control msgId=...
[sw_proto] switch -> on (remote)
[sw_proto] timer 1 fire -> on (每晚开)
[sw_proto] cfg loaded, product=... switch=0 timers=2
[mqtt] CONNECT cid='SN' ...
```

**联调口诀**：指令没反应 → 先看有没有 `down rx`；有 `down rx` 没 `switch ->` → 看 method/字段名；有 `switch ->` 没动作 → 就是继电器引脚没配。

---

## 11. 建议的阅读顺序

**2 小时版（只为能对话）**
1. 本文第 0、3、6.1、9 节
2. `cx_switch_proto.h` 全文（131 行，接口一目了然）
3. `cx_switch_proto.c` 的 `cx_sw_on_downlink`（:1298）+ `cx_sw_handle_control`（:1013）+ `cx_sw_switch_set`（:746）

**半天版（能改代码）**
4. `cx_sw_timer_tick` / `cx_sw_timer_due`（:1485 / :1421）
5. `cx_switch_proto_save` / `load`（:253 / :284）
6. `cx_switch_hal.c` 全文（111 行）
7. `user_mqtt.c` 的 373-446（收包分发）、705-908（连接+订阅）、943-976（发布）
8. `cx_key_task.c` 的 198-223（按键短按）

**一天版（能独立开发）**
9. `cx_main.c` 全文
10. `cx_quence_msg.h` 消息表 + 各 `SendMsg2Xxx` 实现
11. `cx_system.c` / `cx_flash.c`（配置存取）
12. 串口命令 `cx_uart_cmd.c` 的 877-934

---

## 12. 老板可能问的 12 个问题 + 标准答法

| # | 问题 | 你这样答 |
|---|------|---------|
| 1 | 这套代码是干什么的？ | 一个 GPS 追踪器固件，后来在里面加了 4G 断路器开关业务。开关部分约 3300 行，其余是原追踪器的 GNSS/蓝牙/语音，本产品用不到但会一起编译。 |
| 2 | 远程开关怎么实现的？ | 手机→平台→MQTT 下发到 `down/property`，设备解析 `method=control`，改状态、存 Flash、拉继电器 GPIO，然后回 `response` 再补一条 `report`。 |
| 3 | 断网还能定时吗？ | 能。定时表存在 Flash，每秒 tick 只依赖本地 RTC，跟网络无关；联网后主动 `request getAll` 跟平台对账。 |
| 4 | 现在能真开关吗？ | 逻辑全通，但**继电器引脚还没配**（`CX_SW_RELAY_PIN = -1`），现在是"逻辑模式"——状态会变、报文会发、继电器不动。硬件定了改一个宏就行。 |
| 5 | 能看电压电流吗？ | 上报字段齐全，但**采样电路没接**（`CX_SW_ADC_ENABLE = 0`），现在上报 0。接上后只需在 `cx_sw_power_read()` 里补换算。 |
| 6 | 过流保护做了吗？ | **阈值能下发能存，但判定和跳闸代码还没写**。协议、字段、存储都就绪，缺的是一段"采样→滑动窗口判定→断闸→告警→重合闸"的逻辑。 |
| 7 | 一条设备能存几个定时？ | 现在 10 条（`CX_SW_MAX_TIMERS`），改宏可扩，Flash 空间够。 |
| 8 | 支持什么定时方式？ | 每天（daily）、按星期（weekly）、单次（once），支持增/删/改/全量替换/清空。 |
| 9 | 掉线平台多久知道？ | 这个要提前说：keepalive 设的 1800 秒，断网时遗嘱消息最坏 30 分钟才发，跟文档写的 90 秒不一致，**建议改成 60~120 秒**。 |
| 10 | 现场出问题怎么查？ | 串口发 `$$sw?` 看状态，日志看 `[sw_proto] down rx` 有没有收到指令、`switch ->` 有没有执行。 |
| 11 | 换硬件要改多少？ | 只改 `cx_switch_hal.h` 两个宏（继电器引脚、是否启用 ADC）+ `cx_switch_hal.c` 的换算系数，协议层一行不用动。 |
| 12 | 还缺什么才能出货？ | 四件事：继电器引脚定义、计量采样电路与标定、保护跳闸逻辑、OTA 与恢复出厂。按优先级排，前两项等硬件，后两项纯软件。 |

---

## 13. 建议的下一步（按依赖排序）

1. **等硬件**：继电器引脚号、采样电路方案（专用计量 IC 还是 ADC 分压）—— 这两个不定，固件只能停在"逻辑模式"。
2. **补保护逻辑**（纯软件，1~2 天）：在 `cx_sw_timer_tick()` 里加一段 `protect_check()`，用 `cx_sw_power_read()` 的值做 1 秒窗口判定，越限调 `cx_sw_switch_set(0)` + 上报事件 + 按 `auto_recover` 安排重合闸。
3. **改 keepalive**（10 分钟）：`kalive_time` 改 60~120，和"90 秒判离线"对齐。
4. **补心跳调用点**：要么在 tick 里按 30s 调 `cx_sw_report_heartbeat()`，要么明确"周期 report 即心跳"并把无用函数删掉。
5. **恢复出厂 + 指示灯**（各半天）：长按清 `sw_proto.bin` 并重启；LED 跟随 `switch_on`。

> 与产品书 `docs/4G智能电源开关_产品书.md` 的对应关系：产品书里的 F03/F05 已实现（逻辑层），F06/F07/F10/F11 是上面第 1、2 项的缺口。
