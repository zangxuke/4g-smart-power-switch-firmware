/*===========================================================================
 * 断路器 4G 远程控制开关 — MQTT 协议 v1.1 实现
 *
 * 覆盖范围（按需求只做电源开关相关）：
 *   - 属性上报 report      ：开关状态 / 电参量 / 保护状态 / 信号 / 在线状态
 *   - 事件上报 event       ：上电、各类保护跳闸、重合闸、锁定、复位、按键、定时触发
 *   - 远程控制 control     ：开关合分闸（delay 延时）、reset、unbind、factoryReset
 *   - 定时任务 setTimers   ：replace / add / update / delete / clear，最多 CX_SW_MAX_TIMERS 条
 *   - 拉模式   request     ：getAll / getTimers / getSetting / syncTime
 *   - 平台请求 get         ：timers / setting / status / all
 *   - 心跳                 ：复用 report，payload.heartbeat=true
 *
 * v1.1 新增：
 *   - 保护与跳闸状态机（过流/过压/欠压/超功率 + 自动重合闸 + 锁定 + 复位）
 *   - 上电状态策略 powerOnState(on/off/last) + powerOnDelay 延时吸合
 *   - 指示灯模式 ledMode（跟随/常亮/常灭/反相）
 *   - 恢复出厂 unbind / factoryReset
 *
 * 定时任务由本地 RTC 驱动，断网不影响执行；配置与任务均落盘 Flash。
 * 上电延时、重合闸延时、重启延时用系统 uptime 计时，不依赖 RTC 校时。
 *==========================================================================*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "qosa_sys.h"
#include "qosa_log.h"
#include "qosa_virtual_file.h"
#include "qosa_rtc.h"
#include "qosa_power.h"

#include "cx_system.h"
#include "cx_uart.h"
#include "cx_datacall.h"
#include "cx_auto_config.h"
#include "user_mqtt.h"
#include "cJSON.h"

#include "cx_switch_hal.h"
#include "cx_switch_proto.h"

/*===========================================================================
 * 配置
 *==========================================================================*/
#define CX_SW_CFG_FILE          "./sw_proto.bin"
#define CX_SW_CFG_MAGIC         (0x53574231u)      /* "SWB1" */
/* 版本变更记录：
 *   0x0101: v1.0 基础字段
 *   0x0102: v1.1 新增保护/上电/灯语字段
 *   0x0103: v1.1 删除过温三字段（over_temp_enable/_th/_recover_th）。
 *           结构体尺寸变了，旧 blob 若按新布局解析会让 protect/timers 整体错位
 *           （实测表现为 protectState 上报 normal、tripReason none，但设备拒绝合闸，
 *           且各阈值读成垃圾值），所以必须升版本让旧配置作废重建。 */
#define CX_SW_CFG_VERSION       (0x0103)

#define CX_SW_PUB_BUF_SIZE      (1024 * 5)
#define CX_SW_TASK_STACK        (4 * 1024)
#define CX_SW_TASK_PRIO         (14)

#define CX_SW_DEDUP_NUM         (4)
#define CX_SW_BIND_TOKEN_LEN    (33)

/* 默认值 */
#define CX_SW_DEF_REPORT_S      (60)
#define CX_SW_DEF_OVER_CURRENT  (16.0f)
#define CX_SW_DEF_OVER_VOLTAGE  (265.0f)
#define CX_SW_DEF_UNDER_VOLTAGE (175.0f)
#define CX_SW_DEF_TIMEZONE      "+08:00"
#define CX_SW_DEF_RECOVER_TIMES (3)
#define CX_SW_DEF_RECOVER_INT   (30)
#define CX_SW_DEF_POWERON_DELAY (8)
#define CX_SW_DEF_REBOOT_MS     (2000)

/* 心跳间隔：协议 5 规定 60s 一次，平台 90s 无上行即判离线。
 * 全量上报周期 ≤60s 时它本身就是心跳；平台把 reportInterval 设得比 60s 长
 * （最长 3600s），中间必须补轻量心跳，否则会被判离线。 */
#define CX_SW_HB_INTERVAL_S     (60)

/* 保护判定窗口（秒），与协议 4.6.1 一致 */
#define CX_SW_WIN_CURRENT       (1)
#define CX_SW_WIN_VOLTAGE       (1)
#define CX_SW_WIN_UNDER_VOLTAGE (5)
#define CX_SW_WIN_POWER         (2)

/*===========================================================================
 * 类型
 *==========================================================================*/
typedef struct
{
    qosa_uint32_t   magic;
    qosa_uint16_t   version;
    qosa_uint16_t   timer_count;
    char            product_id[24];
    char            bind_token[CX_SW_BIND_TOKEN_LEN];
    cx_sw_setting_t setting;
    cx_sw_protect_t protect;
    cx_sw_timer_t   timers[CX_SW_MAX_TIMERS];
} cx_sw_blob_t;

/*===========================================================================
 * 全局
 *==========================================================================*/
cx_sw_setting_t cx_sw_setting;
cx_sw_protect_t cx_sw_protect;

char cx_sw_topic_up_property[96];
char cx_sw_topic_up_event[96];
char cx_sw_topic_up_response[96];
char cx_sw_topic_down_property[96];
char cx_sw_topic_down_request[96];

static cx_sw_timer_t    s_timers[CX_SW_MAX_TIMERS];
static qosa_uint8_t     s_timer_count = 0;
static char             s_device_id[40] = "unknown";
static char             s_product_id[24] = CX_SW_PRODUCT_ID;   /* 可由串口命令覆盖 */
static char             s_bind_token[CX_SW_BIND_TOKEN_LEN];

static cx_sw_publish_fn s_publish = QOSA_NULL;
static qosa_task_t      s_timer_task = QOSA_NULL;
static qosa_uint32_t    s_msg_seq = 0;
static char             s_pub_buf[CX_SW_PUB_BUF_SIZE];

/* 上报会同时发生在三个上下文：
 *   MQTT 任务(downlink 应答) / 协议定时线程(周期上报、定时触发) / 网络数据任务(告警)
 * s_pub_buf 与 msgId 必须串行化，否则报文会互相覆盖导致平台侧 JSON 解析失败。
 * 注意：临界区之间不允许嵌套(env_new -> publish_json 是先后调用，不是包含关系)。*/
static qosa_mutex_t     s_mutex = QOSA_NULL;

/* 延时控制（uptime 计时，不依赖 RTC） */
static int              s_delay_target = -1;
static qosa_uint32_t    s_delay_at_ms = 0;

/* 上电状态延时（uptime 计时） */
static int              s_poweron_pending = 0;
static qosa_uint32_t    s_poweron_at_ms = 0;
static qosa_uint8_t     s_poweron_last_switch = 0;   /* 断电前继电器状态，供 powerOnState=last 使用 */

/* 重合闸延时（uptime 计时） */
static int              s_recover_pending = 0;
static qosa_uint32_t    s_recover_at_ms = 0;
static qosa_uint8_t     s_recover_retry = 0;

/* 恢复出厂后延时重启 */
static int              s_reboot_pending = 0;
static qosa_uint32_t    s_reboot_at_ms = 0;

/* 保护判定窗口计数：连续越限的秒数 */
static qosa_uint8_t     s_win_current = 0;
static qosa_uint8_t     s_win_over_voltage = 0;
static qosa_uint8_t     s_win_under_voltage = 0;
static qosa_uint8_t     s_win_over_power = 0;

/* 欠压告警只在状态变化时上报一次，避免每 5s 刷屏 */
static qosa_uint8_t     s_under_voltage_alarmed = 0;

/* 消息去重 */
static char             s_dedup_ids[CX_SW_DEDUP_NUM][20];
static int              s_dedup_idx = 0;

/* 电量积分与周期上报 */
static qosa_uint32_t    s_last_energy_ms = 0;
/* 电量清零待落盘标志：串口命令上下文不能直接写 flash（实测会重启），
 * 统一推迟到协议任务的下一次电量更新里做 */
static int              s_energy_dirty = 0;
static qosa_uint32_t    s_last_report_ms = 0;
static qosa_uint32_t    s_last_heartbeat_ms = 0;

/*===========================================================================
 * 基础工具
 *==========================================================================*/
static void cx_sw_lock(void)
{
    if (s_mutex != QOSA_NULL)
    {
        qosa_mutex_lock(s_mutex, QOSA_WAIT_FOREVER);
    }
}

static void cx_sw_unlock(void)
{
    if (s_mutex != QOSA_NULL)
    {
        qosa_mutex_unlock(s_mutex);
    }
}

static int cx_sw_jtype(cJSON *item)
{
    return (item == QOSA_NULL) ? -1 : (item->type & 0xFF);
}

static qosa_uint32_t cx_sw_now_ms32(void)
{
    return (qosa_uint32_t)((qosa_uint64_t)time(NULL) * 1000ULL);
}

static qosa_uint64_t cx_sw_now_ms64(void)
{
    return (qosa_uint64_t)time(NULL) * 1000ULL;
}

/* 系统运行时长（ms），用于上电延时 / 重合闸 / 重启等不依赖校时的计时 */
static qosa_uint32_t cx_sw_up_ms(void)
{
    return qosa_get_running_time();
}

/* uptime 是 32 位，49.7 天回绕；用有符号差值比较，回绕后仍然正确 */
static int cx_sw_upto(qosa_uint32_t now, qosa_uint32_t at)
{
    return (((qosa_int32_t)(now - at)) >= 0) ? 1 : 0;
}

static char *cx_sw_gen_msg_id(char *buf, int len)
{
    s_msg_seq++;
    snprintf(buf, len, "D%08X", (unsigned int)s_msg_seq);
    return buf;
}

/* 毫秒时间戳拆成高低 32 位存盘，避免结构体对齐问题 */
static void cx_sw_ms_split(qosa_uint64_t ms, qosa_uint32_t *hi, qosa_uint32_t *lo)
{
    *hi = (qosa_uint32_t)(ms >> 32);
    *lo = (qosa_uint32_t)(ms & 0xFFFFFFFFULL);
}

static qosa_uint64_t cx_sw_ms_join(qosa_uint32_t hi, qosa_uint32_t lo)
{
    return ((qosa_uint64_t)hi << 32) | (qosa_uint64_t)lo;
}

/*----------------------------------------------------------------
 * 本地时间：按 setting.timezone 自行加偏移
 *
 * 板级没有配置 TZ 环境变量，localtime_r 实际返回的是 UTC；
 * 直接用会让定时任务整体差 8 小时（实测 10:37 的任务要先按 02:37 才触发）。
 * timezone 形如 "+08:00" / "-05:30"，只处理固定偏移，不处理夏令时。
 *----------------------------------------------------------------*/
static int cx_sw_tz_offset_sec(void)
{
    const char *p = cx_sw_setting.timezone;
    int sign = 1;
    int hh = 0;
    int mm = 0;

    if (p == QOSA_NULL || p[0] == '\0')
    {
        return 0;
    }
    if (*p == '+' || *p == '-')
    {
        sign = (*p == '-') ? -1 : 1;
        p++;
    }
    while (*p >= '0' && *p <= '9')
    {
        hh = hh * 10 + (*p - '0');
        p++;
        if (hh > 99)
        {
            return 0;
        }
    }
    if (*p == ':')
    {
        p++;
        while (*p >= '0' && *p <= '9')
        {
            mm = mm * 10 + (*p - '0');
            p++;
        }
    }
    if (hh > 14 || mm > 59)
    {
        return 0;
    }
    return sign * (hh * 3600 + mm * 60);
}

/* epoch -> 配置时区的本地时间（tm 各字段可直接当本地时间用） */
static void cx_sw_localtime_tz(time_t now, struct tm *out)
{
    time_t t = now + (time_t)cx_sw_tz_offset_sec();

    memset(out, 0, sizeof(*out));
    gmtime_r(&t, out);
}

/* 当前小时标识 yyyymmddHH，用于每小时复位重合闸计数；时间未同步时返回 0 */
static qosa_uint32_t cx_sw_hour_key(void)
{
    time_t now = time(NULL);
    struct tm tm_now;

    if (now < 100000000)
    {
        return 0;
    }

    cx_sw_localtime_tz(now, &tm_now);
    return (qosa_uint32_t)(((tm_now.tm_year + 1900) * 100 + (tm_now.tm_mon + 1)) * 100 + tm_now.tm_mday) * 100
           + (qosa_uint32_t)tm_now.tm_hour;
}

void cx_sw_set_publish(cx_sw_publish_fn fn)
{
    s_publish = fn;
}

