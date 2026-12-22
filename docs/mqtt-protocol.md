> **仓库说明**：这是与平台侧约定的 MQTT 协议 v1.1 完整规范。当前硬件未焊 NTC，过温保护相关字段/事件在固件中已删除未实现；
> 其余字段与命令均已落地，联调记录见 [fw-test-report.txt](fw-test-report.txt)。报文中的 broker、账号、设备号示例已脱敏。

---

# 断路器 4G 远程控制开关 — MQTT 通信协议

> 适用产品：断路器 4G 远程控制开关 220V 手机智能无线遥控招牌灯定时器
> 传输方式：MQTT over 4G（LTE Cat.1 / EC600 等）
> 数据格式：**JSON / UTF-8**
> 版本：v1.1

## 修订记录

| 版本 | 日期 | 说明 |
|------|------|------|
| v1.0 | 2026-11-13 | 首版：Topic 规划、信封结构、report/event/control/setTimers/request/response/get |
| v1.1 | 2026-11-13 | 新增 5 项能力：保护与跳闸（F07）、上电状态与断电记忆（F09）、指示灯模式（F10）、恢复出厂/解绑（F15）、过温保护（F16）。**全部为新增可选字段与子类型，1.0 报文结构不变，服务端缺省取默认值即可兼容** |

---

## 1. 设计目标

- 支持 **单设备 ↔ 平台** 双向通信（发布 + 订阅）
- 支持 **多条定时任务**（增 / 删 / 改 / 查 / 清空）
- 支持 **实时开关控制** 与 **状态上报**（开关、电压、电流、功率、电量）
- 支持 **设备主动向服务器请求**当前配置 / 定时列表（拉模式）
- **v1.1 新增**：保护与跳闸（可配阈值、窗口判定、自动重合闸、锁定与复位）、过温保护
- **v1.1 新增**：上电状态（开/关/记忆）、指示灯模式、恢复出厂与解绑
- 弱网容忍：QoS1 + 消息去重（`msgId` + `timestamp`）

---

## 2. 主题（Topic）规划

采用 **三元组 + 功能点** 的层级结构：

```
前缀 / 产品ID / 设备ID / 功能点
```

| 方向 | Topic | 说明 |
|------|-------|------|
| 设备 → 服务器（上行）| `4gswitch/{productId}/{deviceId}/up/property` | 属性上报（状态、电量等） |
| 设备 → 服务器（上行）| `4gswitch/{productId}/{deviceId}/up/event` | 事件上报（告警、按键等） |
| 设备 → 服务器（上行）| `4gswitch/{productId}/{deviceId}/up/response` | 对下行指令的**应答**、设备主动**请求**（`request`）、设备主动上报完整数据（`response`） |
| 服务器 → 设备（下行）| `4gswitch/{productId}/{deviceId}/down/property` | 控制指令（`control`、`setTimers`） |
| 服务器 → 设备（下行）| `4gswitch/{productId}/{deviceId}/down/request` | 平台下发的**请求**（`get`）、对设备 `request` 的**应答**（`response`） |

> **主题约定（服务端对接要点）**：
> - 设备所有上行（`report`/`event`/`response`/`request`）统一发往 `up/*`，其中 `request`（设备主动拉取）复用 `up/response` 主题。
> - 服务器所有下行统一发往 `down/*`：指令类（`control`/`setTimers`）走 `down/property`，请求与应答（`get`/`response`）走 `down/request`。
> - 服务端订阅 `4gswitch/+/+/up/+` 即可接收全部上行；`method` 字段用于区分报文类型。

> 示例：`4gswitch/breaker220v/DEV2024010001/up/property`

**Topic 参数说明：**
- `productId`：产品型号标识（如 `breaker220v`）
- `deviceId`：设备唯一序列号（SN / IMEI 后 12 位）

---

## 3. 通用消息结构

每条消息统一外层信封，便于路由、去重、追踪：

```json
{
  "msgId": "a1b2c3d4e5f6",
  "version": "1.0",
  "timestamp": 1719225600000,
  "deviceId": "DEV2024010001",
  "method": "report",
  "payload": { "...": "..." }
}
```

| 字段 | 类型 | 必填 | 说明 |
|------|------|------|------|
| `msgId` | string | ✅ | 消息唯一 ID（设备本地递增 / UUID 前 12 位），用于去重 |
| `version` | string | ✅ | 协议版本，当前 `1.1`（兼容 `1.0`：v1.1 新增字段均为可选，缺失时按默认值处理） |
| `timestamp` | long | ✅ | 设备 Unix 毫秒时间戳 |
| `deviceId` | string | ✅ | 设备唯一 ID |
| `method` | string | ✅ | 方法名，见下表 |
| `payload` | object | ✅ | 业务数据 |

### method 一览

