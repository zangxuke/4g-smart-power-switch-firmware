#ifndef __CX_SWITCH_PROTO_H__
#define __CX_SWITCH_PROTO_H__

/*================================================================
 * 断路器 4G 远程控制开关 — MQTT 协议 v1.1
 *
 * Topic 结构：
 *   4gswitch/{productId}/{deviceId}/up/property    属性上报
 *   4gswitch/{productId}/{deviceId}/up/event       事件上报
 *   4gswitch/{productId}/{deviceId}/up/response    应答 / 设备主动请求
 *   4gswitch/{productId}/{deviceId}/down/property  控制、定时设置
 *   4gswitch/{productId}/{deviceId}/down/request   平台请求、对设备请求的应答
 *
 * 所有报文外层信封：
 *   {msgId, version, timestamp, deviceId, method, payload}
 *
 * v1.1 相对 v1.0 的增量（全部向后兼容，老平台不下发即按默认值运行）：
 *   - setting 新增 9 个字段：过流/过压/欠压三个保护开关位、额定功率、
 *     重合闸次数与间隔、上电状态与延时、指示灯模式
 *   - power 上报新增 3 个字段：protectState / tripReason / recoverCount
 *     （无温度通道：本板未焊 NTC，不实现过温保护，也不上报 temperature）
 *   - control 新增 payload.type 子类型：reset / unbind / factoryReset / energyClear
 *   - event 新增：overPower / recover / tripLocked / manualReset / factoryReset / unbind / energyClear
 *   - 错误码新增 -8：保护锁定，需先 reset
 *================================================================*/

#include "qosa_def.h"

#define CX_SW_PROTO_VERSION         "1.1"
#define CX_SW_TOPIC_PREFIX          "4gswitch"

/* productId：产品型号标识，按实际产品改 */
#ifndef CX_SW_PRODUCT_ID
#define CX_SW_PRODUCT_ID            "breaker220v"
#endif

/* 定时任务容量（产品书要求 16 条） */
#ifndef CX_SW_MAX_TIMERS
#define CX_SW_MAX_TIMERS            (16)
#endif

/* 面板按键(GPIO_REPLAY)短按是否作为本地手动开关。
 * 置 0 则按键短按保持原来的空动作，只保留长按语音提示。*/
#ifndef CX_SW_LOCAL_KEY_ENABLE
#define CX_SW_LOCAL_KEY_ENABLE      (1)
#endif

/* 通用响应码 */
#define CX_SW_CODE_OK               (0)
#define CX_SW_CODE_FAIL             (-1)
#define CX_SW_CODE_PARAM            (-2)
#define CX_SW_CODE_BUSY             (-3)
#define CX_SW_CODE_UNSUPPORTED      (-4)
#define CX_SW_CODE_AUTH             (-5)
#define CX_SW_CODE_TIMER_FULL       (-6)
#define CX_SW_CODE_TIMER_NOID       (-7)
#define CX_SW_CODE_LOCKED           (-8)    /* 保护锁定，需先 control{type:"reset"} */

/* 定时模式 */
#define CX_SW_MODE_DAILY            (0)
#define CX_SW_MODE_WEEKLY           (1)
#define CX_SW_MODE_ONCE             (2)

/* control 子类型 */
#define CX_SW_CTRL_SWITCH           (0)
#define CX_SW_CTRL_RESET            (1)
#define CX_SW_CTRL_UNBIND           (2)
#define CX_SW_CTRL_FACTORY_RESET    (3)
#define CX_SW_CTRL_SIM_POWER        (4)     /* 调试注入，非协议标准，见 cx_switch_hal.h */

/* 保护状态 */
#define CX_SW_PROTECT_NORMAL        (0)
#define CX_SW_PROTECT_TRIPPED       (1)
#define CX_SW_PROTECT_LOCKED        (2)

/* 跳闸原因 */
#define CX_SW_TRIP_NONE             (0)
#define CX_SW_TRIP_OVER_CURRENT     (1)
#define CX_SW_TRIP_OVER_VOLTAGE     (2)
#define CX_SW_TRIP_UNDER_VOLTAGE    (3)
#define CX_SW_TRIP_OVER_POWER       (5)
#define CX_SW_TRIP_MANUAL           (6)

/* 上电状态策略 */
#define CX_SW_POWERON_ON            (0)
#define CX_SW_POWERON_OFF           (1)
#define CX_SW_POWERON_LAST          (2)

/* 指示灯模式 */
#define CX_SW_LEDMODE_RELAY         (0)
#define CX_SW_LEDMODE_ALWAYS_ON     (1)
#define CX_SW_LEDMODE_ALWAYS_OFF    (2)
#define CX_SW_LEDMODE_INVERT        (3)

typedef struct
{
    qosa_uint8_t  id;                   /* 任务 ID，1~N */
    qosa_uint8_t  enable;               /* 是否启用 */
    qosa_uint8_t  action;               /* 0=off 1=on */
    qosa_uint8_t  mode;                 /* CX_SW_MODE_* */
    char          name[33];             /* 名称 */
    char          time_str[16];         /* daily/weekly: "HH:MM"；once: "yyyyMMddHHmmss" */
    qosa_uint8_t  days[7];              /* weekly 生效的星期，1=周一…7=周日 */
    qosa_uint8_t  day_cnt;
    qosa_uint32_t expire_ms_h;          /* 过期时间戳(ms) 高 32 位 */
    qosa_uint32_t expire_ms_l;          /* 过期时间戳(ms) 低 32 位，全 0 表示永不过期 */
    qosa_uint32_t last_fire_key;        /* 上次触发标记(MMDDHHmm)，防止同一分钟重复触发 */
} cx_sw_timer_t;