void cx_sw_topics_init(const char *device_id)
{
    if (device_id != QOSA_NULL && device_id[0] != '\0')
    {
        strncpy(s_device_id, device_id, sizeof(s_device_id) - 1);
        s_device_id[sizeof(s_device_id) - 1] = '\0';
    }
    else
    {
        strcpy(s_device_id, "unknown");
    }

    snprintf(cx_sw_topic_up_property,   sizeof(cx_sw_topic_up_property),
             "%s/%s/%s/up/property",   CX_SW_TOPIC_PREFIX, s_product_id, s_device_id);
    snprintf(cx_sw_topic_up_event,      sizeof(cx_sw_topic_up_event),
             "%s/%s/%s/up/event",      CX_SW_TOPIC_PREFIX, s_product_id, s_device_id);
    snprintf(cx_sw_topic_up_response,   sizeof(cx_sw_topic_up_response),
             "%s/%s/%s/up/response",   CX_SW_TOPIC_PREFIX, s_product_id, s_device_id);
    snprintf(cx_sw_topic_down_property, sizeof(cx_sw_topic_down_property),
             "%s/%s/%s/down/property", CX_SW_TOPIC_PREFIX, s_product_id, s_device_id);
    snprintf(cx_sw_topic_down_request,  sizeof(cx_sw_topic_down_request),
             "%s/%s/%s/down/request",  CX_SW_TOPIC_PREFIX, s_product_id, s_device_id);

    mprintf("[sw_proto] topics ready, product=%s device=%s\r\n", s_product_id, s_device_id);
}

const char *cx_sw_product_id(void)
{
    return s_product_id;
}

int cx_sw_set_product_id(const char *pid)
{
    size_t n;

    if (pid == QOSA_NULL)
    {
        return -1;
    }

    while (*pid == ' ')
    {
        pid++;
    }

    n = strlen(pid);
    if (n == 0 || n >= sizeof(s_product_id))
    {
        return -1;
    }

    /* productId 会拼进 topic，MQTT 主题不允许 + # / 空格 等分隔符 */
    if (strpbrk(pid, "+#/ ") != QOSA_NULL)
    {
        return -1;
    }

    if (strcmp(s_product_id, pid) == 0)
    {
        return 0;
    }

    strncpy(s_product_id, pid, sizeof(s_product_id) - 1);
    s_product_id[sizeof(s_product_id) - 1] = '\0';

    cx_sw_topics_init(s_device_id);
    cx_switch_proto_save();

    mprintf("[sw_proto] productId -> %s\r\n", s_product_id);
    return 0;
}

/*===========================================================================
 * Flash 持久化
 *==========================================================================*/
static void cx_sw_setting_default(cx_sw_setting_t *s)
{
    memset(s, 0, sizeof(*s));
    s->switch_on          = 0;
    s->auto_recover       = 1;
    s->report_interval    = CX_SW_DEF_REPORT_S;
    s->over_current_th    = CX_SW_DEF_OVER_CURRENT;
    s->over_voltage_th    = CX_SW_DEF_OVER_VOLTAGE;
    s->under_voltage_th   = CX_SW_DEF_UNDER_VOLTAGE;
    strncpy(s->timezone, CX_SW_DEF_TIMEZONE, sizeof(s->timezone) - 1);

    /* v1.1 */
    s->oc_enable             = 1;
    s->ov_enable             = 1;
    s->uv_enable             = 1;
    s->rated_power           = 0;
    s->recover_times         = CX_SW_DEF_RECOVER_TIMES;
    s->recover_interval      = CX_SW_DEF_RECOVER_INT;
    s->power_on_state        = CX_SW_POWERON_LAST;
    s->power_on_delay        = CX_SW_DEF_POWERON_DELAY;
    s->led_mode              = CX_SW_LEDMODE_RELAY;
}

static void cx_sw_protect_default(cx_sw_protect_t *p)
{
    memset(p, 0, sizeof(*p));
    p->state  = CX_SW_PROTECT_NORMAL;
    p->reason = CX_SW_TRIP_NONE;
}

void cx_switch_proto_save(void)
{
    cx_sw_blob_t blob;
    int fp;

    cx_sw_lock();

    memset(&blob, 0, sizeof(blob));
    blob.magic       = CX_SW_CFG_MAGIC;
    blob.version     = CX_SW_CFG_VERSION;
    blob.timer_count = s_timer_count;
    strncpy(blob.product_id, s_product_id, sizeof(blob.product_id) - 1);
    strncpy(blob.bind_token, s_bind_token, sizeof(blob.bind_token) - 1);
    memcpy(&blob.setting, &cx_sw_setting, sizeof(cx_sw_setting));
    memcpy(&blob.protect, &cx_sw_protect, sizeof(cx_sw_protect));
    memcpy(blob.timers, s_timers, sizeof(s_timers));

    fp = qosa_vfs_open(CX_SW_CFG_FILE, QOSA_VFS_O_RDWR | QOSA_VFS_O_CREAT);
    if (fp < 0)
    {
        mprintf("[sw_proto] open cfg for write failed\r\n");
        cx_sw_unlock();
        return;
    }

    qosa_vfs_lseek(fp, 0, QOSA_VFS_SEEK_SET);
    qosa_vfs_write(fp, &blob, sizeof(blob));
    qosa_vfs_fsync(fp);
    qosa_vfs_close(fp);

    cx_sw_unlock();
}

static void cx_switch_proto_load(void)
{
    cx_sw_blob_t blob;
    int fp;
    int rd;

    memset(&blob, 0, sizeof(blob));

    fp = qosa_vfs_open(CX_SW_CFG_FILE, QOSA_VFS_O_RDWR | QOSA_VFS_O_CREAT);
    if (fp < 0)
    {
        cx_sw_setting_default(&cx_sw_setting);
        cx_sw_protect_default(&cx_sw_protect);
        s_timer_count = 0;
        return;
    }

    qosa_vfs_lseek(fp, 0, QOSA_VFS_SEEK_SET);
    rd = qosa_vfs_read(fp, &blob, sizeof(blob));
    qosa_vfs_close(fp);

    if (rd != (int)sizeof(blob) ||
        blob.magic != CX_SW_CFG_MAGIC ||
        blob.version != CX_SW_CFG_VERSION ||
        blob.timer_count > CX_SW_MAX_TIMERS)
    {
        mprintf("[sw_proto] cfg invalid(rd=%d), use default\r\n", rd);
        cx_sw_setting_default(&cx_sw_setting);
        cx_sw_protect_default(&cx_sw_protect);
        s_timer_count = 0;
        cx_switch_proto_save();
        return;
    }

    memcpy(&cx_sw_setting, &blob.setting, sizeof(cx_sw_setting));
    memcpy(&cx_sw_protect, &blob.protect, sizeof(cx_sw_protect));
    memcpy(s_timers, blob.timers, sizeof(s_timers));
    s_timer_count = blob.timer_count;

    /* 运行态兜底：flash 里可能是旧布局/写坏的数据。state 超出枚举范围时
     * cx_sw_protect_state_str() 会落到 default 分支报 "normal"，而保护判定
     * 用的是原始值 != NORMAL —— 就会出现「上报 normal 却拒绝合闸」的自锁。
     * 这里把越界值直接归零，保证上报与判定永远一致。 */
    if (cx_sw_protect.state > CX_SW_PROTECT_LOCKED ||
        cx_sw_protect.reason > CX_SW_TRIP_MANUAL ||
        cx_sw_setting.power_on_state > CX_SW_POWERON_LAST ||
        cx_sw_setting.led_mode > CX_SW_LEDMODE_INVERT)
    {
        mprintf("[sw_proto] cfg out of range (state=%u reason=%u), reset runtime\r\n",
                (unsigned)cx_sw_protect.state, (unsigned)cx_sw_protect.reason);
        cx_sw_protect_default(&cx_sw_protect);
        cx_sw_setting.power_on_state = CX_SW_POWERON_LAST;
        cx_sw_setting.led_mode       = CX_SW_LEDMODE_RELAY;
        cx_switch_proto_save();
    }

    if (blob.product_id[0] != '\0')
    {
        strncpy(s_product_id, blob.product_id, sizeof(s_product_id) - 1);
        s_product_id[sizeof(s_product_id) - 1] = '\0';
    }

    strncpy(s_bind_token, blob.bind_token, sizeof(s_bind_token) - 1);
    s_bind_token[sizeof(s_bind_token) - 1] = '\0';

    mprintf("[sw_proto] cfg loaded, product=%s switch=%d timers=%d protect=%d\r\n",
            s_product_id, cx_sw_setting.switch_on, s_timer_count, cx_sw_protect.state);
}

/*===========================================================================
 * 报文组装与发送
 *==========================================================================*/
static int cx_sw_publish_json(const char *topic, cJSON *root, int qos)
{
    char *js;
    int len;
    int ret = -1;

    if (root == QOSA_NULL)
    {
        return -1;
    }

    if (s_publish == QOSA_NULL)
    {
        cJSON_Delete(root);
        return -1;
    }

    cx_sw_lock();

    js = cJSON_PrintUnformatted(root);
    if (js == QOSA_NULL)
    {
        cx_sw_unlock();
        cJSON_Delete(root);
        return -1;
    }

    len = (int)strlen(js);
    if (len > 0 && len < CX_SW_PUB_BUF_SIZE)
    {
        memcpy(s_pub_buf, js, (size_t)len);
        s_pub_buf[len] = '\0';
        ret = s_publish(topic, s_pub_buf, len, qos);
    }
    else
    {
        mprintf("[sw_proto] payload too long: %d\r\n", len);
    }

    free(js);
    cx_sw_unlock();
    cJSON_Delete(root);
    return ret;
}

static cJSON *cx_sw_env_new(const char *method, cJSON *payload)
{
    cJSON *root = cJSON_CreateObject();
    char msg_id[20];

    if (root == QOSA_NULL)
    {
        if (payload != QOSA_NULL)
        {
            cJSON_Delete(payload);
        }
        return QOSA_NULL;
    }

    /* msgId 自增需要互斥，重复的 msgId 会被平台去重丢弃，导致该条报文静默丢失 */
    cx_sw_lock();
    cJSON_AddItemToObject(root, "msgId",     cJSON_CreateString(cx_sw_gen_msg_id(msg_id, sizeof(msg_id))));
    cx_sw_unlock();
    cJSON_AddItemToObject(root, "version",   cJSON_CreateString(CX_SW_PROTO_VERSION));
    cJSON_AddItemToObject(root, "timestamp", cJSON_CreateNumber((double)cx_sw_now_ms64()));
    cJSON_AddItemToObject(root, "deviceId",  cJSON_CreateString(s_device_id));
    cJSON_AddItemToObject(root, "method",    cJSON_CreateString(method));

    if (payload == QOSA_NULL)
    {
        payload = cJSON_CreateObject();
    }
    cJSON_AddItemToObject(root, "payload", payload);

    return root;
}

/* 电压电流等浮点保留两位小数 */
static double cx_sw_round2(float v)
{
    return (double)((int)(v * 100.0f + (v >= 0 ? 0.5f : -0.5f))) / 100.0;
}

/*===========================================================================
 * 保护状态字符串
 *==========================================================================*/
const char *cx_sw_protect_state_str(void)
{
    switch (cx_sw_protect.state)
    {
        case CX_SW_PROTECT_TRIPPED: return "tripped";
        case CX_SW_PROTECT_LOCKED:  return "locked";
        default:                    return "normal";
    }
}

static const char *cx_sw_reason_code(qosa_uint8_t reason)
{
    switch (reason)
    {
        case CX_SW_TRIP_OVER_CURRENT:  return "overCurrent";
        case CX_SW_TRIP_OVER_VOLTAGE:  return "overVoltage";
        case CX_SW_TRIP_UNDER_VOLTAGE: return "underVoltage";
        case CX_SW_TRIP_OVER_POWER:    return "overPower";
        case CX_SW_TRIP_MANUAL:        return "manual";
        default:                       return "none";
    }
}

const char *cx_sw_trip_reason_str(void)
{
    return cx_sw_reason_code(cx_sw_protect.reason);
}

int cx_sw_protect_state(void)
{
    return (int)cx_sw_protect.state;
}

/*===========================================================================
 * 指示灯
 *==========================================================================*/
static void cx_sw_led_apply(void)
{
    int on;

    /* 保护锁定优先于 ledMode：这是安全信息，不能被"常灭"配置掩盖 */
    if (cx_sw_protect.state == CX_SW_PROTECT_LOCKED)
    {
        cx_sw_led_set(0);
        return;
    }

    switch (cx_sw_setting.led_mode)
    {
        case CX_SW_LEDMODE_ALWAYS_ON:  on = 1; break;
        case CX_SW_LEDMODE_ALWAYS_OFF: on = 0; break;
        case CX_SW_LEDMODE_INVERT:     on = cx_sw_setting.switch_on ? 0 : 1; break;
        default:                       on = cx_sw_setting.switch_on ? 1 : 0; break;
    }

    cx_sw_led_set(on);
}