| method | 方向 | 含义 |
|--------|------|------|
| `report` | 上行 | 设备**主动上报**属性（开关、电量、电压电流等），兼作心跳 |
| `event` | 上行 | 设备**主动上报**事件（告警、过流、按键、上电等） |
| `control` | 下行 | 平台**控制**设备（开关、故障复位、解绑、恢复出厂；参数配置走 `setting`） |
| `setTimers` | 下行 | 平台**设置/更新**多条定时任务 |
| `request` | 上行 | 设备**主动向服务器请求**信息（拉模式），发往 `up/response` 主题 |
| `response` | 上行 / 下行 | **上行**：对下行指令的**应答**（含 `code`/`message`）；**下行**：服务器对设备 `request` 的**应答**（经 `down/request` 下发） |
| `get` | 下行 | 平台要求设备**上报**某项信息 |

---

## 4. 详细报文示例

### 4.1 上行 — 属性上报 `report`（周期 / 变化时）

设备定时（如每 60s）或状态变化时上报：

```json
{
  "msgId": "000001A",
  "version": "1.0",
  "timestamp": 1719225600000,
  "deviceId": "DEV2024010001",
  "method": "report",
  "payload": {
    "power": {
      "switch": "on",
      "voltage": 225.6,
      "current": 1.23,
      "power": 277.5,
      "frequency": 50.0,
      "energyToday": 0.85,
      "energyTotal": 1234.56,
      "temperature": 41.2,
      "protectState": "normal",
      "tripReason": "none",
      "recoverCount": 0
    },
    "signal": {
      "rssi": -72,
      "csq": 21,
      "cellId": 22629331,
      "iccid": "8986112123000000000"
    },
    "device": {
      "ip": "10.10.10.20",
      "online": true
    }
  }
}
```

**payload 字段说明：**

| 字段 | 类型 | 说明 |
|------|------|------|
| `power.switch` | string | 继电器**实际**合分状态 `on` / `off`。跳闸后本字段为 `off`，是否跳闸看 `power.protectState` |
| `power.voltage` | double | 电压 V |
| `power.current` | double | 电流 A |
| `power.power` | double | 有功功率 W |
| `power.frequency` | double | 频率 Hz |
| `power.energyToday` | double | 当日用电量 kWh |
| `power.energyTotal` | double | 累计用电量 kWh |
| `power.temperature` | double | **v1.1 新增**。壳内温度 ℃，范围 -40~125；未接温度传感器时字段省略（不是 0） |
| `power.protectState` | string | **v1.1 新增**。保护状态：`normal` 正常 / `tripped` 已跳闸（处于重合闸窗口）/ `locked` 已锁定，需人工复位 |
| `power.tripReason` | string | **v1.1 新增**。最近一次跳闸原因：`overCurrent` / `overVoltage` / `underVoltage` / `overTemp` / `overPower` / `manual` / `none` |
| `power.recoverCount` | int | **v1.1 新增**。本小时内已自动重合闸次数，用于服务端对账 |
| `signal.rssi` | int | 4G 信号强度 dBm |
| `signal.csq` | int | CSQ（0-31） |
| `signal.cellId` | long | 小区 ID |
| `signal.iccid` | string | SIM ICCID |

---

### 4.2 上行 — 事件上报 `event`

```json
{
  "msgId": "000001B",
  "version": "1.0",
  "timestamp": 1719225700000,
  "deviceId": "DEV2024010001",
  "method": "event",
  "payload": {
    "type": "overCurrent",
    "level": "warning",
    "description": "电流超过阈值 16A",
    "current": 16.8,
    "extra": {}
  }
}
```

**事件 type 枚举：**

| type | 说明 |
|------|------|
| `powerOn` | 设备上电 / 复位 |
| `powerOff` | 断电 |
| `overCurrent` | 过流 |
| `overVoltage` | 过压 |
| `underVoltage` | 欠压 |
| `overTemp` | 过温 |
| `overPower` | **v1.1 新增**。超功率（`power > ratedPower × 1.1`），主要用于 63A 大功率场景 |
| `manualSwitch` | 本地按键操作 |
| `timerTriggered` | 定时任务触发 |
| `commLost` | 通信丢失 |
| `recover` | **v1.1 新增**。自动重合闸动作完成，`extra.recoverCount` 为本次是第几次 |
| `tripLocked` | **v1.1 新增**。重合闸次数用尽进入锁定，需 `control{type:"reset"}` 或本地按键复位 |
| `manualReset` | **v1.1 新增**。故障锁定已复位（远程或本地） |
| `factoryReset` | **v1.1 新增**。恢复出厂已执行（设备随后重启） |
| `unbind` | **v1.1 新增**。解绑已执行，绑定 token 已清除 |

**v1.1 事件报文示例（跳闸 → 锁定）：**