typedef struct
{
    /* ---- v1.0 ---- */
    qosa_uint8_t  switch_on;            /* 当前开关状态 */
    qosa_uint8_t  auto_recover;         /* 故障后自动重合闸（1.0 兼容字段） */
    qosa_uint16_t report_interval;      /* 属性上报周期，秒 */
    float         over_current_th;      /* 过流阈值 A */
    float         over_voltage_th;      /* 过压阈值 V */
    float         under_voltage_th;     /* 欠压阈值 V */
    char          timezone[8];          /* 时区，如 "+08:00" */
    float         energy_today;         /* 当日电量 kWh */
    float         energy_total;         /* 累计电量 kWh */
    qosa_uint32_t energy_day;           /* 电量统计日期 yyyymmdd，跨天清零当日电量 */

    /* ---- v1.1 ---- */
    qosa_uint8_t  oc_enable;            /* 过流保护使能 */
    qosa_uint8_t  ov_enable;            /* 过压保护使能 */
    qosa_uint8_t  uv_enable;            /* 欠压保护使能（仅告警） */
    qosa_uint16_t rated_power;          /* 额定功率 W，0 = 不做超功率判定 */
    qosa_uint8_t  recover_times;        /* 每小时最多自动重合闸次数，0 = 不重合 */
    qosa_uint16_t recover_interval;     /* 首次重合闸延时 s，第 n 次为 n 倍 */
    qosa_uint8_t  power_on_state;       /* CX_SW_POWERON_* */
    qosa_uint16_t power_on_delay;       /* 上电后延时动作秒数 */
    qosa_uint8_t  led_mode;             /* CX_SW_LEDMODE_* */
} cx_sw_setting_t;

/* 保护运行态：需要跨重启保持（locked 上电后仍是 locked） */
typedef struct
{
    qosa_uint8_t  state;                /* CX_SW_PROTECT_* */
    qosa_uint8_t  reason;               /* CX_SW_TRIP_* */
    qosa_uint8_t  recover_cnt;          /* 本小时已自动重合闸次数 */
    qosa_uint32_t hour_key;             /* yyyymmddHH，用于每小时复位计数 */
} cx_sw_protect_t;

extern cx_sw_setting_t  cx_sw_setting;
extern cx_sw_protect_t  cx_sw_protect;

/* 五个 Topic，由 cx_sw_topics_init() 按 productId/deviceId 生成 */
extern char cx_sw_topic_up_property[96];
extern char cx_sw_topic_up_event[96];
extern char cx_sw_topic_up_response[96];
extern char cx_sw_topic_down_property[96];
extern char cx_sw_topic_down_request[96];

/* 发布回调，由 MQTT 层注册，协议层不直接依赖 MQTT 实现 */
typedef int (*cx_sw_publish_fn)(const char *topic, const char *payload, int len, int qos);
void cx_sw_set_publish(cx_sw_publish_fn fn);

/* 生成 topic，device_id 为空时回落到 "unknown" */
void cx_sw_topics_init(const char *device_id);

/* productId 运行期可改：成功后立即重建 topic 并落盘，返回 0 表示成功 */
const char *cx_sw_product_id(void);
int cx_sw_set_product_id(const char *pid);

/* 一行状态摘要，供串口查询命令使用 */
void cx_sw_status_str(char *buf, int len);

/* 电量清零（当日 + 累计），并写回 flash */
void cx_sw_energy_reset(void);

/* 初始化：加载 Flash 配置、初始化继电器、启动定时任务线程 */
void cx_switch_proto_init(void);

/* 把当前配置与定时任务落盘 */
void cx_switch_proto_save(void);

/*---------------- 上行 ----------------*/
void cx_sw_report_property(void);                                   /* method=report，属性 */
void cx_sw_report_periodic(void);                                   /* 按 reportInterval 节流的周期上报 */
void cx_sw_report_heartbeat(void);                                  /* method=report，心跳 */
void cx_sw_report_event(const char *type, const char *level, const char *desc);
void cx_sw_report_alarm(int alarm_index);                           /* 旧告警索引转 event */
void cx_sw_report_timers(void);                                     /* method=response，完整定时列表 */
void cx_sw_report_all(const char *type);                            /* method=response，setting+timers */
void cx_sw_request_server(const char *type);                         /* method=request */

/*---------------- 下行 ----------------*/
void cx_sw_on_downlink(const char *topic, const char *json, int len);

/* 开关动作，内部会同步继电器、落盘并上报 */
void cx_sw_switch_set(int on, const char *source);

/* 本地按键切换合分闸，附带 manualSwitch 事件上报 */
void cx_sw_local_switch(void);

/*---------------- 保护（v1.1） ----------------*/
/* 手动复位保护锁定：清除 locked/tripped，保持分闸，上报 manualReset */
int  cx_sw_protect_reset(const char *source);
/* 当前保护状态 CX_SW_PROTECT_* */
int  cx_sw_protect_state(void);
/* 保护状态字符串 normal / tripped / locked */
const char *cx_sw_protect_state_str(void);
/* 跳闸原因字符串 */
const char *cx_sw_trip_reason_str(void);

#endif /* __CX_SWITCH_PROTO_H__ */