/*===========================================================================
 * 开关动作
 *==========================================================================*/
void cx_sw_switch_set(int on, const char *source)
{
    on = on ? 1 : 0;

    if (cx_sw_setting.switch_on != on)
    {
        cx_sw_setting.switch_on = on;
        cx_switch_proto_save();
        mprintf("[sw_proto] switch -> %s (%s)\r\n", on ? "on" : "off", source ? source : "-");
    }

    /* 无论状态是否变化都重申一次，确保继电器与逻辑一致 */
    cx_sw_relay_set(on);
    cx_sw_led_apply();
}

/* 本地按键（面板上的手动开关）：
 * 短按切换合分闸，同时上报 manualSwitch 事件和最新属性。
 * 事件用 QoS1，属性用 QoS0，确保平台一定能看到"谁把闸合上/断开了"。
 * 处于保护锁定时，短按等同手动复位（协议 4.6.2）。*/
void cx_sw_local_switch(void)
{
    int target;

    /* 保护态（跳闸/锁定）下，短按等同手动复位，不能直接把闸合到故障线路上 */
    if (cx_sw_protect.state != CX_SW_PROTECT_NORMAL)
    {
        mprintf("[sw_proto] local key -> protect reset\r\n");
        cx_sw_protect_reset("local-key");
        return;
    }

    target = cx_sw_setting.switch_on ? 0 : 1;

    mprintf("[sw_proto] local key -> %s\r\n", target ? "on" : "off");

    cx_sw_switch_set(target, "local-key");
    cx_sw_report_event("manualSwitch", "info", target ? "local on" : "local off");
    cx_sw_report_property();
}

void cx_sw_status_str(char *buf, int len)
{
    if (buf == QOSA_NULL || len <= 0)
    {
        return;
    }

    /* 不用 %f：newlib-nano 可能未开浮点打印，电量按 0.01kWh 定点输出 */
    snprintf(buf, (size_t)len,
             "switch=%s protect=%s reason=%s recover=%d/%d "
             "autoRecover=%d report=%ds timers=%d product=%s device=%s "
             "energyToday=%d00Wh energyTotal=%d00Wh",
             cx_sw_setting.switch_on ? "on" : "off",
             cx_sw_protect_state_str(),
             cx_sw_trip_reason_str(),
             cx_sw_protect.recover_cnt,
             cx_sw_setting.recover_times,
             cx_sw_setting.auto_recover,
             cx_sw_setting.report_interval,
             s_timer_count,
             s_product_id, s_device_id,
             (int)(cx_sw_setting.energy_today * 100.0f),
             (int)(cx_sw_setting.energy_total * 100.0f));
}

/*===========================================================================
 * 电量统计
 *==========================================================================*/
static void cx_sw_energy_update(void)
{
    cx_sw_power_t p;
    struct tm tm_now;
    time_t now = time(NULL);
    qosa_uint32_t now_ms = cx_sw_now_ms32();
    qosa_uint32_t today;
    qosa_uint32_t elapsed_ms;

    /* 电量被清零过：先落盘，再继续积分（这里跑在协议任务，写 flash 安全） */
    if (s_energy_dirty)
    {
        s_energy_dirty = 0;
        cx_switch_proto_save();
        mprintf("[sw_proto] energy cleared persisted\r\n");
    }

    /* 时间未同步时不做日切分：否则 tm 是 1970，会把当日电量清掉 */
    if (now < 100000000)
    {
        return;
    }

    cx_sw_localtime_tz(now, &tm_now);
    today = (qosa_uint32_t)((tm_now.tm_year + 1900) * 10000 + (tm_now.tm_mon + 1) * 100 + tm_now.tm_mday);

    /* 跨天清零当日电量 */
    if (cx_sw_setting.energy_day != today)
    {
        mprintf("[sw_proto] energy day roll %u -> %u, today reset %.2f kWh\r\n",
                (unsigned)cx_sw_setting.energy_day, (unsigned)today,
                (double)cx_sw_setting.energy_today);
        cx_sw_setting.energy_day = today;
        cx_sw_setting.energy_today = 0.0f;
    }

    cx_sw_power_read(&p);

    /* 只有「合闸 + 采样有效 + 功率>0」的时段才算电量。
     * 不满足时把时间基准推到当前时刻——否则断电那段时间会在下次上报时
     * 按当前功率被整段补算进去（实测停机 3 分钟后上报，60s 涨了 0.11 kWh）。 */
    if (!p.valid || p.power <= 0.0f || !cx_sw_setting.switch_on)
    {
        s_last_energy_ms = now_ms;
        return;
    }

    /* 功率下限：低于 1W 视为模块噪声，不参与积分。
     * 计量侧的死区（CX_METER_I_DEADBAND）已经把空载功率归 0，
     * 这里再兜一层，防止 PF 脉冲抖动让电量缓慢爬升（实测空载也能涨 0.32kWh）。 */
    if (p.power < 1.0f)
    {
        s_last_energy_ms = now_ms;
        return;
    }

    if (s_last_energy_ms == 0 || now_ms < s_last_energy_ms)
    {
        s_last_energy_ms = now_ms;
        return;
    }

    elapsed_ms = now_ms - s_last_energy_ms;
    s_last_energy_ms = now_ms;

    /* 超过 10 分钟视为异常间隔，不做积分，避免休眠唤醒后电量突增 */
    if (elapsed_ms == 0 || elapsed_ms > 600000)
    {
        return;
    }

    {
        float kwh = p.power * ((float)elapsed_ms / 3600000.0f) / 1000.0f;
        cx_sw_setting.energy_today += kwh;
        cx_sw_setting.energy_total += kwh;
    }
}

/* 电量清零：只改内存并打脏标志，落盘交给 cx_sw_energy_update()。
 * 直接在调用者（串口命令任务）里做 vfs 写 + fsync 会把设备搞重启。 */
void cx_sw_energy_reset(void)
{
    cx_sw_setting.energy_today = 0.0f;
    cx_sw_setting.energy_total = 0.0f;
    s_last_energy_ms = 0;
    s_energy_dirty   = 1;

    mprintf("[sw_proto] energy counter cleared (pending save)\r\n");
}

/*===========================================================================
 * 上行：属性 / 心跳 / 事件
 *==========================================================================*/
void cx_sw_report_property(void)
{
    cJSON *root;
    cJSON *payload;
    cJSON *power;
    cJSON *signal;
    cJSON *device;
    cx_sw_power_t p;
    int csq;

    cx_sw_energy_update();
    cx_sw_power_read(&p);

    payload = cJSON_CreateObject();

    power = cJSON_CreateObject();
    cJSON_AddItemToObject(power, "switch",      cJSON_CreateString(cx_sw_setting.switch_on ? "on" : "off"));
    cJSON_AddItemToObject(power, "voltage",     cJSON_CreateNumber(cx_sw_round2(p.voltage)));
    cJSON_AddItemToObject(power, "current",     cJSON_CreateNumber(cx_sw_round2(p.current)));
    cJSON_AddItemToObject(power, "power",       cJSON_CreateNumber(cx_sw_round2(p.power)));
    cJSON_AddItemToObject(power, "frequency",   cJSON_CreateNumber(cx_sw_round2(p.frequency)));
    cJSON_AddItemToObject(power, "energyToday", cJSON_CreateNumber(cx_sw_round2(cx_sw_setting.energy_today)));
    cJSON_AddItemToObject(power, "energyTotal", cJSON_CreateNumber(cx_sw_round2(cx_sw_setting.energy_total)));

    /* 无温度通道：不输出 temperature 字段（本板未焊 NTC，功能不实现） */
    cJSON_AddItemToObject(power, "protectState", cJSON_CreateString(cx_sw_protect_state_str()));
    cJSON_AddItemToObject(power, "tripReason",   cJSON_CreateString(cx_sw_trip_reason_str()));
    cJSON_AddItemToObject(power, "recoverCount", cJSON_CreateNumber(cx_sw_protect.recover_cnt));
    cJSON_AddItemToObject(payload, "power", power);

    signal = cJSON_CreateObject();
    csq = module_data.csq;
    cJSON_AddItemToObject(signal, "rssi",   cJSON_CreateNumber((csq == 99 || csq == 0) ? -113 : (-113 + 2 * csq)));
    cJSON_AddItemToObject(signal, "csq",    cJSON_CreateNumber(csq));
    cJSON_AddItemToObject(signal, "cellId", cJSON_CreateNumber(0));   /* TODO: 需模组提供小区 ID */
    cJSON_AddItemToObject(signal, "iccid",  cJSON_CreateString(global_iccid));
    cJSON_AddItemToObject(payload, "signal", signal);

    device = cJSON_CreateObject();
    cJSON_AddItemToObject(device, "ip",     cJSON_CreateString(""));
    cJSON_AddItemToObject(device, "online", cJSON_CreateBool(1));
    cJSON_AddItemToObject(payload, "device", device);

    root = cx_sw_env_new("report", payload);
    cx_sw_publish_json(cx_sw_topic_up_property, root, 0);

    s_last_report_ms = cx_sw_now_ms32();
    s_last_heartbeat_ms = s_last_report_ms;    /* 全量上报已算一次上行，心跳重新计时 */
}

/* 周期属性上报：受 setting.reportInterval 约束。
 * 旧链路(GNSS 定时器 -> MSG_IOT_TASK_SENDDATA_MQTT)和协议自身 tick 都会调用这里，
 * 共用 s_last_report_ms 做节流，避免同一周期发出两份 report。*/
void cx_sw_report_periodic(void)
{
    qosa_uint32_t now_ms = cx_sw_now_ms32();
    qosa_uint32_t interval_ms;

    if (cx_sw_setting.report_interval == 0)
    {
        return;         /* 平台把周期设为 0 表示关闭周期上报 */
    }

    interval_ms = (qosa_uint32_t)cx_sw_setting.report_interval * 1000;

    if (s_last_report_ms != 0 && (now_ms - s_last_report_ms) < interval_ms)
    {
        return;
    }

    cx_sw_report_property();
}

void cx_sw_report_heartbeat(void)
{
    cJSON *payload = cJSON_CreateObject();
    cJSON *root;

    cJSON_AddItemToObject(payload, "heartbeat", cJSON_CreateBool(1));
    cJSON_AddItemToObject(payload, "online",    cJSON_CreateBool(1));

    root = cx_sw_env_new("report", payload);
    cx_sw_publish_json(cx_sw_topic_up_property, root, 0);
}

/* 心跳补发（v1.1 F08）：
 * 全量上报周期 ≤60s 时它本身就是心跳，不用再发；
 * 平台把 reportInterval 设成 300s 这类长周期时，中间每 60s 补一条轻量 heartbeat，
 * 否则平台按"90s 无上行"判离线。全量上报后从当前时刻重新计。 */
static void cx_sw_heartbeat_tick(void)
{
    qosa_uint32_t now_ms = cx_sw_now_ms32();
    qosa_uint32_t hb_ms  = (qosa_uint32_t)CX_SW_HB_INTERVAL_S * 1000;

    if (cx_sw_setting.report_interval != 0 &&
        cx_sw_setting.report_interval <= CX_SW_HB_INTERVAL_S)
    {
        return;
    }

    if (s_last_heartbeat_ms != 0 && (now_ms - s_last_heartbeat_ms) < hb_ms)
    {
        return;
    }

    s_last_heartbeat_ms = now_ms;
    cx_sw_report_heartbeat();
    mprintf("[sw_proto] heartbeat sent, reportInterval=%d\r\n", cx_sw_setting.report_interval);
}

/* extra 会被本函数接管（可能为 NULL）；num_key 非空时在该层附一个数值字段 */
static void cx_sw_emit_event_ex(const char *type, const char *level, const char *desc,
                                const char *num_key, double num_val, cJSON *extra)
{
    cJSON *payload = cJSON_CreateObject();
    cJSON *root;

    cJSON_AddItemToObject(payload, "type",        cJSON_CreateString(type ? type : "unknown"));
    cJSON_AddItemToObject(payload, "level",       cJSON_CreateString(level ? level : "info"));
    cJSON_AddItemToObject(payload, "description", cJSON_CreateString(desc ? desc : ""));

    if (num_key != QOSA_NULL)
    {
        cJSON_AddItemToObject(payload, num_key, cJSON_CreateNumber(num_val));
    }

    if (extra == QOSA_NULL)
    {
        extra = cJSON_CreateObject();
    }
    cJSON_AddItemToObject(payload, "extra", extra);

    root = cx_sw_env_new("event", payload);
    cx_sw_publish_json(cx_sw_topic_up_event, root, 1);
}