```json
{
  "msgId": "000001B1",
  "version": "1.1",
  "timestamp": 1719225700000,
  "deviceId": "DEV2024010001",
  "method": "event",
  "payload": {
    "type": "overCurrent",
    "level": "critical",
    "description": "电流 16.8A 超过阈值 16.0A，已跳闸",
    "current": 16.8,
    "extra": {
      "tripReason": "overCurrent",
      "threshold": 16.0,
      "window": 1
    }
  }
}
```

> 事件附加信息统一放 `extra`，不新增顶层字段，保证 1.0 解析器不受影响。

---

### 4.3 下行 — 控制指令 `control`（开关 / 复位 / 解绑 / 恢复出厂）

```json
{
  "msgId": "REQ000001",
  "version": "1.0",
  "timestamp": 1719225800000,
  "deviceId": "DEV2024010001",
  "method": "control",
  "payload": {
    "type": "switch",
    "switch": "off",
    "delay": 0
  }
}
```

| 字段 | 必填 | 说明 |
|------|------|------|
| `type` | ❌ | **v1.1 新增**。控制子类型，缺省为 `switch`（保持 1.0 行为）。取值：`switch` / `reset` / `unbind` / `factoryReset` |
| `switch` | `type=switch` 时必填 | `on` / `off` |
| `delay` | ❌ | 延迟执行秒数（0 = 立即） |

**`payload.type` 子类型一览：**

| type | 作用 | 需要的附加字段 | 设备行为 |
|------|------|---------------|---------|
| `switch`（缺省） | 远程合分闸 | `switch`、`delay` | 驱动继电器（或挂延时任务），回执后立即 `report` |
| `reset` | 手动复位保护锁定 | 无 | 清除 `protectState=locked` → `normal`，设备保持分闸，上报 `event:manualReset` |
| `unbind` | 解绑当前用户 | 无 | 清除绑定 token，**保留**定时表与阈值配置，上报 `event:unbind` |
| `factoryReset` | 恢复出厂 | 无 | 清定时表、清阈值、清绑定 token → 重启 → 重启后上报 `event:powerOn` + `request:getAll` |

> 服务端注意：`reset` / `unbind` / `factoryReset` 都是**幂等**的，重复下发不会产生额外副作用。
> 处于 `locked` 状态时收到 `type=switch, switch=on`，设备返回 `code=-8`，必须先 `reset`。

设备应答（`up/response`）：

```json
{
  "msgId": "000001C",
  "version": "1.0",
  "timestamp": 1719225800100,
  "deviceId": "DEV2024010001",
  "method": "response",
  "payload": {
    "reqMsgId": "REQ000001",
    "method": "control",
    "code": 0,
    "message": "success",
    "data": {
      "switch": "off"
    }
  }
}
```

> **应答结构约定**：应答的业务字段统一放在 `payload.data` 对象内（`data` 缺省时，允许业务字段直接位于 `payload` 顶层，服务端两种结构均需兼容解析）。

**通用响应码 `code`：**

| code | 含义 |
|------|------|
| 0 | 成功 |
| -1 | 通用失败 |
| -2 | 参数错误 |
| -3 | 设备忙 |
| -4 | 不支持的方法 |
| -5 | 鉴权失败 |
| -6 | 定时任务数量超限 |
| -7 | 定时任务 id 不存在 / 重复 |
| -8 | **v1.1 新增**。设备处于保护锁定状态（`protectState=locked`），需先 `control{type:"reset"}` 复位 |

**v1.1 子类型应答示例：**

`type=reset` 成功：

```json
{
  "method": "response",
  "payload": {
    "reqMsgId": "REQ000020",
    "method": "control",
    "code": 0,
    "message": "success",
    "data": { "protectState": "normal", "switch": "off", "tripReason": "overCurrent" }
  }
}
```

`type=unbind` 成功：

```json
{
  "method": "response",
  "payload": {
    "reqMsgId": "REQ000021",
    "method": "control",
    "code": 0,
    "message": "success",
    "data": { "unbound": true }
  }
}
```

`type=factoryReset` 成功：设备先回执，再重启；重启后上报 `event:powerOn` 并发起 `request:getAll`。

```json
{
  "method": "response",
  "payload": {
    "reqMsgId": "REQ000022",
    "method": "control",
    "code": 0,
    "message": "success",
    "data": { "factoryReset": true, "rebootIn": 2000 }
  }
}
```

> `rebootIn` 单位毫秒，服务端据此预期设备将在该时间后离线数秒。

---

### 4.4 下行 — 设置多条定时任务 `setTimers`

这是**核心功能**。支持**多条**（数组），覆盖整个定时列表：

