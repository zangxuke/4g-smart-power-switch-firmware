
#ifndef __USER_MQTT__
#define __USER_MQTT__

#include "cx_system.h"


#define USER_MQTT_DEBUG             //

#define MQTT_YUN_COMPANY_NAME       "xxtopic"

#define AMC_PUB_LENGTH_MAX          (1024 * 5 + 50)
#define MQTT_MSG_WRITE_BUF_SIZE     (1024 * 5 + 50)
#define MQTT_MSG_READ_BUF_SIZE      (1024 * 3)
#define BT_DATA_BUF_SIZE            (1024 * 2)
#define WIFI_DATA_BUF_SIZE          (1024 + 256)
#define EEG_DATA_BUF_SIZE           (1024 * 5 + 50)


extern char mqtt_msg_read_buf[];                //  
extern char mqtt_msg_write_buf[];               //  
extern char mqtt_msg_pub[];                     // 
extern char mqtt_bt_msg_pub[];

extern int mqtt_bt_msg_len;

#define AIOT_TIMER_ID                 0x08
#define HEART_TIMER_ID                0x06
#define IOTDATA_TIMER_ID              0x04
#define LED_TIMER_ID                  0x10
#define AUD_RECODD_TIMER_ID           0x12


extern char global_imei[];
extern char global_imsi[];
extern char global_iccid[];


typedef enum
{
    MQTT_SLEEP_TIME_MS=5000U,
    MQTT_YIELD_TIME_MS=140000U,
    MQTT_YIELD_INTERVAL_MS=1000U,
    MQTT_REQUEST_TIMEOUT_MS=60000U,  //
    MQTT_KEEPALIVE_INTERVAL_MS=3600000U,
    IOTDATA_TIMER_MS=10000U,
    LED_TIMER_MS=1000U,
    AUD_RECORD_TIMER_MS=30000U,
} MQTT_TIEMS_T;



typedef enum
{
    USER_MQTT_GPRS_INIT = 0,             //
    USER_MQTT_PARMA_INIT,            //
    USER_MQTT_AUTH_INIT,             //
    USER_MQTT_CONNECTING,            //
    USER_MQTT_PUB_REGISTER_MSG,      //
    USER_MQTT_NO_SIGNEL,      //
    USER_MQTT_CLINT_OK,              //
} USER_MQTT_CLINT_STA_T;

typedef struct 
{
    qosa_uint32_t heartping;
}user_mqtt_info_t;

extern user_mqtt_info_t user_mqtt_info;
extern USER_MQTT_CLINT_STA_T    user_mqtt_clint_sta;
extern int user_mqtt_connect_flag;
extern user_mqtt_info_t user_mqtt_yeinfo; //


extern qosa_uint32_t Heart_T;
extern qosa_uint32_t IotData_T;

extern char global_imei[32];
extern char global_imsi[32];
extern char global_iccid[32];
extern char global_mode[32];

extern void MqttPubUserHeartData(void);
extern void Iotdata_Timer_Start(qosa_uint32_t TIMER_ID, qosa_uint32_t ms);
extern void MqttPubUserSensorData(void);
extern void MqttPubUserBTMacData(void);
extern void MqttPubUserBTData(void);
extern void MqttPubUserRegisterData(void);
extern void SendMsg2MainForMqttStart(void);
extern void cx_pthread_yield_func(int timeout);
extern void MqttPubUserReSensorData(qosa_int32_t index1, qosa_int32_t index2);
extern void Mqtt_InitConnect_Start(void);
extern void cx_mqtt_deint(void );
extern void MqttPubUserAlarmData(qosa_int32_t index);

/* 断路器协议发布通道：供协议层回调，topic 由 cx_switch_proto 维护 */
extern int  cx_mqtt_pub_buf(const char *topic, const char *payload, int len, int qos);

/*========================================================================
 *  MQTT 链路检测 / 自动重连
 *
 *  由 MQTT 任务每隔 CX_MQTT_MONITOR_TICK_MS 调一次 cx_mqtt_link_monitor()：
 *    - 已连接：巡检 SIM / 驻网 / PDP，掉线后自动断开重连
 *    - 未连接：SIM 未就绪则等待（拔卡场景），就绪后按退避间隔重连
 *========================================================================*/
#define CX_MQTT_MONITOR_TICK_MS       1000   /* 监控节拍 */
#define CX_MQTT_RELINK_DELAY_MS       3000   /* 检测到断链后，先等 3s 再重连 */
#define CX_MQTT_RETRY_MIN_MS          5000   /* 连接失败后的最小重试间隔 */
#define CX_MQTT_RETRY_MAX_MS          30000  /* 连接失败后的最大重试间隔 */
#define CX_MQTT_LINK_CHECK_PERIOD_MS  10000  /* 已连接时 SIM/驻网/PDP 巡检周期 */
#define CX_MQTT_ATTACH_WAIT_SEC       20     /* 重连时等待驻网的秒数 */
#define CX_MQTT_PUB_FAIL_LIMIT        3      /* 连续发布失败次数上限，超过即认为断链 */
#define CX_MQTT_NW_FAIL_LIMIT         3      /* 连续巡检不到驻网的次数上限 */

extern void cx_mqtt_enable(void);            /* 允许连接（收到启动消息后调用） */
extern void cx_mqtt_request_reconnect(void); /* 请求断开重连（改配置/改SN等） */
extern void cx_mqtt_link_monitor(void);      /* 链路巡检 + 自动重连（MQTT 任务内调用） */
extern int  cx_mqtt_link_alive(void);        /* 当前链路是否可用 */
extern void cx_mqtt_dump_state(const char *tag);  /* 调试：打印当前连接状态 */


#endif