void cx_sw_report_event(const char *type, const char *level, const char *desc)
{
    cx_sw_emit_event_ex(type, level, desc, QOSA_NULL, 0, QOSA_NULL);
}

void cx_sw_report_alarm(int alarm_index)
{
    const char *type = "manualSwitch";
    const char *level = "warning";
    const char *desc = "";

    if (alarm_index >= 0 && alarm_index < 20)
    {
        desc = alarm_define[alarm_index];
    }

    switch (alarm_index)
    {
        case ALARM_POWER_OFF:   type = "powerOff";     level = "critical"; break;
        case ALARM_UNCAP_OPEN:
        case ALARM_UNCAP_CLOSE: type = "manualSwitch"; level = "info";     break;
        case ALARM_SOS:         type = "manualSwitch"; level = "warning";  break;
        default:                type = "manualSwitch"; level = "info";     break;
    }

    cx_sw_report_event(type, level, desc);
}

/*===========================================================================
 * 上行：应答 / 请求
 *==========================================================================*/
static void cx_sw_send_response(const char *req_id, const char *method,
                                int code, const char *message, cJSON *data)
{
    cJSON *payload = cJSON_CreateObject();
    cJSON *root;

    if (req_id != QOSA_NULL && req_id[0] != '\0')
    {
        cJSON_AddItemToObject(payload, "reqMsgId", cJSON_CreateString(req_id));
    }
    if (method != QOSA_NULL)
    {
        cJSON_AddItemToObject(payload, "method", cJSON_CreateString(method));
    }
    cJSON_AddItemToObject(payload, "code",    cJSON_CreateNumber(code));
    cJSON_AddItemToObject(payload, "message", cJSON_CreateString(message ? message : ""));
    if (data != QOSA_NULL)
    {
        cJSON_AddItemToObject(payload, "data", data);
    }

    root = cx_sw_env_new("response", payload);
    cx_sw_publish_json(cx_sw_topic_up_response, root, 1);
}

void cx_sw_request_server(const char *type)
{
    cJSON *payload = cJSON_CreateObject();
    cJSON *root;

    cJSON_AddItemToObject(payload, "type",   cJSON_CreateString(type ? type : "getAll"));
    cJSON_AddItemToObject(payload, "params", cJSON_CreateObject());

    root = cx_sw_env_new("request", payload);
    cx_sw_publish_json(cx_sw_topic_up_response, root, 1);
}

/*===========================================================================
 * 定时任务 JSON
 *==========================================================================*/
static const char *cx_sw_mode_str(qosa_uint8_t mode)
{
    switch (mode)
    {
        case CX_SW_MODE_WEEKLY: return "weekly";
        case CX_SW_MODE_ONCE:   return "once";
        default:                return "daily";
    }
}

static qosa_uint8_t cx_sw_mode_val(const char *str)
{
    if (str == QOSA_NULL) return CX_SW_MODE_DAILY;
    if (strcmp(str, "weekly") == 0) return CX_SW_MODE_WEEKLY;
    if (strcmp(str, "once") == 0) return CX_SW_MODE_ONCE;
    return CX_SW_MODE_DAILY;
}

static cJSON *cx_sw_timer_to_json(const cx_sw_timer_t *t)
{
    cJSON *j = cJSON_CreateObject();
    cJSON *days;
    int i;

    cJSON_AddItemToObject(j, "id",     cJSON_CreateNumber(t->id));
    cJSON_AddItemToObject(j, "enable", cJSON_CreateBool(t->enable));
    cJSON_AddItemToObject(j, "name",   cJSON_CreateString(t->name));
    cJSON_AddItemToObject(j, "action", cJSON_CreateString(t->action ? "on" : "off"));
    cJSON_AddItemToObject(j, "mode",   cJSON_CreateString(cx_sw_mode_str(t->mode)));
    cJSON_AddItemToObject(j, "time",   cJSON_CreateString(t->time_str));

    days = cJSON_CreateArray();
    if (t->mode == CX_SW_MODE_WEEKLY)
    {
        for (i = 0; i < t->day_cnt && i < 7; i++)
        {
            cJSON_AddItemToArray(days, cJSON_CreateNumber(t->days[i]));
        }
    }
    cJSON_AddItemToObject(j, "days", days);

    cJSON_AddItemToObject(j, "expireTime",
                          cJSON_CreateNumber((double)cx_sw_ms_join(t->expire_ms_h, t->expire_ms_l)));
    return j;
}

static cJSON *cx_sw_timers_to_json(void)
{
    cJSON *arr = cJSON_CreateArray();
    int i;

    for (i = 0; i < s_timer_count; i++)
    {
        cJSON_AddItemToArray(arr, cx_sw_timer_to_json(&s_timers[i]));
    }
    return arr;
}

static const char *cx_sw_poweron_str(qosa_uint8_t v)
{
    switch (v)
    {
        case CX_SW_POWERON_ON:   return "on";
        case CX_SW_POWERON_OFF:  return "off";
        default:                 return "last";
    }
}

static const char *cx_sw_ledmode_str(qosa_uint8_t v)
{
    switch (v)
    {
        case CX_SW_LEDMODE_ALWAYS_ON:  return "always_on";
        case CX_SW_LEDMODE_ALWAYS_OFF: return "always_off";
        case CX_SW_LEDMODE_INVERT:     return "invert";
        default:                       return "relay";
    }
}

static void cx_sw_setting_to_json(cJSON *parent)
{
    /* v1.0 字段 */
    cJSON_AddItemToObject(parent, "switch",                cJSON_CreateString(cx_sw_setting.switch_on ? "on" : "off"));
    cJSON_AddItemToObject(parent, "overCurrentThreshold",  cJSON_CreateNumber(cx_sw_round2(cx_sw_setting.over_current_th)));
    cJSON_AddItemToObject(parent, "overVoltageThreshold",  cJSON_CreateNumber(cx_sw_round2(cx_sw_setting.over_voltage_th)));
    cJSON_AddItemToObject(parent, "underVoltageThreshold", cJSON_CreateNumber(cx_sw_round2(cx_sw_setting.under_voltage_th)));
    cJSON_AddItemToObject(parent, "reportInterval",        cJSON_CreateNumber(cx_sw_setting.report_interval));
    cJSON_AddItemToObject(parent, "timezone",              cJSON_CreateString(cx_sw_setting.timezone));
    cJSON_AddItemToObject(parent, "autoRecover",           cJSON_CreateBool(cx_sw_setting.auto_recover));

    /* v1.1 字段 */
    cJSON_AddItemToObject(parent, "ocEnable",              cJSON_CreateBool(cx_sw_setting.oc_enable));
    cJSON_AddItemToObject(parent, "ovEnable",              cJSON_CreateBool(cx_sw_setting.ov_enable));
    cJSON_AddItemToObject(parent, "uvEnable",              cJSON_CreateBool(cx_sw_setting.uv_enable));
    cJSON_AddItemToObject(parent, "ratedPower",            cJSON_CreateNumber(cx_sw_setting.rated_power));
    cJSON_AddItemToObject(parent, "recoverTimes",          cJSON_CreateNumber(cx_sw_setting.recover_times));
    cJSON_AddItemToObject(parent, "recoverInterval",       cJSON_CreateNumber(cx_sw_setting.recover_interval));
    cJSON_AddItemToObject(parent, "powerOnState",          cJSON_CreateString(cx_sw_poweron_str(cx_sw_setting.power_on_state)));
    cJSON_AddItemToObject(parent, "powerOnDelay",          cJSON_CreateNumber(cx_sw_setting.power_on_delay));
    cJSON_AddItemToObject(parent, "ledMode",               cJSON_CreateString(cx_sw_ledmode_str(cx_sw_setting.led_mode)));
}

/* 保护运行态，放在 data.protect 里单独给出，方便平台对账 */
static cJSON *cx_sw_protect_to_json(void)
{
    cJSON *j = cJSON_CreateObject();

    cJSON_AddItemToObject(j, "protectState", cJSON_CreateString(cx_sw_protect_state_str()));
    cJSON_AddItemToObject(j, "tripReason",   cJSON_CreateString(cx_sw_trip_reason_str()));
    cJSON_AddItemToObject(j, "recoverCount", cJSON_CreateNumber(cx_sw_protect.recover_cnt));
    return j;
}

/* type: getTimers / getSetting / getAll / status */
static void cx_sw_send_data(const char *req_id, const char *type)
{
    cJSON *payload = cJSON_CreateObject();
    cJSON *data = cJSON_CreateObject();
    cJSON *root;

    cJSON_AddItemToObject(payload, "type", cJSON_CreateString(type));
    if (req_id != QOSA_NULL && req_id[0] != '\0')
    {
        cJSON_AddItemToObject(payload, "reqMsgId", cJSON_CreateString(req_id));
    }
    cJSON_AddItemToObject(payload, "code",    cJSON_CreateNumber(CX_SW_CODE_OK));
    cJSON_AddItemToObject(payload, "message", cJSON_CreateString("success"));

    if (strcmp(type, "getTimers") == 0)
    {
        cJSON_AddItemToObject(data, "timers", cx_sw_timers_to_json());
    }
    else if (strcmp(type, "getSetting") == 0)
    {
        cJSON *setting = cJSON_CreateObject();
        cx_sw_setting_to_json(setting);
        cJSON_AddItemToObject(data, "setting", setting);
        cJSON_AddItemToObject(data, "protect", cx_sw_protect_to_json());
    }
    else
    {
        cJSON *setting = cJSON_CreateObject();
        cx_sw_setting_to_json(setting);
        cJSON_AddItemToObject(data, "setting", setting);
        cJSON_AddItemToObject(data, "timers", cx_sw_timers_to_json());
        cJSON_AddItemToObject(data, "protect", cx_sw_protect_to_json());
    }

    cJSON_AddItemToObject(data, "serverTime", cJSON_CreateNumber((double)cx_sw_now_ms64()));
    cJSON_AddItemToObject(payload, "data", data);

    root = cx_sw_env_new("response", payload);
    cx_sw_publish_json(cx_sw_topic_up_response, root, 1);
}

void cx_sw_report_timers(void)
{
    cx_sw_send_data(QOSA_NULL, "getTimers");
}

void cx_sw_report_all(const char *type)
{
    cx_sw_send_data(QOSA_NULL, (type == QOSA_NULL) ? "getAll" : type);
}

/*===========================================================================
 * 保护与跳闸（v1.1）
 *==========================================================================*/
static void cx_sw_protect_save_and_report(void)
{
    cx_switch_proto_save();
    cx_sw_led_apply();
    cx_sw_report_property();
}

/* 进入锁定：不再自动重合，需 control{type:"reset"} 或本地短按复位 */
static void cx_sw_protect_lock(void)
{
    cJSON *extra;

    if (cx_sw_protect.state == CX_SW_PROTECT_LOCKED)
    {
        return;
    }

    cx_sw_protect.state = CX_SW_PROTECT_LOCKED;
    s_recover_pending = 0;

    extra = cJSON_CreateObject();
    cJSON_AddItemToObject(extra, "recoverCount",    cJSON_CreateNumber(cx_sw_protect.recover_cnt));
    cJSON_AddItemToObject(extra, "lastTripReason",  cJSON_CreateString(cx_sw_trip_reason_str()));

    cx_sw_emit_event_ex("tripLocked", "critical", "recovery attempts exhausted, locked",
                        QOSA_NULL, 0, extra);

    mprintf("[sw_proto] protect LOCKED (reason=%s, recover=%d)\r\n",
            cx_sw_trip_reason_str(), cx_sw_protect.recover_cnt);

    cx_sw_protect_save_and_report();
}