```json
{
  "msgId": "REQ000002",
  "version": "1.0",
  "timestamp": 1719225900000,
  "deviceId": "DEV2024010001",
  "method": "setTimers",
  "payload": {
    "action": "replace",
    "timers": [
      {
        "id": 1,
        "enable": true,
        "name": "招牌灯-每天晚上开",
        "action": "on",
        "mode": "daily",
        "time": "18:30",
        "days": [1,2,3,4,5,6,7],
        "expireTime": 0
      },
      {
        "id": 2,
        "enable": true,
        "name": "招牌灯-每天早关",
        "action": "off",
        "mode": "daily",
        "time": "23:00",
        "days": [1,2,3,4,5,6,7],
        "expireTime": 0
      },
      {
        "id": 3,
        "enable": true,
        "name": "周末延时关",
        "action": "off",
        "mode": "weekly",
        "time": "23:59",
        "days": [6,7],
        "expireTime": 0
      },
      {
        "id": 4,
        "enable": false,
        "name": "单次开-营业日",
        "action": "on",
        "mode": "once",
        "time": "20250101120000",
        "days": [],
        "expireTime": 1735713600000
      }
    ]
  }
}
```

**定时器字段说明：**

| 字段 | 类型 | 必填 | 说明 |
|------|------|------|------|
| `id` | int | ✅ | 定时任务 ID（1~N，设备内唯一） |
| `enable` | bool | ✅ | 是否启用 |
| `name` | string | ❌ | 任务名称（≤32 字符） |
| `action` | string | ✅ | 触发动作 `on` / `off` |
| `mode` | string | ✅ | `daily`=每天 / `weekly`=按星期 / `once`=单次 |
| `time` | string | ✅ | 触发时间：`daily/weekly` 为 `HH:mm`；`once` 为 `yyyyMMddHHmmss` |
| `days` | array | ❌ | `weekly` 模式下的星期（1=周一 … 7=周日） |
| `expireTime` | long | ❌ | 过期时间戳 ms，0 = 永不过期 |

**`payload.action` 操作类型：**

| action | 说明 |
|--------|------|
| `replace` | **全量替换**（推荐）— 用新列表覆盖设备原有全部定时 |
| `add` | 追加新任务 |
| `update` | 按 `id` 更新指定任务 |
| `delete` | 按 `id`（或 `id` 列表）删除 |
| `clear` | 清空所有定时 |

**示例 — 删除指定定时（`action=delete`）：**

```json
{
  "msgId": "REQ000003",
  "version": "1.0",
  "timestamp": 1719226000000,
  "deviceId": "DEV2024010001",
  "method": "setTimers",
  "payload": {
    "action": "delete",
    "timers": [{ "id": 4 }]
  }
}
```

设备应答（`up/response`，`data` 内含 `count`）：

```json
{
  "msgId": "000001D",
  "version": "1.0",
  "timestamp": 1719225900120,
  "deviceId": "DEV2024010001",
  "method": "response",
  "payload": {
    "reqMsgId": "REQ000002",
    "method": "setTimers",
    "code": 0,
    "message": "success",
    "data": {
      "count": 4
    }
  }
}
```

> **同步约定（服务端对接要点）**：设备执行 `setTimers` 成功（`code=0`）后，**主动再上报一次**当前完整定时列表，报文即 4.5.3 的 `response`（`type=getTimers`，含 `timers` 数组），服务端以此为准落库/对账；仅当应答 `code≠0` 时才需要回滚或重试。

---

### 4.5 双向 — 请求 / 响应 定时列表与当前设置（拉模式）

#### 4.5.1 设备主动请求服务器 `request`

设备上电、网络恢复、或用户手动刷新时，**主动向服务器拉取**最新配置：

```json
{
  "msgId": "000001E",
  "version": "1.0",
  "timestamp": 1719226100000,
  "deviceId": "DEV2024010001",
  "method": "request",
  "payload": {
    "type": "getAll",
    "params": {}
  }
}
```

`request.type` 枚举：

| type | 说明 | 服务器应答 |
|------|------|-----------|
| `getAll` | 拉取**全部**（开关设置 + 定时列表） | `response` + 完整数据 |
| `getTimers` | 仅拉取定时列表 | `response` |
| `getSetting` | 仅拉取当前开关设置 | `response` |
| `syncTime` | 请求校时 | `response`（含服务器时间） |

#### 4.5.2 服务器 → 设备 下发请求 `get`

平台主动要求设备上报某项信息：

```json
{
  "msgId": "REQ000010",
  "version": "1.0",
  "timestamp": 1719226200000,
  "deviceId": "DEV2024010001",
  "method": "get",
  "payload": {
    "type": "timers"
  }
}
```

`payload.type`：`timers`（定时列表）/ `setting`（开关设置）/ `status`（实时状态）/ `all`

#### 4.5.3 服务器应答 / 设备上报 — 完整信息 `response`

`request` / `get` 的响应，携带**完整开关设置 + 定时列表**。**下行**（服务器应答设备 `request`，经 `down/request` 下发）与**上行**（设备对 `get` 的应答 / `setTimers` 成功后的主动上报，经 `up/response`）共用此结构：

```json
{
  "msgId": "000001F",
  "version": "1.0",
  "timestamp": 1719226100050,
  "deviceId": "DEV2024010001",
  "method": "response",
  "payload": {
    "reqMsgId": "000001E",
    "type": "getAll",
    "code": 0,
    "message": "success",
    "data": {
      "setting": {
        "switch": "on",
        "overCurrentThreshold": 16.0,
        "overVoltageThreshold": 265.0,
        "underVoltageThreshold": 175.0,
        "reportInterval": 60,
        "timezone": "+08:00",
        "autoRecover": true
      },
      "timers": [
        { "id": 1, "enable": true, "name": "每晚开", "action": "on",
          "mode": "daily", "time": "18:30", "days": [1,2,3,4,5,6,7], "expireTime": 0 },
        { "id": 2, "enable": true, "name": "每晚关", "action": "off",
          "mode": "daily", "time": "23:00", "days": [1,2,3,4,5,6,7], "expireTime": 0 }
      ],
      "protect": {
        "protectState": "normal",
        "tripReason": "none",
        "recoverCount": 0
      },
      "serverTime": 1719226100050
    }
  }
}
```

> **结构约定（服务端对接要点）**：
> - `payload.type` 指明内容：`getAll`（setting + timers）/ `getTimers`（仅 timers）/ `getSetting`（仅 setting）/ `status`（实时状态）/ `syncTime`（校时）。
> - `serverTime` 始终是**发送方**的当前 Unix 毫秒时间戳：服务器应答时填服务器时间；设备主动上报时填设备时间。`syncTime` 应答中该字段用于设备校时。
> - 业务字段统一放 `payload.data` 内（兼容顶层写法，解析时两种都认）。
> - `data.protect`（**v1.1 新增，仅上行**）是保护运行态快照，字段含义与 `report.payload.power` 里的同名三项一致。
>   设备在 `getSetting` / `getAll` 的应答里带它，用于平台对账；服务器应答设备 `request` 时不需要填，填了也会被忽略。

**`setting` 字段说明：**

| 字段 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `switch` | string | `off` | 当前开关状态 |
| `overCurrentThreshold` | double | 16.0 | 过流保护阈值 A |
| `overVoltageThreshold` | double | 260.0 | 过压保护阈值 V |
| `underVoltageThreshold` | double | 175.0 | 欠压保护阈值 V（仅告警，不跳闸） |
| `reportInterval` | int | 60 | 属性上报周期（秒），0 = 关闭周期上报 |
| `timezone` | string | `+08:00` | 时区，定时任务按此时区计算 |
| `autoRecover` | bool | true | 故障后是否自动重合闸（**1.0 兼容字段**，`recoverTimes=0` 时等价于 `false`） |
| `ocEnable` | bool | true | **v1.1 新增**。过流保护使能 |
| `ovEnable` | bool | true | **v1.1 新增**。过压保护使能 |
| `uvEnable` | bool | true | **v1.1 新增**。欠压保护使能（仅告警） |
| `overTempEnable` | bool | true | **v1.1 新增**。过温保护使能 |
| `overTempThreshold` | double | 75.0 | **v1.1 新增**。过温跳闸阈值 ℃ |
| `overTempRecoverThreshold` | double | 60.0 | **v1.1 新增**。温度回落到此值以下才允许重合闸（防抖） |
| `ratedPower` | int | 0 | **v1.1 新增**。额定功率 W（`sw10a`=2500 / `sw16a`=4000 / `sw63a`=15000），用于超功率判定；0 = 不做超功率判定 |
| `recoverTimes` | int | 3 | **v1.1 新增**。每小时最多自动重合闸次数，0 = 不自动重合；与 `autoRecover` 同时下发时以本字段为准 |
| `recoverInterval` | int | 30 | **v1.1 新增**。首次重合闸延时秒；后续每次按该值递增（第 n 次延时 n×30s） |
| `powerOnState` | string | `last` | **v1.1 新增**。上电状态：`on` 来电即合闸 / `off` 保持分闸 / `last` 恢复断电前状态 |
| `powerOnDelay` | int | 8 | **v1.1 新增**。上电后延时多少秒再按 `powerOnState` 动作，避免来电浪涌冲继电器；0 = 不延时 |
| `ledMode` | string | `relay` | **v1.1 新增**。指示灯模式：`relay` 跟随继电器 / `always_on` 常亮 / `always_off` 常灭 / `invert` 反相 |

> **兼容性约定**：上表 `v1.1 新增` 字段在 1.0 报文中可以不存在，设备按默认值运行，服务端也不会收到这些字段的回传。
> 服务端下发 `setting` 时**只覆盖报文中出现的字段**，未出现的保持设备当前值——这样老平台不会误把新配置冲掉。