/* 跳闸：分闸 + 事件 + 上报，并按重合闸策略排定恢复时间 */
static void cx_sw_trip(qosa_uint8_t reason, const char *desc, const char *num_key, double num_val)
{
    cJSON *extra;
    qosa_uint32_t up = cx_sw_up_ms();
    qosa_uint32_t delay_s;

    /* 已经分闸且已处于保护态，不重复跳闸（避免 1s 节拍刷事件） */
    if (cx_sw_protect.state != CX_SW_PROTECT_NORMAL)
    {
        return;
    }

    cx_sw_protect.state  = CX_SW_PROTECT_TRIPPED;
    cx_sw_protect.reason = reason;
    s_recover_retry      = 0;

    /* 跳闸就是断开继电器：先落状态再发事件，保证平台看到事件时状态已一致 */
    cx_sw_switch_set(0, "protect");

    extra = cJSON_CreateObject();
    cJSON_AddItemToObject(extra, "tripReason", cJSON_CreateString(cx_sw_reason_code(reason)));

    cx_sw_emit_event_ex(cx_sw_reason_code(reason), "critical", desc, num_key, num_val, extra);

    mprintf("[sw_proto] protect TRIP reason=%s\r\n", cx_sw_reason_code(reason));

    /* 先把 tripped 状态报出去（协议 4.6.4 的序列是 tripped -> 再 locked），
     * 再决定是排重合闸还是直接锁定。*/
    cx_sw_protect_save_and_report();

    /* 重合闸策略：recoverTimes=0 或本小时次数已用尽 -> 直接锁定 */
    if (cx_sw_setting.recover_times == 0 || cx_sw_setting.auto_recover == 0)
    {
        cx_sw_protect_lock();
        return;
    }

    if (cx_sw_protect.recover_cnt >= cx_sw_setting.recover_times)
    {
        cx_sw_protect_lock();
        return;
    }

    /* 第 n 次重合闸延时 n × recoverInterval，避免故障反复冲击触点 */
    delay_s = (qosa_uint32_t)(cx_sw_protect.recover_cnt + 1) * cx_sw_setting.recover_interval;
    s_recover_pending = 1;
    s_recover_at_ms   = up + delay_s * 1000;

    mprintf("[sw_proto] recover scheduled in %ds (count=%d)\r\n",
            (int)delay_s, cx_sw_protect.recover_cnt + 1);
}

/* 到点重合闸 */
static void cx_sw_recover_tick(qosa_uint32_t up)
{
    if (!s_recover_pending || !cx_sw_upto(up, s_recover_at_ms))
    {
        return;
    }

    s_recover_pending = 0;
    cx_sw_protect.recover_cnt++;
    cx_sw_protect.state = CX_SW_PROTECT_NORMAL;

    cx_sw_switch_set(1, "recover");

    {
        cJSON *extra = cJSON_CreateObject();
        cJSON_AddItemToObject(extra, "recoverCount", cJSON_CreateNumber(cx_sw_protect.recover_cnt));
        cJSON_AddItemToObject(extra, "tripReason",   cJSON_CreateString(cx_sw_trip_reason_str()));
        cx_sw_emit_event_ex("recover", "warning", "auto reclose done", QOSA_NULL, 0, extra);
    }

    mprintf("[sw_proto] recover done, count=%d\r\n", cx_sw_protect.recover_cnt);

    /* 已恢复正常：清掉跳闸原因，否则 normal 状态下仍会一直上报上一轮的 overPower/overTemp。
     * 事件里已经带过 tripReason，历史原因不会丢。 */
    cx_sw_protect.reason = CX_SW_TRIP_NONE;

    cx_sw_protect_save_and_report();
}

/* 只改状态，不发报文：供 control 处理按"应答->事件->上报"顺序自行编排 */
static void cx_sw_protect_clear(void)
{
    cx_sw_protect.state = CX_SW_PROTECT_NORMAL;
    cx_sw_protect.reason = CX_SW_TRIP_NONE;
    cx_sw_protect.recover_cnt = 0;
    s_recover_pending = 0;
    s_recover_retry = 0;
    cx_sw_switch_set(0, "reset");
}

int cx_sw_protect_reset(const char *source)
{
    int was = cx_sw_protect.state;

    /* 正常态不动作：复位是"恢复被保护断开的负载"，不是"断电" */
    if (was == CX_SW_PROTECT_NORMAL)
    {
        return 0;
    }

    cx_sw_protect_clear();
    cx_switch_proto_save();

    {
        cJSON *extra = cJSON_CreateObject();
        cJSON_AddItemToObject(extra, "source",     cJSON_CreateString(source ? source : "unknown"));
        cJSON_AddItemToObject(extra, "tripReason", cJSON_CreateString(cx_sw_trip_reason_str()));
        cJSON_AddItemToObject(extra, "from",       cJSON_CreateString(was == CX_SW_PROTECT_LOCKED ? "locked" : "tripped"));
        cx_sw_emit_event_ex("manualReset", "info", "protect reset", QOSA_NULL, 0, extra);
    }

    mprintf("[sw_proto] protect reset by %s (was %d)\r\n", source ? source : "-", was);

    cx_sw_led_apply();
    cx_sw_report_property();
    return 0;
}

/* 1s 节拍：连续越限达窗口才动作，避免浪涌与电网波动误跳 */
static void cx_sw_protect_tick(void)
{
    cx_sw_power_t p;
    qosa_uint32_t hour;
    int over_power_limit;

    /* 每小时复位重合闸计数 */
    hour = cx_sw_hour_key();
    if (hour != 0 && cx_sw_protect.hour_key != hour)
    {
        cx_sw_protect.hour_key = hour;
        if (cx_sw_protect.recover_cnt != 0)
        {
            cx_sw_protect.recover_cnt = 0;
            cx_switch_proto_save();
        }
    }

    cx_sw_power_read(&p);

    /* 无有效采样时不做判定，同时清窗口，避免恢复采样后立刻误跳 */
    if (!p.valid || !cx_sw_setting.switch_on)
    {
        s_win_current = 0;
        s_win_over_voltage = 0;
        s_win_under_voltage = 0;
        s_win_over_power = 0;
        s_under_voltage_alarmed = 0;
        return;
    }

    if (cx_sw_protect.state != CX_SW_PROTECT_NORMAL)
    {
        return;     /* 已跳闸/锁定：只由重合闸流程处理 */
    }

    /* 过流 */
    if (cx_sw_setting.oc_enable && p.current > cx_sw_setting.over_current_th)
    {
        if (++s_win_current >= CX_SW_WIN_CURRENT)
        {
            s_win_current = 0;
            cx_sw_trip(CX_SW_TRIP_OVER_CURRENT, "over current, tripped", "current", cx_sw_round2(p.current));
            return;
        }
    }
    else
    {
        s_win_current = 0;
    }

    /* 过压 */
    if (cx_sw_setting.ov_enable && p.voltage > cx_sw_setting.over_voltage_th)
    {
        if (++s_win_over_voltage >= CX_SW_WIN_VOLTAGE)
        {
            s_win_over_voltage = 0;
            cx_sw_trip(CX_SW_TRIP_OVER_VOLTAGE, "over voltage, tripped", "voltage", cx_sw_round2(p.voltage));
            return;
        }
    }
    else
    {
        s_win_over_voltage = 0;
    }

    /* 超功率：ratedPower=0 表示不判定 */
    over_power_limit = (cx_sw_setting.rated_power > 0) ? (int)cx_sw_setting.rated_power : 0;
    if (over_power_limit > 0 && p.power > (float)over_power_limit * 1.1f)
    {
        if (++s_win_over_power >= CX_SW_WIN_POWER)
        {
            s_win_over_power = 0;
            cx_sw_trip(CX_SW_TRIP_OVER_POWER, "over power, tripped", "power", cx_sw_round2(p.power));
            return;
        }
    }
    else
    {
        s_win_over_power = 0;
    }

    /* 欠压：仅告警，不跳闸；状态变化时上报一次，恢复后允许再次告警 */
    if (cx_sw_setting.uv_enable && p.voltage < cx_sw_setting.under_voltage_th)
    {
        if (++s_win_under_voltage >= CX_SW_WIN_UNDER_VOLTAGE && !s_under_voltage_alarmed)
        {
            s_under_voltage_alarmed = 1;
            cx_sw_emit_event_ex("underVoltage", "warning", "under voltage (alarm only)",
                                "voltage", cx_sw_round2(p.voltage), QOSA_NULL);
            mprintf("[sw_proto] under voltage alarm\r\n");
        }
    }
    else
    {
        s_win_under_voltage = 0;
        s_under_voltage_alarmed = 0;
    }
}

/*===========================================================================
 * 上电状态（v1.1）
 *==========================================================================*/
static int cx_sw_poweron_target(void)
{
    /* 上次处于保护态（跳闸未恢复 / 已锁定）：上电后一律保持分闸，不能带故障合闸 */
    if (cx_sw_protect.state != CX_SW_PROTECT_NORMAL)
    {
        return 0;
    }

    switch (cx_sw_setting.power_on_state)
    {
        case CX_SW_POWERON_ON:  return 1;
        case CX_SW_POWERON_OFF: return 0;
        default:                return s_poweron_last_switch ? 1 : 0;   /* last：断电前状态 */
    }
}

static void cx_sw_poweron_apply(void)
{
    int target = cx_sw_poweron_target();

    mprintf("[sw_proto] power-on state=%s -> %s\r\n",
            cx_sw_poweron_str(cx_sw_setting.power_on_state), target ? "on" : "off");

    cx_sw_switch_set(target, "power-on");
    cx_sw_report_property();
}

/*===========================================================================
 * 下行：设置解析
 *==========================================================================*/