---

### 4.6 保护与跳闸（F07 / F16）

#### 4.6.1 判定条件

设备以 1s 为采样节拍，连续越限达到窗口时长才动作，避免浪涌与电网波动误跳。

| 保护项 | 判定条件 | 窗口 | 动作 | 受哪个开关位控制 |
|--------|---------|------|------|----------------|
| 过流 | `current > overCurrentThreshold` | 连续 1s | 跳闸 + `event:overCurrent` | `ocEnable` |
| 过压 | `voltage > overVoltageThreshold` | 连续 1s | 跳闸 + `event:overVoltage` | `ovEnable` |
| 欠压 | `voltage < underVoltageThreshold` | 连续 5s | **仅告警**，不跳闸 + `event:underVoltage` | `uvEnable` |
| 过温 | `temperature > overTempThreshold` | 连续 5s | 跳闸 + `event:overTemp` | `overTempEnable` |
| 超功率 | `power > ratedPower × 1.1` | 连续 2s | 跳闸 + `event:overPower` | 由平台下发额定参数 |

> `ratedPower` 按 SKU 由平台下发（`sw10a`=2500W、`sw16a`=4000W、`sw63a`=15000W），未下发时设备不做过功率判定。

#### 4.6.2 状态机

```
normal ──越限持续窗口──► tripped ──(recoverTimes 未用尽)──► normal
                            │
                            └──次数用尽──► locked ──(control:reset / 本地按键)──► normal
```

| 状态 | `power.protectState` | `power.switch` | 是否接受 `switch=on` |
|------|---------------------|----------------|---------------------|
| 正常 | `normal` | 跟随指令 | 是 |
| 已跳闸（重合闸窗口内） | `tripped` | `off` | 否，返回 `-8` |
| 已锁定 | `locked` | `off` | 否，返回 `-8`，必须先 `reset` |

#### 4.6.3 重合闸规则

1. 跳闸后若 `recoverTimes > 0`，进入 `tripped`，延时 `recoverInterval` 秒后自动合闸。
2. 第 n 次重合闸延时为 `n × recoverInterval`（递增，避免故障反复冲击触点）。
3. 每小时计数复位一次；次数用尽立即转 `locked`，上报 `event:tripLocked`。
4. **过温场景额外约束**：必须等 `temperature < overTempRecoverThreshold` 才允许重合，否则直接进 `locked`。

#### 4.6.4 典型报文序列

过流跳闸 → 自动重合闸成功：

```
① event  {type:"overCurrent", level:"critical", current:16.8, extra:{tripReason:"overCurrent", threshold:16.0}}
② report {power:{switch:"off", protectState:"tripped", tripReason:"overCurrent", recoverCount:0}}
③ 30s 后 event {type:"recover", extra:{recoverCount:1}}
④ report {power:{switch:"on", protectState:"normal", tripReason:"overCurrent", recoverCount:1}}
```

重合闸次数用尽 → 锁定：

```
① event  {type:"overCurrent", ...}
② report {power:{switch:"off", protectState:"tripped", ...}}
③ event  {type:"tripLocked", level:"critical", extra:{recoverCount:3, lastTripReason:"overCurrent"}}
④ report {power:{switch:"off", protectState:"locked", ...}}
```

手动复位：

```
下行 control {type:"reset"}
上行 response {code:0, data:{protectState:"normal", switch:"off", tripReason:"overCurrent"}}
上行 event    {type:"manualReset"}
上行 report   {power:{protectState:"normal", switch:"off"}}
```

> 复位后 `tripReason` 保留上一次原因，直到下一次正常合闸或新的跳闸覆盖，便于服务端展示历史。

---

### 4.7 上电状态与断电记忆（F09）

#### 4.7.1 设备持久化内容

掉电保持（存 Flash/VFS），上电加载：继电器最后状态、定时表、阈值与 `setting` 全部字段、累计电量、绑定 token。

#### 4.7.2 上电流程

```
上电 → 读取配置 → 等待 powerOnDelay 秒 → 按 powerOnState 决定继电器
     → event:powerOn → report(当前状态) → request:getAll
```

| `powerOnState` | 行为 | 适用场景 |
|----------------|------|---------|
| `on` | 来电即合闸 | 冰箱、基站、水泵等不能断电的负载 |
| `off` | 来电保持分闸 | 电暖器、电炉等安全优先场景 |
| `last`（默认） | 恢复断电前状态 | 通用 |

**约定要点：**

- `last` 取的是**最后一次实际继电器状态**，包括因跳闸造成的 `off`——即跳闸后断电再来电，设备保持分闸，不会自动合闸。
- 若上次是 `locked` 状态，上电后仍为 `locked`，需人工复位。
- 无 RTC 备份时设备无法得知断电时长，因此**定时任务不补执行**：上电后按当前时间重新计算下一次触发点，跨过的触发点在 `event:timerTriggered` 中标记 `extra.skipped=true`。
- `powerOnDelay` 期间收到远程 `control` 指令，以远程指令为准并立即取消延时。