static float cx_sw_clampf(float v, float lo, float hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static int cx_sw_clampi(int v, int lo, int hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

/* setting 只覆盖报文中出现的字段，未出现的保持原值（协议 4.5.3 兼容约定） */
static void cx_sw_apply_setting(cJSON *setting)
{
    cJSON *it;

    if (cx_sw_jtype(setting) != cJSON_Object)
    {
        return;
    }

    if ((it = cJSON_GetObjectItem(setting, "switch")) && cx_sw_jtype(it) == cJSON_String)
    {
        int on = (strcmp(it->valuestring, "on") == 0) ? 1 : 0;

        /* 保护锁定/跳闸期间不允许通过 setting 强行合闸 */
        if (on && cx_sw_protect.state != CX_SW_PROTECT_NORMAL)
        {
            mprintf("[sw_proto] setting.switch=on rejected, protect=%s\r\n", cx_sw_protect_state_str());
        }
        else
        {
            cx_sw_switch_set(on, "setting");
        }
    }
    if ((it = cJSON_GetObjectItem(setting, "overCurrentThreshold")) && cx_sw_jtype(it) == cJSON_Number)
    {
        cx_sw_setting.over_current_th = cx_sw_clampf((float)it->valuedouble, 0.1f, 200.0f);
    }
    if ((it = cJSON_GetObjectItem(setting, "overVoltageThreshold")) && cx_sw_jtype(it) == cJSON_Number)
    {
        cx_sw_setting.over_voltage_th = cx_sw_clampf((float)it->valuedouble, 100.0f, 400.0f);
    }
    if ((it = cJSON_GetObjectItem(setting, "underVoltageThreshold")) && cx_sw_jtype(it) == cJSON_Number)
    {
        cx_sw_setting.under_voltage_th = cx_sw_clampf((float)it->valuedouble, 50.0f, 250.0f);
    }
    if ((it = cJSON_GetObjectItem(setting, "reportInterval")) && cx_sw_jtype(it) == cJSON_Number)
    {
        cx_sw_setting.report_interval = (qosa_uint16_t)cx_sw_clampi(it->valueint, 5, 3600);
    }
    if ((it = cJSON_GetObjectItem(setting, "timezone")) && cx_sw_jtype(it) == cJSON_String)
    {
        strncpy(cx_sw_setting.timezone, it->valuestring, sizeof(cx_sw_setting.timezone) - 1);
        cx_sw_setting.timezone[sizeof(cx_sw_setting.timezone) - 1] = '\0';
    }
    if ((it = cJSON_GetObjectItem(setting, "autoRecover")))
    {
        cx_sw_setting.auto_recover = (cx_sw_jtype(it) == cJSON_True) ? 1 : 0;
    }

    /* ---- v1.1 ---- */
    if ((it = cJSON_GetObjectItem(setting, "ocEnable")))
    {
        cx_sw_setting.oc_enable = (cx_sw_jtype(it) == cJSON_True) ? 1 : 0;
    }
    if ((it = cJSON_GetObjectItem(setting, "ovEnable")))
    {
        cx_sw_setting.ov_enable = (cx_sw_jtype(it) == cJSON_True) ? 1 : 0;
    }
    if ((it = cJSON_GetObjectItem(setting, "uvEnable")))
    {
        cx_sw_setting.uv_enable = (cx_sw_jtype(it) == cJSON_True) ? 1 : 0;
    }
    if ((it = cJSON_GetObjectItem(setting, "ratedPower")) && cx_sw_jtype(it) == cJSON_Number)
    {
        cx_sw_setting.rated_power = (qosa_uint16_t)cx_sw_clampi(it->valueint, 0, 30000);
    }
    if ((it = cJSON_GetObjectItem(setting, "recoverTimes")) && cx_sw_jtype(it) == cJSON_Number)
    {
        cx_sw_setting.recover_times = (qosa_uint8_t)cx_sw_clampi(it->valueint, 0, 10);
    }
    if ((it = cJSON_GetObjectItem(setting, "recoverInterval")) && cx_sw_jtype(it) == cJSON_Number)
    {
        cx_sw_setting.recover_interval = (qosa_uint16_t)cx_sw_clampi(it->valueint, 5, 600);
    }
    if ((it = cJSON_GetObjectItem(setting, "powerOnState")) && cx_sw_jtype(it) == cJSON_String)
    {
        if (strcmp(it->valuestring, "on") == 0)
        {
            cx_sw_setting.power_on_state = CX_SW_POWERON_ON;
        }
        else if (strcmp(it->valuestring, "off") == 0)
        {
            cx_sw_setting.power_on_state = CX_SW_POWERON_OFF;
        }
        else
        {
            cx_sw_setting.power_on_state = CX_SW_POWERON_LAST;
        }
    }
    if ((it = cJSON_GetObjectItem(setting, "powerOnDelay")) && cx_sw_jtype(it) == cJSON_Number)
    {
        cx_sw_setting.power_on_delay = (qosa_uint16_t)cx_sw_clampi(it->valueint, 0, 120);
    }
    if ((it = cJSON_GetObjectItem(setting, "ledMode")) && cx_sw_jtype(it) == cJSON_String)
    {
        if (strcmp(it->valuestring, "always_on") == 0)
        {
            cx_sw_setting.led_mode = CX_SW_LEDMODE_ALWAYS_ON;
        }
        else if (strcmp(it->valuestring, "always_off") == 0)
        {
            cx_sw_setting.led_mode = CX_SW_LEDMODE_ALWAYS_OFF;
        }
        else if (strcmp(it->valuestring, "invert") == 0)
        {
            cx_sw_setting.led_mode = CX_SW_LEDMODE_INVERT;
        }
        else
        {
            cx_sw_setting.led_mode = CX_SW_LEDMODE_RELAY;
        }
        cx_sw_led_apply();
    }
}

static int cx_sw_parse_onoff(cJSON *item, int *out);

static void cx_sw_parse_timer(cJSON *jt, cx_sw_timer_t *t)
{
    cJSON *it;

    memset(t, 0, sizeof(*t));
    t->enable = 1;          /* 平台未显式给 enable 时按启用处理 */

    if ((it = cJSON_GetObjectItem(jt, "id")) && cx_sw_jtype(it) == cJSON_Number)
    {
        t->id = (qosa_uint8_t)((it->valueint < 1) ? 1 : ((it->valueint > 255) ? 255 : it->valueint));
    }
    if ((it = cJSON_GetObjectItem(jt, "enable")))
    {
        int en = 1;
        if (cx_sw_parse_onoff(it, &en))
        {
            t->enable = (qosa_uint8_t)en;
        }
    }
    if ((it = cJSON_GetObjectItem(jt, "name")) && cx_sw_jtype(it) == cJSON_String)
    {
        strncpy(t->name, it->valuestring, sizeof(t->name) - 1);
    }
    if ((it = cJSON_GetObjectItem(jt, "action")))
    {
        int act = 0;
        if (cx_sw_parse_onoff(it, &act))
        {
            t->action = (qosa_uint8_t)act;
        }
    }
    if ((it = cJSON_GetObjectItem(jt, "mode")) && cx_sw_jtype(it) == cJSON_String)
    {
        t->mode = cx_sw_mode_val(it->valuestring);
    }
    if ((it = cJSON_GetObjectItem(jt, "time")) && cx_sw_jtype(it) == cJSON_String)
    {
        strncpy(t->time_str, it->valuestring, sizeof(t->time_str) - 1);
    }
    else if ((it = cJSON_GetObjectItem(jt, "time")) && cx_sw_jtype(it) == cJSON_Number)
    {
        /* 也接受分钟数或 HHMM 数字：540 / 900 -> "09:00" */
        int v = it->valueint;
        if (v >= 0 && v < 1440)
        {
            snprintf(t->time_str, sizeof(t->time_str), "%02d:%02d", v / 60, v % 60);
        }
        else if (v >= 0 && v <= 2359 && (v % 100) < 60)
        {
            snprintf(t->time_str, sizeof(t->time_str), "%02d:%02d", v / 100, v % 100);
        }
    }
    if ((it = cJSON_GetObjectItem(jt, "expireTime")) && cx_sw_jtype(it) == cJSON_Number)
    {
        /* 必须读 valuedouble：毫秒时间戳超过 int 范围 */
        cx_sw_ms_split((qosa_uint64_t)it->valuedouble, &t->expire_ms_h, &t->expire_ms_l);
    }
    if ((it = cJSON_GetObjectItem(jt, "days")) && cx_sw_jtype(it) == cJSON_Array)
    {
        int n = cJSON_GetArraySize(it);
        int i;
        for (i = 0; i < n && t->day_cnt < 7; i++)
        {
            cJSON *d = cJSON_GetArrayItem(it, i);
            int day = -1;

            if (cx_sw_jtype(d) == cJSON_Number)
            {
                day = d->valueint;
            }
            else if (cx_sw_jtype(d) == cJSON_String && d->valuestring != QOSA_NULL)
            {
                day = atoi(d->valuestring);     /* "1".."7" 也接受 */
            }

            if (day >= 1 && day <= 7)
            {
                t->days[t->day_cnt++] = (qosa_uint8_t)day;
            }
        }
    }

    /* mode 缺省时按字段特征推断，避免平台只给 days/expireTime 时被当成 daily */
    if (cJSON_GetObjectItem(jt, "mode") == QOSA_NULL)
    {
        if (t->expire_ms_h != 0 || t->expire_ms_l != 0)
        {
            t->mode = CX_SW_MODE_ONCE;
        }
        else if (t->day_cnt > 0)
        {
            t->mode = CX_SW_MODE_WEEKLY;
        }
        else
        {
            t->mode = CX_SW_MODE_DAILY;
        }
    }
}

static int cx_sw_find_timer(int id)
{
    int i;
    for (i = 0; i < s_timer_count; i++)
    {
        if (s_timers[i].id == id)
        {
            return i;
        }
    }
    return -1;
}

/*===========================================================================
 * 下行：指令处理
 *==========================================================================*/
/* 开关量解析：平台可能下发 "on"/"off"、true/false，也可能给 1/0。
 * 三种都要认，否则对接新平台时会出现"指令收到了但没动作"。*/
static int cx_sw_parse_onoff(cJSON *item, int *out)
{
    int t;

    if (item == QOSA_NULL || out == QOSA_NULL)
    {
        return 0;
    }

    t = cx_sw_jtype(item);

    if (t == cJSON_String)
    {
        const char *s = item->valuestring;

        if (s == QOSA_NULL)
        {
            return 0;
        }
        if (strcmp(s, "on") == 0 || strcmp(s, "ON") == 0 || strcmp(s, "On") == 0 ||
            strcmp(s, "1") == 0 || strcmp(s, "true") == 0 || strcmp(s, "open") == 0)
        {
            *out = 1;
            return 1;
        }
        if (strcmp(s, "off") == 0 || strcmp(s, "OFF") == 0 || strcmp(s, "Off") == 0 ||
            strcmp(s, "0") == 0 || strcmp(s, "false") == 0 || strcmp(s, "close") == 0)
        {
            *out = 0;
            return 1;
        }
        return 0;
    }

    if (t == cJSON_True)
    {
        *out = 1;
        return 1;
    }
    if (t == cJSON_False)
    {
        *out = 0;
        return 1;
    }
    if (t == cJSON_Number)
    {
        *out = (item->valueint != 0) ? 1 : 0;
        return 1;
    }

    return 0;
}

static cJSON *cx_sw_double_item(cJSON *obj, const char *key, double *out)
{
    cJSON *it = cJSON_GetObjectItem(obj, key);

    if (it != QOSA_NULL && cx_sw_jtype(it) == cJSON_Number)
    {
        if (out != QOSA_NULL)
        {
            *out = it->valuedouble;
        }
        return it;
    }
    return QOSA_NULL;
}

/* control{type:"switch"}：原有远程合分闸 */
static void cx_sw_control_switch(const char *req_id, cJSON *payload)
{
    cJSON *sw = cJSON_GetObjectItem(payload, "switch");
    cJSON *dl = cJSON_GetObjectItem(payload, "delay");
    cJSON *data;
    int target = 0;
    int delay_s = 0;

    if (sw == QOSA_NULL)
    {
        sw = cJSON_GetObjectItem(payload, "power");     /* 部分平台用 power 表示开关 */
    }

    if (!cx_sw_parse_onoff(sw, &target))
    {
        cx_sw_send_response(req_id, "control", CX_SW_CODE_PARAM, "switch field required", QOSA_NULL);
        return;
    }

    /* 保护锁定 / 重合闸窗口内拒绝合闸，要求先 reset（协议 4.6.2） */
    if (target == 1 && cx_sw_protect.state != CX_SW_PROTECT_NORMAL)
    {
        cJSON *d = cJSON_CreateObject();
        cJSON_AddItemToObject(d, "protectState", cJSON_CreateString(cx_sw_protect_state_str()));
        cJSON_AddItemToObject(d, "tripReason",   cJSON_CreateString(cx_sw_trip_reason_str()));
        cx_sw_send_response(req_id, "control", CX_SW_CODE_LOCKED,
                            "device in protect state, reset required", d);
        return;
    }

    if (cx_sw_jtype(dl) == cJSON_Number)
    {
        delay_s = dl->valueint;
    }
    else if (cx_sw_jtype(dl) == cJSON_String)
    {
        delay_s = atoi(dl->valuestring);
    }

    if (delay_s < 0) delay_s = 0;
    if (delay_s > 3600) delay_s = 3600;

    /* 远程指令优先：取消上电延时待执行动作（协议 4.7.2） */
    s_poweron_pending = 0;

    if (delay_s > 0)
    {
        s_delay_target = target;
        s_delay_at_ms = cx_sw_up_ms() + (qosa_uint32_t)delay_s * 1000;
        mprintf("[sw_proto] control delay %ds -> %d\r\n", delay_s, target);
    }
    else
    {
        cx_sw_switch_set(target, "remote");
    }

    data = cJSON_CreateObject();
    cJSON_AddItemToObject(data, "switch", cJSON_CreateString(target ? "on" : "off"));
    if (delay_s > 0)
    {
        cJSON_AddItemToObject(data, "delay", cJSON_CreateNumber(delay_s));
    }

    cx_sw_send_response(req_id, "control", CX_SW_CODE_OK, "success", data);

    if (delay_s == 0)
    {
        cx_sw_report_property();
    }
}

/* control{type:"reset"}：解除保护锁定 */
static void cx_sw_control_reset(const char *req_id)
{
    int from = cx_sw_protect.state;

    /* 幂等：本来就是 normal 就直接回成功，绝不能因为复位把正在运行的负载断掉 */
    if (from != CX_SW_PROTECT_NORMAL)
    {
        cx_sw_protect_clear();
        cx_switch_proto_save();
    }

    {
        cJSON *data = cJSON_CreateObject();
        cJSON_AddItemToObject(data, "protectState", cJSON_CreateString(cx_sw_protect_state_str()));
        cJSON_AddItemToObject(data, "switch",       cJSON_CreateString(cx_sw_setting.switch_on ? "on" : "off"));
        cJSON_AddItemToObject(data, "tripReason",   cJSON_CreateString(cx_sw_trip_reason_str()));
        cx_sw_send_response(req_id, "control", CX_SW_CODE_OK, "success", data);
    }

    if (from != CX_SW_PROTECT_NORMAL)
    {
        cJSON *extra = cJSON_CreateObject();
        cJSON_AddItemToObject(extra, "source",     cJSON_CreateString("remote"));
        cJSON_AddItemToObject(extra, "tripReason", cJSON_CreateString(cx_sw_trip_reason_str()));
        cJSON_AddItemToObject(extra, "from",       cJSON_CreateString(from == CX_SW_PROTECT_LOCKED ? "locked" : "tripped"));
        cx_sw_emit_event_ex("manualReset", "info", "protect reset", QOSA_NULL, 0, extra);
    }

    mprintf("[sw_proto] control reset, was %d\r\n", from);

    cx_sw_led_apply();
    cx_sw_report_property();
}

/* control{type:"energyClear"}：远程清零电量（换表/调试）。
 * 只改内存并打脏标志，flash 写入交给协议任务——MQTT 回调里直接写 flash 会阻塞重启。 */
static void cx_sw_control_energy_clear(const char *req_id)
{
    cx_sw_energy_reset();

    {
        cJSON *data = cJSON_CreateObject();
        cJSON_AddItemToObject(data, "energyToday", cJSON_CreateNumber(0));
        cJSON_AddItemToObject(data, "energyTotal", cJSON_CreateNumber(0));
        cx_sw_send_response(req_id, "control", CX_SW_CODE_OK, "success", data);
    }

    cx_sw_emit_event_ex("energyClear", "info", "energy counter cleared", QOSA_NULL, 0, QOSA_NULL);
}

/* control{type:"unbind"}：清绑定 token，保留定时表与阈值配置 */
static void cx_sw_control_unbind(const char *req_id)
{
    memset(s_bind_token, 0, sizeof(s_bind_token));
    cx_switch_proto_save();

    {
        cJSON *data = cJSON_CreateObject();
        cJSON_AddItemToObject(data, "unbound", cJSON_CreateBool(1));
        cx_sw_send_response(req_id, "control", CX_SW_CODE_OK, "success", data);
    }

    cx_sw_emit_event_ex("unbind", "info", "device unbound", QOSA_NULL, 0, QOSA_NULL);

    mprintf("[sw_proto] control unbind, timers kept=%d\r\n", s_timer_count);
}

/* control{type:"factoryReset"}：清配置与定时表 -> 回执 -> 2s 后重启 */
static void cx_sw_control_factory_reset(const char *req_id)
{
    /* productId 是 SKU 属性而非用户配置，恢复出厂后保留，
     * 否则 topic 变化会让设备在新主题上"消失"，平台再也找不到它。 */
    cx_sw_setting_default(&cx_sw_setting);
    cx_sw_protect_default(&cx_sw_protect);
    memset(s_bind_token, 0, sizeof(s_bind_token));
    s_timer_count = 0;
    s_recover_pending = 0;
    s_reboot_pending = 0;

    cx_sw_switch_set(0, "factory-reset");
    cx_switch_proto_save();

    {
        cJSON *data = cJSON_CreateObject();
        cJSON_AddItemToObject(data, "factoryReset", cJSON_CreateBool(1));
        cJSON_AddItemToObject(data, "rebootIn",     cJSON_CreateNumber(CX_SW_DEF_REBOOT_MS));
        cx_sw_send_response(req_id, "control", CX_SW_CODE_OK, "success", data);
    }

    cx_sw_emit_event_ex("factoryReset", "warning", "factory reset, rebooting", QOSA_NULL, 0, QOSA_NULL);

    s_reboot_pending = 1;
    s_reboot_at_ms = cx_sw_up_ms() + CX_SW_DEF_REBOOT_MS;

    mprintf("[sw_proto] control factoryReset, reboot in %dms\r\n", CX_SW_DEF_REBOOT_MS);
}

/* control{type:"simPower"}：调试注入电参量，仅 CX_SW_SIM_ENABLE=1 有效 */
static void cx_sw_control_sim_power(const char *req_id, cJSON *payload)
{
#if CX_SW_SIM_ENABLE
    cJSON *clr = cJSON_GetObjectItem(payload, "clear");
    double v = 0, i = 0, p = 0;
    cJSON *data;

    if (clr != QOSA_NULL && cx_sw_jtype(clr) == cJSON_True)
    {
        cx_sw_sim_clear();
    }
    else
    {
        cx_sw_double_item(payload, "voltage", &v);
        cx_sw_double_item(payload, "current", &i);
        cx_sw_double_item(payload, "power", &p);
        cx_sw_sim_set((float)v, (float)i, (float)p);
    }

    data = cJSON_CreateObject();
    {
        cx_sw_power_t sp;
        cx_sw_power_read(&sp);
        cJSON_AddItemToObject(data, "sim",         cJSON_CreateBool(cx_sw_sim_active() ? 1 : 0));
        cJSON_AddItemToObject(data, "valid",       cJSON_CreateBool(sp.valid ? 1 : 0));
        cJSON_AddItemToObject(data, "voltage",     cJSON_CreateNumber(cx_sw_round2(sp.voltage)));
        cJSON_AddItemToObject(data, "current",     cJSON_CreateNumber(cx_sw_round2(sp.current)));
        cJSON_AddItemToObject(data, "power",       cJSON_CreateNumber(cx_sw_round2(sp.power)));
    }

    cx_sw_send_response(req_id, "control", CX_SW_CODE_OK, "success", data);
    cx_sw_report_property();
#else
    (void)payload;
    cx_sw_send_response(req_id, "control", CX_SW_CODE_UNSUPPORTED, "sim disabled in this build", QOSA_NULL);
#endif
}

static void cx_sw_handle_control(const char *req_id, cJSON *payload)
{
    cJSON *type_it = cJSON_GetObjectItem(payload, "type");
    const char *type = (cx_sw_jtype(type_it) == cJSON_String) ? type_it->valuestring : "switch";

    if (strcmp(type, "switch") == 0)
    {
        cx_sw_control_switch(req_id, payload);
    }
    else if (strcmp(type, "reset") == 0)
    {
        cx_sw_control_reset(req_id);
    }
    else if (strcmp(type, "unbind") == 0)
    {
        cx_sw_control_unbind(req_id);
    }
    else if (strcmp(type, "factoryReset") == 0)
    {
        cx_sw_control_factory_reset(req_id);
    }
    else if (strcmp(type, "energyClear") == 0)
    {
        cx_sw_control_energy_clear(req_id);
    }
    else if (strcmp(type, "simPower") == 0)
    {
        cx_sw_control_sim_power(req_id, payload);
    }
    else
    {
        cx_sw_send_response(req_id, "control", CX_SW_CODE_UNSUPPORTED, "unsupported control type", QOSA_NULL);
    }
}

static void cx_sw_handle_set_timers(const char *req_id, cJSON *payload)
{
    cJSON *act = cJSON_GetObjectItem(payload, "action");
    cJSON *tarr = cJSON_GetObjectItem(payload, "timers");
    const char *action = (cx_sw_jtype(act) == cJSON_String) ? act->valuestring : "replace";
    cJSON *data;
    int n = 0;
    int i;
    int code = CX_SW_CODE_OK;
    const char *msg = "success";

    if (strcmp(action, "clear") == 0)
    {
        s_timer_count = 0;
        cx_switch_proto_save();

        data = cJSON_CreateObject();
        cJSON_AddItemToObject(data, "count", cJSON_CreateNumber(0));
        cx_sw_send_response(req_id, "setTimers", CX_SW_CODE_OK, "success", data);
        cx_sw_report_timers();
        return;
    }

    if (cx_sw_jtype(tarr) != cJSON_Array)
    {
        cx_sw_send_response(req_id, "setTimers", CX_SW_CODE_PARAM, "timers array required", QOSA_NULL);
        return;
    }

    n = cJSON_GetArraySize(tarr);

    if (strcmp(action, "replace") == 0)
    {
        if (n > CX_SW_MAX_TIMERS)
        {
            cx_sw_send_response(req_id, "setTimers", CX_SW_CODE_TIMER_FULL, "too many timers", QOSA_NULL);
            return;
        }
        s_timer_count = 0;
        for (i = 0; i < n; i++)
        {
            cx_sw_parse_timer(cJSON_GetArrayItem(tarr, i), &s_timers[s_timer_count]);
            s_timer_count++;
        }
    }
    else if (strcmp(action, "add") == 0)
    {
        if (s_timer_count + n > CX_SW_MAX_TIMERS)
        {
            cx_sw_send_response(req_id, "setTimers", CX_SW_CODE_TIMER_FULL, "timer pool full", QOSA_NULL);
            return;
        }
        for (i = 0; i < n; i++)
        {
            cx_sw_parse_timer(cJSON_GetArrayItem(tarr, i), &s_timers[s_timer_count]);
            s_timer_count++;
        }
    }
    else if (strcmp(action, "update") == 0)
    {
        for (i = 0; i < n; i++)
        {
            cx_sw_timer_t tmp;
            int idx;

            cx_sw_parse_timer(cJSON_GetArrayItem(tarr, i), &tmp);
            idx = cx_sw_find_timer(tmp.id);
            if (idx < 0)
            {
                code = CX_SW_CODE_TIMER_NOID;
                msg  = "timer id not found";
                continue;
            }
            tmp.last_fire_key = 0;
            s_timers[idx] = tmp;
        }
    }
    else if (strcmp(action, "delete") == 0)
    {
        for (i = 0; i < n; i++)
        {
            cJSON *t = cJSON_GetArrayItem(tarr, i);
            cJSON *id = cJSON_GetObjectItem(t, "id");
            int idx;

            if (cx_sw_jtype(id) != cJSON_Number)
            {
                continue;
            }
            idx = cx_sw_find_timer(id->valueint);
            if (idx < 0)
            {
                code = CX_SW_CODE_TIMER_NOID;
                msg  = "timer id not found";
                continue;
            }
            /* 后项前移覆盖 */
            for (; idx < s_timer_count - 1; idx++)
            {
                s_timers[idx] = s_timers[idx + 1];
            }
            s_timer_count--;
        }
    }
    else
    {
        cx_sw_send_response(req_id, "setTimers", CX_SW_CODE_UNSUPPORTED, "unsupported action", QOSA_NULL);
        return;
    }

    cx_switch_proto_save();

    data = cJSON_CreateObject();
    cJSON_AddItemToObject(data, "count", cJSON_CreateNumber(s_timer_count));
    cx_sw_send_response(req_id, "setTimers", code, msg, data);

    /* 按协议约定：成功后主动再上报一次完整定时列表，服务端以此为准 */
    if (code == CX_SW_CODE_OK)
    {
        cx_sw_report_timers();
    }
}

static void cx_sw_handle_get(const char *req_id, cJSON *payload)
{
    cJSON *t = cJSON_GetObjectItem(payload, "type");
    const char *type = (cx_sw_jtype(t) == cJSON_String) ? t->valuestring : "all";

    if (strcmp(type, "timers") == 0)
    {
        cx_sw_send_data(req_id, "getTimers");
    }
    else if (strcmp(type, "setting") == 0)
    {
        cx_sw_send_data(req_id, "getSetting");
    }
    else if (strcmp(type, "status") == 0)
    {
        /* 实时状态用属性上报，同时给一条应答 */
        cx_sw_report_property();
        cx_sw_send_response(req_id, "get", CX_SW_CODE_OK, "success", QOSA_NULL);
    }
    else
    {
        cx_sw_send_data(req_id, "getAll");
    }
}

/* 服务器对设备 request 的应答：应用配置与定时列表、校时 */
static void cx_sw_handle_server_response(const char *req_id, cJSON *payload)
{
    cJSON *type_it = cJSON_GetObjectItem(payload, "type");
    cJSON *data = cJSON_GetObjectItem(payload, "data");
    cJSON *src = (cx_sw_jtype(data) == cJSON_Object) ? data : payload;
    cJSON *it;

    (void)req_id;

    if (cx_sw_jtype(payload) != cJSON_Object)
    {
        return;
    }

    if ((it = cJSON_GetObjectItem(src, "setting")) && cx_sw_jtype(it) == cJSON_Object)
    {
        cx_sw_apply_setting(it);
    }

    if ((it = cJSON_GetObjectItem(src, "timers")) && cx_sw_jtype(it) == cJSON_Array)
    {
        int n = cJSON_GetArraySize(it);
        int i;

        if (n <= CX_SW_MAX_TIMERS)
        {
            s_timer_count = 0;
            for (i = 0; i < n; i++)
            {
                cx_sw_parse_timer(cJSON_GetArrayItem(it, i), &s_timers[s_timer_count]);
                s_timer_count++;
            }
        }
    }

    /* 校时：serverTime 为毫秒 */
    if ((it = cJSON_GetObjectItem(src, "serverTime")) && cx_sw_jtype(it) == cJSON_Number)
    {
        qosa_time_t sec = (qosa_time_t)(it->valuedouble / 1000.0);
        if (sec > 1600000000)
        {
            qosa_rtc_set_time(sec);
            mprintf("[sw_proto] time sync -> %ld\r\n", (long)sec);
        }
    }

    cx_switch_proto_save();

    mprintf("[sw_proto] server response applied, type=%s timers=%d\r\n",
            (cx_sw_jtype(type_it) == cJSON_String) ? type_it->valuestring : "-", s_timer_count);
}

/*===========================================================================
 * 下行入口
 *==========================================================================*/
static int cx_sw_dedup_check(const char *msg_id)
{
    int i;

    if (msg_id == QOSA_NULL || msg_id[0] == '\0')
    {
        return 0;
    }

    for (i = 0; i < CX_SW_DEDUP_NUM; i++)
    {
        if (s_dedup_ids[i][0] != '\0' && strcmp(s_dedup_ids[i], msg_id) == 0)
        {
            return 1;   /* 重复消息 */
        }
    }

    strncpy(s_dedup_ids[s_dedup_idx], msg_id, sizeof(s_dedup_ids[0]) - 1);
    s_dedup_ids[s_dedup_idx][sizeof(s_dedup_ids[0]) - 1] = '\0';
    s_dedup_idx = (s_dedup_idx + 1) % CX_SW_DEDUP_NUM;

    return 0;
}

void cx_sw_on_downlink(const char *topic, const char *json, int len)
{
    cJSON *root;
    cJSON *payload;
    cJSON *method_it;
    cJSON *msg_id_it;
    const char *method;
    const char *msg_id;

    (void)len;

    if (json == QOSA_NULL)
    {
        return;
    }

    /* 平台联调时，这一行是排查"指令没反应"的唯一依据，先原样打出来 */
    mprintf("[sw_proto] down rx [%s] %s\r\n",
            (topic != QOSA_NULL) ? topic : "-", json);

    root = cJSON_Parse(json);
    if (root == QOSA_NULL)
    {
        mprintf("[sw_proto] downlink json parse failed\r\n");
        return;
    }

    method_it = cJSON_GetObjectItem(root, "method");
    if (cx_sw_jtype(method_it) != cJSON_String)
    {
        /* 非本协议报文直接忽略，避免误驱动继电器 */
        mprintf("[sw_proto] downlink without method, ignored\r\n");
        cJSON_Delete(root);
        return;
    }
    method = method_it->valuestring;

    msg_id_it = cJSON_GetObjectItem(root, "msgId");
    msg_id = (cx_sw_jtype(msg_id_it) == cJSON_String) ? msg_id_it->valuestring : QOSA_NULL;

    if (cx_sw_dedup_check(msg_id))
    {
        mprintf("[sw_proto] duplicate msgId %s, dropped\r\n", msg_id);
        cJSON_Delete(root);
        return;
    }

    payload = cJSON_GetObjectItem(root, "payload");
    if (cx_sw_jtype(payload) != cJSON_Object)
    {
        payload = root;
    }

    mprintf("[sw_proto] downlink method=%s msgId=%s\r\n", method, msg_id ? msg_id : "-");

    if (strcmp(method, "control") == 0)
    {
        cx_sw_handle_control(msg_id, payload);
    }
    else if (strcmp(method, "setTimers") == 0)
    {
        cx_sw_handle_set_timers(msg_id, payload);
    }
    else if (strcmp(method, "get") == 0)
    {
        cx_sw_handle_get(msg_id, payload);
    }
    else if (strcmp(method, "response") == 0)
    {
        cx_sw_handle_server_response(msg_id, payload);
    }
    else
    {
        cx_sw_send_response(msg_id, method, CX_SW_CODE_UNSUPPORTED, "unsupported method", QOSA_NULL);
    }

    cJSON_Delete(root);
}

/*===========================================================================
 * 定时任务引擎（本地 RTC 驱动，断网不影响）
 *==========================================================================*/
static qosa_uint32_t cx_sw_fire_key(const struct tm *tm_now)
{
    return (qosa_uint32_t)((((tm_now->tm_mon + 1) * 100 + tm_now->tm_mday) * 100 + tm_now->tm_hour) * 100 + tm_now->tm_min);
}

/* 解析 "HH:MM"，成功返回 1 */
static int cx_sw_parse_hhmm(const char *s, int *hh, int *mm)
{
    if (s == QOSA_NULL || strlen(s) < 4)
    {
        return 0;
    }
    if (sscanf(s, "%d:%d", hh, mm) != 2)
    {
        return 0;
    }
    return (*hh >= 0 && *hh < 24 && *mm >= 0 && *mm < 60) ? 1 : 0;
}

/* 解析 "yyyyMMddHHmmss"，与当前时间比较，返回 1 表示已到点 */
static int cx_sw_once_reached(const char *s, const struct tm *tm_now)
{
    int y = 0, mo = 0, d = 0, hh = 0, mi = 0, ss = 0;
    int now_key, tgt_key;

    if (s == QOSA_NULL || strlen(s) < 12)
    {
        return 0;
    }
    if (sscanf(s, "%4d%2d%2d%2d%2d%2d", &y, &mo, &d, &hh, &mi, &ss) < 5)
    {
        return 0;
    }

    now_key = (((tm_now->tm_year + 1900) * 100 + (tm_now->tm_mon + 1)) * 100 + tm_now->tm_mday) * 10000
              + tm_now->tm_hour * 100 + tm_now->tm_min;
    tgt_key = ((y * 100 + mo) * 100 + d) * 10000 + hh * 100 + mi;

    return (now_key >= tgt_key) ? 1 : 0;
}

static int cx_sw_timer_due(cx_sw_timer_t *t, const struct tm *tm_now, qosa_uint32_t fire_key)
{
    int hh = 0, mm = 0;
    int wday;
    int i;

    if (!t->enable)
    {
        return 0;
    }

    /* 过期检查 */
    if (t->expire_ms_h != 0 || t->expire_ms_l != 0)
    {
        if (cx_sw_now_ms64() > cx_sw_ms_join(t->expire_ms_h, t->expire_ms_l))
        {
            return 0;
        }
    }

    if (t->mode == CX_SW_MODE_ONCE)
    {
        if (cx_sw_once_reached(t->time_str, tm_now) && t->last_fire_key != 0xFFFFFFFFu)
        {
            t->last_fire_key = 0xFFFFFFFFu;   /* 单次任务只触发一次 */
            return 1;
        }
        return 0;
    }

    if (!cx_sw_parse_hhmm(t->time_str, &hh, &mm))
    {
        return 0;
    }
    if (tm_now->tm_hour != hh || tm_now->tm_min != mm)
    {
        return 0;
    }
    if (t->last_fire_key == fire_key)
    {
        return 0;   /* 同一分钟已触发 */
    }

    if (t->mode == CX_SW_MODE_WEEKLY)
    {
        /* tm_wday: 0=周日 → 协议 1=周一…7=周日 */
        wday = ((tm_now->tm_wday + 6) % 7) + 1;
        for (i = 0; i < t->day_cnt; i++)
        {
            if (t->days[i] == wday)
            {
                break;
            }
        }
        if (i >= t->day_cnt)
        {
            return 0;   /* 今天不在生效星期内 */
        }
    }

    t->last_fire_key = fire_key;
    return 1;
}

/* 不依赖校时的部分：上电延时、control 延时、保护判定、延时重启 */
static void cx_sw_uptime_tick(qosa_uint32_t up)
{
    /* 恢复出厂后的延时重启 */
    if (s_reboot_pending && cx_sw_upto(up, s_reboot_at_ms))
    {
        s_reboot_pending = 0;
        mprintf("[sw_proto] factory reset done, rebooting\r\n");
        qosa_power_reset(QOSA_RESET_NORMAL);
        return;
    }

    /* 上电状态延时吸合 */
    if (s_poweron_pending && cx_sw_upto(up, s_poweron_at_ms))
    {
        s_poweron_pending = 0;
        cx_sw_poweron_apply();
    }

    /* control 延时执行 */
    if (s_delay_target >= 0 && cx_sw_upto(up, s_delay_at_ms))
    {
        int target = s_delay_target;
        s_delay_target = -1;
        cx_sw_switch_set(target, "remote-delay");
        cx_sw_report_property();
    }

    /* 保护判定与重合闸 */
    cx_sw_protect_tick();
    cx_sw_recover_tick(up);
}

void cx_sw_timer_tick(void)
{
    time_t now = time(NULL);
    struct tm tm_now;
    qosa_uint32_t fire_key;
    int i;
    int changed = 0;

    cx_sw_uptime_tick(cx_sw_up_ms());

    /* 时间未同步（早于 1973 年）时不执行 RTC 定时，避免误动作；
     * 上电延时/保护判定用 uptime，不受这里影响。 */
    if (now < 100000000)
    {
        return;
    }

    cx_sw_localtime_tz(now, &tm_now);
    fire_key = cx_sw_fire_key(&tm_now);

    /* 定时任务 */
    for (i = 0; i < s_timer_count; i++)
    {
        if (cx_sw_timer_due(&s_timers[i], &tm_now, fire_key))
        {
            char tname[48];

            /* 事件里带上任务标识，平台才知道是哪条定时触发的；
             * 平台没给 name 时用 id + 动作 + 时间兜底 */
            if (s_timers[i].name[0] != '\0')
            {
                snprintf(tname, sizeof(tname), "%s", s_timers[i].name);
            }
            else
            {
                snprintf(tname, sizeof(tname), "timer%d %s %s",
                         s_timers[i].id, s_timers[i].action ? "on" : "off",
                         s_timers[i].time_str);
            }

            mprintf("[sw_proto] timer %d fire -> %s (%s)\r\n",
                    s_timers[i].id, s_timers[i].action ? "on" : "off", tname);

            cx_sw_switch_set(s_timers[i].action, "timer");
            changed = 1;

            cx_sw_report_event("timerTriggered", "info", tname);
            cx_switch_proto_save();
        }
    }

    if (changed)
    {
        cx_sw_report_property();
    }

    /* 周期属性上报，兼作心跳；与旧定时链路共用节流 */
    cx_sw_report_periodic();

    /* 周期设得比 60s 长时补轻量心跳，防止平台 90s 判离线 */
    cx_sw_heartbeat_tick();
}

static void cx_sw_timer_thread(void *arg)
{
    (void)arg;

    while (1)
    {
        qosa_task_sleep_sec(1);
        cx_sw_timer_tick();
    }
}

/*===========================================================================
 * 初始化
 *==========================================================================*/
void cx_switch_proto_init(void)
{
    if (qosa_mutex_create(&s_mutex) != QOSA_OK)
    {
        mprintf("[sw_proto] mutex create failed, continue without lock\r\n");
        s_mutex = QOSA_NULL;
    }

    cx_switch_proto_load();

    /* 上电自愈：正常态不该携带跳闸原因。
     * 旧固件会把 normal + 上一轮 overPower 一起存进 flash，导致一上电就报错。 */
    if (cx_sw_protect.state == CX_SW_PROTECT_NORMAL)
    {
        cx_sw_protect.reason = CX_SW_TRIP_NONE;
    }

    /* 先按当前 SN 建一次 topic，串口查询和断网期间的上报都有正确的主题 */
    cx_sw_topics_init(systemset.SN);

    cx_sw_hal_init();

    /* 断电前处于跳闸状态：重启后要接着走重合闸流程。
     * 否则设备会永远卡在 tripped——既不合闸、也不自动恢复、远程合闸还被 -8 拒掉。*/
    if (cx_sw_protect.state == CX_SW_PROTECT_TRIPPED)
    {
        if (cx_sw_setting.recover_times > 0 && cx_sw_setting.auto_recover &&
            cx_sw_protect.recover_cnt < cx_sw_setting.recover_times)
        {
            s_recover_pending = 1;
            s_recover_at_ms = cx_sw_up_ms() + (qosa_uint32_t)cx_sw_setting.recover_interval * 1000;
            mprintf("[sw_proto] resume tripped state, recover in %ds\r\n",
                    cx_sw_setting.recover_interval);
        }
        else
        {
            cx_sw_protect.state = CX_SW_PROTECT_LOCKED;
            mprintf("[sw_proto] resume tripped state -> locked\r\n");
        }
    }

    /* 上电先保持分闸，等 powerOnDelay 到点再按 powerOnState 动作，
     * 避免来电浪涌与瞬间负载冲击继电器触点。
     * 断电前状态在清零之前先留一份，powerOnState=last 要用它。*/
    s_poweron_last_switch = cx_sw_setting.switch_on;

    /* 保护态（跳闸未恢复 / 已锁定）：上电后保持分闸，交给重合闸流程或人工复位 */
    cx_sw_setting.switch_on = 0;
    cx_sw_relay_set(0);
    cx_sw_led_apply();

    if (cx_sw_protect.state != CX_SW_PROTECT_NORMAL)
    {
        /* 保护态下不做上电策略动作，避免与重合闸抢继电器 */
        mprintf("[sw_proto] power-on held off, protect=%s\r\n", cx_sw_protect_state_str());
    }
    else if (cx_sw_setting.power_on_delay == 0)
    {
        cx_sw_poweron_apply();
    }
    else
    {
        s_poweron_pending = 1;
        s_poweron_at_ms = cx_sw_up_ms() + (qosa_uint32_t)cx_sw_setting.power_on_delay * 1000;
        mprintf("[sw_proto] power-on delay %ds, state=%s\r\n",
                cx_sw_setting.power_on_delay, cx_sw_poweron_str(cx_sw_setting.power_on_state));
    }

    s_last_energy_ms = cx_sw_now_ms32();
    s_last_report_ms = 0;

    if (qosa_task_create(&s_timer_task, CX_SW_TASK_STACK, CX_SW_TASK_PRIO,
                         "cx_sw_timer", cx_sw_timer_thread, QOSA_NULL) != QOSA_OK)
    {
        mprintf("[sw_proto] timer task create failed\r\n");
    }

    mprintf("[sw_proto] init done, switch=%d interval=%d timers=%d protect=%d\r\n",
            cx_sw_setting.switch_on, cx_sw_setting.report_interval, s_timer_count,
            cx_sw_protect.state);
}