---

### 4.8 指示灯（F10）

指示灯的具体灯语由设备端实现，协议**只定义模式**，不逐帧控制。

| `ledMode` | 行为 |
|-----------|------|
| `relay`（默认） | 跟随继电器：合闸亮、分闸灭 |
| `always_on` | 常亮（仅用于状态灯与继电器解耦的硬件） |
| `always_off` | 常灭（夜间免打扰） |
| `invert` | 反相：合闸灭、分闸亮 |

**设备端灯语（参考，不通过协议配置）：**

| 设备状态 | 灯语 | 优先级 |
|---------|------|--------|
| 保护锁定 | 双闪 3 次后常灭 | 最高 |
| OTA 升级中 | 呼吸灯 | 高 |
| 无 SIM / 注网失败 | 200ms 快闪 | 中 |
| 注网中 | 500ms 慢闪 | 中 |
| 已联网在线 | 按 `ledMode` 执行 | 低 |
| 恢复出厂确认 | 长亮 3s 后熄灭并重启 | 独立（覆盖以上全部） |

> 保护锁定与 OTA 的灯语优先于 `ledMode`，因为它们承载的是安全与运维信息，不能被"常灭"配置掩盖。

---

### 4.9 恢复出厂与解绑（F15）

两个动作都通过 `control` 子类型下发，也可由本地长按按键 8s 触发（等同 `factoryReset`）。

| 对比项 | `unbind`（解绑） | `factoryReset`（恢复出厂） |
|--------|-----------------|--------------------------|
| 触发方式 | `control{type:"unbind"}` | `control{type:"factoryReset"}` 或本地长按 8s |
| 定时表 | **保留** | 清空 |
| 阈值 / 上电状态 / 灯模式 | **保留** | 恢复默认值 |
| 绑定 token | 清除 | 清除 |
| 累计电量 | 保留 | 清零 |
| 是否重启 | 否 | 是，约 2s 后 |
| 完成上报 | `event:unbind` | 重启后 `event:powerOn` + `request:getAll` |
| 典型场景 | 换主人、重新绑定 | 退货、二手转卖、配置彻底重置 |

**约定要点：**

- 解绑后设备**不重启、不断网**，MQTT 连接保持，仅清除绑定关系；平台侧把设备移出用户列表即可，设备仍可被重新绑定。
- 恢复出厂必须先回执（`data.rebootIn`）再重启，避免平台侧认为指令丢失而重试。
- 解绑与恢复出厂都由本地长按 8s 触发时，设备上报对应事件后再执行动作，保证服务端能对账。
- 恢复出厂**保留产品型号标识**（Topic 里的 `productId`）与设备 SN：这两个是硬件/SKU 属性而非用户配置，
  清掉会让设备换到新 Topic 上，平台再也找不到它。清的是用户配置（阈值、上电状态、灯语、定时表、绑定 token、电量）。
- `control{type:"reset"}` 在 `protectState=normal` 时也回 `code=0`（幂等），且**不会切断正在运行的负载**；
  只有从 `tripped`/`locked` 复位时才保持分闸。
- 两者都是幂等操作；重复下发时设备回 `code=0` 但不重复执行清空动作。

---

## 5. 心跳

设备每 **60 秒**发布一次心跳，**复用 `report` method**（不设独立心跳主题；平台侧将任何上行消息视作设备活跃）：

```json
{
  "msgId": "0000020",
  "version": "1.0",
  "timestamp": 1719226300000,
  "deviceId": "DEV2024010001",
  "method": "report",
  "payload": { "heartbeat": true, "online": true }
}
```

平台 **90 秒**未收到该设备的任何上行消息（`report`/`event`/`response`/`request`）即判定离线。

---

## 6. QoS 与可靠性

| 消息类型 | QoS | 说明 |
|----------|-----|------|
| 属性上报 `report` | 0 / 1 | 周期数据可用 QoS0，重要变化用 QoS1 |
| 事件 `event` | 1 | 必须到达 |
| 控制指令 `control` | 1 | 必须到达 |
| 定时设置 `setTimers` | 1 | 必须到达 |
| 请求/响应 | 1 | 必须到达 |

- **去重**：设备缓存最近 N 个 `msgId`，重复丢弃
- **超时重试**：下发指令 5s 未收到 `response` 可重试，最多 3 次
- **离线缓存**：设备离线时定时任务由**本地 RTC** 保障执行，不因断网丢失

---

## 7. 安全建议

1. **设备鉴权**：MQTT `username` = `productId`，`password` = 设备动态密钥 / X.509 证书
2. **TLS 加密**：MQTT over TLS（8883 端口）
3. **Topic 权限**：每个设备仅可发布/订阅自身 Topic（ACL 隔离）
4. **数据校验**：`timestamp` 防重放（允许 ±300s 偏差）

---

## 附录 A：完整交互流程

```
设备上电
  │
  ├─ 1. MQTT 连接 + TLS 鉴权
  ├─ 2. 发布 event: powerOn（up/event）
  ├─ 3. 发布 report: 当前状态（up/property）
  ├─ 4. 发布 request: getAll（up/response）──→ 服务器经 down/request 返回 response(setting+timers)
  │
  ├─ 5. 保护链路（v1.1）：保护越限 → 设备跳闸 → event(overCurrent/overTemp)
  │      + report(protectState=tripped) → 延时到点 event(recover) → 重合闸成功
  │      └─ 次数用尽 → event(tripLocked) → 平台下发 control{type:"reset"} → 设备复位并 event(manualReset)
  │
  ├─ 6. 循环：每 60s 发布 report(heartbeat + 电量)；平台 90s 无上行判离线
  │
  │   ── 平台下发 control(on/off)（down/property）──→ 设备 response（up/response）→ 上报 report
  │   ── 平台下发 setTimers(replace)（down/property）──→ 设备 response → 主动上报完整 timers
  │   ── 平台下发 get(timers)（down/request）──→ 设备上报 response(timers)（up/response）
  │
  └─ 7. 本地 RTC 持续执行定时任务，触发时发布 event:timerTriggered + report
```

## 附录 B：Topic 速查表

| 用途 | Topic |
|------|-------|
| 设备上报状态 | `4gswitch/{pid}/{did}/up/property` |
| 设备上报事件 | `4gswitch/{pid}/{did}/up/event` |
| 设备应答 / 设备主动请求 `request` | `4gswitch/{pid}/{did}/up/response` |
| 平台控制 `control` / 定时 `setTimers` | `4gswitch/{pid}/{did}/down/property` |
| 平台请求 `get` / 服务器应答 `response` | `4gswitch/{pid}/{did}/down/request` |

> 服务端订阅通配 `4gswitch/+/+/up/+` 接收全部上行；按信封 `method` 分发。

---

## 附录 C：调试扩展（非标准，量产固件关闭）

> **本节内容不属于协议标准**，平台端不要实现，也不要依赖。它是设备端在**采样硬件未接入**时用来跑通
> 保护链路（跳闸 → 重合闸 → 锁定 → 复位）的测试钩子，由固件宏 `CX_SW_SIM_ENABLE` 控制：
> 该宏为 0 的出厂固件收到本指令一律返回 `code=-4`。

### C.1 注入模拟电量 `control{type:"simPower"}`

| 字段 | 必填 | 说明 |
|------|------|------|
| `type` | ✅ | 固定 `simPower` |
| `voltage` | ❌ | 模拟电压 V |
| `current` | ❌ | 模拟电流 A |
| `power` | ❌ | 模拟有功功率 W；缺省时按 `voltage × current` 计算 |
| `temperature` | ❌ | 模拟壳内温度 ℃；为 0 时视为"无温度传感器" |
| `clear` | ❌ | `true` 清除注入值，恢复"无采样硬件"状态（全 0 且 `valid=false`） |

```json
{
  "msgId": "DBG0001",
  "method": "control",
  "payload": {
    "type": "simPower",
    "voltage": 230,
    "current": 20,
    "temperature": 45
  }
}
```

设备应答：

```json
{
  "method": "response",
  "payload": {
    "reqMsgId": "DBG0001",
    "method": "control",
    "code": 0,
    "message": "success",
    "data": {
      "sim": true, "valid": true,
      "voltage": 230.0, "current": 20.0, "power": 4600.0, "temperature": 45.0
    }
  }
}
```

### C.2 典型用法

注入值会替代真实采样，参与电量积分、`report.power` 上报和全部保护判定。配合 `setting` 里的阈值，
可以在一台没有功率回路的样机上完整验收：

```
① 下发 setting{ocEnable:true, overCurrentThreshold:16, recoverTimes:2, recoverInterval:5}
② control{type:"simPower", voltage:230, current:20}      ← 20A > 16A
③ 设备 event:overCurrent + report(protectState=tripped, switch=off)
④ control{type:"simPower", voltage:230, current:1}       ← 故障消失，5s 后自动重合闸
⑤ 重复跳闸至次数用尽 → event:tripLocked + protectState=locked
⑥ control{type:"reset"} → protectState=normal
⑦ control{type:"simPower", clear:true}                   ← 收尾，清掉注入值
```

自动化脚本：`tools/fw_verify.py`（paho-mqtt），把上述链路连同 setting 读写、定时上限、解绑、
恢复出厂一起跑完并给出通过/失败汇总。
