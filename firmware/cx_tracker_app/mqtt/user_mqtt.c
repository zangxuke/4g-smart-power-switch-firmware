/*================================================================
  Copyright (c) 2020 Quectel Wireless Solution, Co., Ltd.  All Rights Reserved.
  Quectel Wireless Solution Proprietary and Confidential.
=================================================================*/
/*=================================================================

                        EDIT HISTORY FOR MODULE

This section contains comments describing changes made to the module.
Notice that changes are listed in reverse chronological order.

WHEN              WHO         WHAT, WHERE, WHY
------------     -------     -------------------------------------------------------------------------------

=================================================================*/


#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "qosa_sys.h"
#include "qosa_network.h"
#include "qosa_sim.h"

#include "qosa_log.h"
#include "qosa_datacall.h"
#include "qosa_dev.h"
#include "qcm_mqtt.h"

#include "user_mqtt.h"
#include "cx_system.h"
#include "cx_uart.h"
#include "cx_flash.h"
#include "cx_datacall.h"
#include "cx_bt_zdzt.h"

#include "cx_mqtt_task.h"
#include "cx_auto_config.h"
#include "cJSON.h"
#include "cx_protocol_json.h"
#include "cx_quence_msg.h"
#include "cx_switch_proto.h"




#ifdef USER_MQTT_DEBUG
    #define user_mqtt_info(format, ...)  mprintf( "%s() %d " format "\r\n", __FUNCTION__, __LINE__,##__VA_ARGS__)
    #define user_mqtt_error(format, ...) mprintf( "[error]%s() %d " format "\r\n", /*__FILE__,*/ __FUNCTION__, __LINE__, ##__VA_ARGS__)
#else
    #define user_mqtt_info(format, ...)
    #define user_mqtt_error(format, ...)
#endif


#define SSL_ENABLE 0

char mqtt_msg_read_buf[MQTT_MSG_READ_BUF_SIZE];             // 接收缓冲
char mqtt_msg_write_buf[MQTT_MSG_WRITE_BUF_SIZE];           // 发送缓冲
char mqtt_msg_pub[AMC_PUB_LENGTH_MAX];                      // 发布缓冲
char mqtt_bt_msg_pub[BT_DATA_BUF_SIZE];

int mqtt_bt_msg_len = 0;


char global_imei[32];
char global_imsi[32];
char global_iccid[32];
char global_mode[32];

char g_will_topic[96];
char g_will_message[256];


user_mqtt_info_t user_mqtt_yeinfo; //业锟今部凤拷锟竭硷拷锟斤拷锟斤拷


int cx_profile_idx = 1;    //cid
uint8_t cx_nSim = 0;     //sid
extern int bt_msg_number;


#if CX_USE_CRT_BUFFER
char *cx_root_ca_crt_buffer= "-----BEGIN CERTIFICATE-----\r\n\
MIIEhDCCAuwCCQDuE1BpeAeMwzANBgkqhkiG9w0BAQsFADCBgjELMAkGA1UEBhMC\r\n\
Q04xCzAJBgNVBAgMAkFIMQswCQYDVQQHDAJIRjEQMA4GA1UECgwHUVVFQ1RFTDEL\r\n\
MAkGA1UECwwCU1QxFjAUBgNVBAMMDTExMi4zMS44NC4xNjQxIjAgBgkqhkiG9w0B\r\n\
CQEWE2VkZGllLnpoYW5nQHF1ZWN0ZWwwIBcNMjIwMTI1MDcyMzI3WhgPMjEyMjAx\r\n\
MDEwNzIzMjdaMIGCMQswCQYDVQQGEwJDTjELMAkGA1UECAwCQUgxCzAJBgNVBAcM\r\n\
AkhGMRAwDgYDVQQKDAdRVUVDVEVMMQswCQYDVQQLDAJTVDEWMBQGA1UEAwwNMTEy\r\n\
LjMxLjg0LjE2NDEiMCAGCSqGSIb3DQEJARYTZWRkaWUuemhhbmdAcXVlY3RlbDCC\r\n\
AaIwDQYJKoZIhvcNAQEBBQADggGPADCCAYoCggGBAMt3cjY0eLEDqv8Y7FomA+7N\r\n\
G5ztAbR7+P/WxjPlodqRDZ5HQORkfAr44gAZcWsKoo4DHTInwr9JBbBnETBMnL8+\r\n\
13h1PRp5CfwXKFvjppWYvBZfeTwhWQYbSMKINoS+d1Zl11jg/+ZbSd7Fi0bYq8ip\r\n\
Hbt30H+NANQZP1XQdsCf5/kvn+vXiP4EgJc56JQ9L6ALIF2Q6F3G/PTaYItg463N\r\n\
lv/S+eRi1VMDSs8Qc+DTlVwlgZZJdSlC8Yjr5pVqoyXm8ENKfSTrdhrLiKSWJTz9\r\n\
JUr04E7SJ+CoBAnLYNPHR2y0CFS/15aCa1JbK27ZJ/0cvBvzpWdkcgrDtKIcxNYM\r\n\
9QFPpehb1N4pgqi0NPhCkc/BasfmXUaTwM4ghhi4tQRptKMdTN/kdyC+V5a8Hyhb\r\n\
Nvw5qeJlLJKpgZ9X3HQzuKstKMkxLNuDIzK9TvO7zLowr+0BetUdllq+fDjXQM0M\r\n\
+9P3Xv2VmDwGRkmZ0IjYpDjm+qqGTFVLzzVwEqVD6wIDAQABMA0GCSqGSIb3DQEB\r\n\
CwUAA4IBgQAuNVwkBhd5nyWMmV/ESNxy59Sz+5FcesGclKjs4YocgcKbLD2bS+LN\r\n\
lKk6zenES7Cq6+l3NMAxxh/QhgHUCThAfREzfPXbmiicrUfaudN4YFivpoFwKIAs\r\n\
NczsL9S3FPbzAB4nLDATacc2BK0//aKMOU2t3KLNNomKbzlR+EW3wd0F1GoZ9SY6\r\n\
sCQeLa8Wp1KarOmbvgoFL/DAiTSqjjsU/Lq24dOCCctmG+qXRZxQa4npHD4xJwQJ\r\n\
qzA0JLu4n+DgoJftm1KpvB0wuzTn6M9+wnk5rv/fGc2t4Zra8B4prEReZZVfy65d\r\n\
cb8pBdb20Yrmznj+6DR50X/o/8Qzoyj9XpxtjwF23ql0XPYCI7kB03Ms9euP0btc\r\n\
HFacHapm0qBKx+vWy0V2Qf482OWSbewqaRbud44sErNoKqpqm02yN8PpsCywpFUj\r\n\
UC5G5DzxzYspMzQv/yidti0scMSKFObseZmNGlRYymCWhXnxmoCFjLpw5RnJSB2+\r\n\
cZ/1KFFHHZI=\r\n\
-----END CERTIFICATE-----";

char *cx_client_crt_buffer= "-----BEGIN CERTIFICATE-----\r\n\
MIIEhDCCAuwCCQDuE1BpeAeMwzANBgkqhkiG9w0BAQsFADCBgjELMAkGA1UEBhMC\r\n\
Q04xCzAJBgNVBAgMAkFIMQswCQYDVQQHDAJIRjEQMA4GA1UECgwHUVVFQ1RFTDEL\r\n\
MAkGA1UECwwCU1QxFjAUBgNVBAMMDTExMi4zMS44NC4xNjQxIjAgBgkqhkiG9w0B\r\n\
CQEWE2VkZGllLnpoYW5nQHF1ZWN0ZWwwIBcNMjIwMTI1MDcyMzI3WhgPMjEyMjAx\r\n\
MDEwNzIzMjdaMIGCMQswCQYDVQQGEwJDTjELMAkGA1UECAwCQUgxCzAJBgNVBAcM\r\n\
AkhGMRAwDgYDVQQKDAdRVUVDVEVMMQswCQYDVQQLDAJTVDEWMBQGA1UEAwwNMTEy\r\n\
LjMxLjg0LjE2NDEiMCAGCSqGSIb3DQEJARYTZWRkaWUuemhhbmdAcXVlY3RlbDCC\r\n\
AaIwDQYJKoZIhvcNAQEBBQADggGPADCCAYoCggGBAMt3cjY0eLEDqv8Y7FomA+7N\r\n\
G5ztAbR7+P/WxjPlodqRDZ5HQORkfAr44gAZcWsKoo4DHTInwr9JBbBnETBMnL8+\r\n\
13h1PRp5CfwXKFvjppWYvBZfeTwhWQYbSMKINoS+d1Zl11jg/+ZbSd7Fi0bYq8ip\r\n\
Hbt30H+NANQZP1XQdsCf5/kvn+vXiP4EgJc56JQ9L6ALIF2Q6F3G/PTaYItg463N\r\n\
lv/S+eRi1VMDSs8Qc+DTlVwlgZZJdSlC8Yjr5pVqoyXm8ENKfSTrdhrLiKSWJTz9\r\n\
JUr04E7SJ+CoBAnLYNPHR2y0CFS/15aCa1JbK27ZJ/0cvBvzpWdkcgrDtKIcxNYM\r\n\
9QFPpehb1N4pgqi0NPhCkc/BasfmXUaTwM4ghhi4tQRptKMdTN/kdyC+V5a8Hyhb\r\n\
Nvw5qeJlLJKpgZ9X3HQzuKstKMkxLNuDIzK9TvO7zLowr+0BetUdllq+fDjXQM0M\r\n\
+9P3Xv2VmDwGRkmZ0IjYpDjm+qqGTFVLzzVwEqVD6wIDAQABMA0GCSqGSIb3DQEB\r\n\
CwUAA4IBgQAuNVwkBhd5nyWMmV/ESNxy59Sz+5FcesGclKjs4YocgcKbLD2bS+LN\r\n\
lKk6zenES7Cq6+l3NMAxxh/QhgHUCThAfREzfPXbmiicrUfaudN4YFivpoFwKIAs\r\n\
NczsL9S3FPbzAB4nLDATacc2BK0//aKMOU2t3KLNNomKbzlR+EW3wd0F1GoZ9SY6\r\n\
sCQeLa8Wp1KarOmbvgoFL/DAiTSqjjsU/Lq24dOCCctmG+qXRZxQa4npHD4xJwQJ\r\n\
qzA0JLu4n+DgoJftm1KpvB0wuzTn6M9+wnk5rv/fGc2t4Zra8B4prEReZZVfy65d\r\n\
cb8pBdb20Yrmznj+6DR50X/o/8Qzoyj9XpxtjwF23ql0XPYCI7kB03Ms9euP0btc\r\n\
HFacHapm0qBKx+vWy0V2Qf482OWSbewqaRbud44sErNoKqpqm02yN8PpsCywpFUj\r\n\
UC5G5DzxzYspMzQv/yidti0scMSKFObseZmNGlRYymCWhXnxmoCFjLpw5RnJSB2+\r\n\
cZ/1KFFHHZI=\r\n\
-----END CERTIFICATE-----";

char *cx_client_key_buffer= "-----BEGIN RSA PRIVATE KEY-----\r\n\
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\r\n\
-----END RSA PRIVATE KEY-----";
#endif


/*
struct mqtt_ssl_config_t cx_quectel_ssl_cfg = {
.ssl_ctx_id = 1,
#if CX_USE_CRT_BUFFER
.verify_level = MQTT_SSL_VERIFY_SERVER_CLIENT,
.client_cert_type= QL_SSL_CLIENT_CERT_BUFFER,
.cacert_buffer = cx_root_ca_crt_buffer,
.client_cert_path = cx_client_crt_buffer,
.client_key_path = cx_client_key_buffer,
#else
.verify_level = MQTT_SSL_VERIFY_NONE,
.cacert_path = NULL,
.client_cert_path = NULL,
.client_key_path = NULL,
#endif            
.client_key_pwd = NULL,
.ssl_version = QL_SSL_VERSION_ALL,
.sni_enable = 0,
.ssl_negotiate_timeout = QL_SSL_NEGOTIATE_TIME_DEF,
.ignore_invalid_certsign = 0,
.ignore_multi_certchain_verify = 0,
.ignore_certitem = MBEDTLS_X509_BADCERT_NOT_TRUSTED|MBEDTLS_X509_BADCERT_EXPIRED|MBEDTLS_X509_BADCERT_FUTURE,
};*/
// 旧SDK的SSL配置结构体，新SDK使用 qcm_ssl_config_t
// 如果需要ssl 参考如下结构体进行配置
/* struct qcm_ssl_config_t
{
    qcm_ssl_version_type_e      ssl_version;
    qcm_ssl_transport_type_e    transport;
    int                         *ciphersuites;
    qcm_ssl_authmode_e          auth_mode;
    qosa_bool_t                 sni_enable;
    char                        *ca_cert_path[SSL_MAX_CA_CERT_CNT];
}*/



static volatile int  cx_mqtt_connected = 0;
static volatile int  cx_mqtt_tcp_opened = 0;  // TCP连接成功标志

/*==================== 链路巡检 / 自动重连状态 ====================*/
static volatile int  s_mqtt_enabled    = 0;   // 收到 MSG_IOT_TASK_START_MQTT 后才允许连接
static volatile int  s_force_reconnect = 0;   // 外部请求断开重连（改配置/改SN/音频重置等）
static volatile int  s_link_broken     = 0;   // 回调上报断链，由监控任务消费
static volatile int  s_pub_fail_cnt    = 0;   // 连续发布失败计数

static int           s_retry_delay_ms  = 0;   // 距下次重连尝试还要等多久
static int           s_retry_next_ms   = CX_MQTT_RETRY_MIN_MS;
static qosa_uint32_t s_link_check_ms   = 0;   // 链路巡检计时
static int           s_nw_fail_cnt     = 0;   // 连续巡检不到驻网的次数
static int           s_sim_missing     = 0;   // SIM 不在位（用于抑制重复日志）
static int           s_sim_check_cnt   = 0;   // 无卡时的查询降频计数

// MQTT回调函数 - 新SDK事件回调
static void cx_mqtt_event_cb(qcm_mqtt_client_event_e event_id, void *evt_param, void *user_param)
{
    user_mqtt_info("MQTT event: %d", event_id);
    
    switch(event_id)
    {
        case QCM_MQTT_CLIENT_OPEN_EVENT:
        {
            // TCP连接事件
            qcm_mqtt_common_resp_t *resp_ptr = (qcm_mqtt_common_resp_t *)evt_param;
            if(resp_ptr)
            {
                if(resp_ptr->result == QCM_MQTT_RES_OK)
                {
                    user_mqtt_info("MQTT TCP Connected Successfully");
                    cx_mqtt_tcp_opened = 1;
                    qosa_sem_release(cx_mqtt_sem);  // 通知TCP连接成功
                }
                else
                {
                    user_mqtt_error("MQTT TCP Connect Failed: %d", resp_ptr->result);
                    cx_mqtt_tcp_opened = 0;
                    qosa_sem_release(cx_mqtt_sem);  // 通知TCP连接失败
                }
                //qosa_free(resp_ptr);
            }
            break;
        }
        case QCM_MQTT_CLIENT_CONNECT_EVENT:
        {
            // MQTT协议连接事件（成功或失败通过result判断）
            qcm_mqtt_common_resp_t *conn_resp_ptr = (qcm_mqtt_common_resp_t *)evt_param;
            if(conn_resp_ptr)
            {
                if(conn_resp_ptr->result == QCM_MQTT_RES_OK)
                {
                    user_mqtt_info("MQTT Connected Successfully, protocol_code: %d", conn_resp_ptr->pocotrol_code);
                    cx_mqtt_connected = 1;
                    s_link_broken = 0;
                    s_pub_fail_cnt = 0;
                }
                else
                {
                    user_mqtt_error("MQTT Connect Failed: %d", conn_resp_ptr->result);
                    cx_mqtt_connected = 0;
                }
                qosa_sem_release(cx_mqtt_sem);
                qosa_free(conn_resp_ptr);
            }
            break;
        }
        case QCM_MQTT_CLIENT_DISCONNECT_EVENT:
        {
            // MQTT协议断开事件
            qcm_mqtt_common_resp_t *disc_resp_ptr = (qcm_mqtt_common_resp_t *)evt_param;
            if(disc_resp_ptr)
            {
                user_mqtt_error("MQTT Disconnected, result: %d", disc_resp_ptr->result);
                cx_mqtt_connected = 0;
                s_link_broken = 1;      // 通知监控任务尽快重连
                //qosa_free(disc_resp_ptr);
            }
            cx_mqtt_connected = 0;
            s_link_broken = 1;
            /* cx_mqtt_client_release() 会等这个信号量，不释放就要白等满 3s */
            qosa_sem_release(cx_mqtt_sem);
            break;
        }
        case QCM_MQTT_CLIENT_SUBSCRIBE_EVENT:
        {
            // 订阅事件
            qcm_mqtt_common_resp_t *sub_resp_ptr = (qcm_mqtt_common_resp_t *)evt_param;
            if(sub_resp_ptr)
            {
                if(sub_resp_ptr->result == QCM_MQTT_RES_OK)
                {
                    user_mqtt_info("MQTT Subscribe Success, msg_id: %d", sub_resp_ptr->msg_id);
                }
                else
                {
                    user_mqtt_error("MQTT Subscribe Failed, msg_id: %d, result: %d", sub_resp_ptr->msg_id, sub_resp_ptr->result);
                }
            }
            break;
        }
        case QCM_MQTT_CLIENT_SUBACK_EVENT:
        {
            // 订阅应答事件（SUBACK）
            qcm_mqtt_common_resp_t *suback_resp_ptr = (qcm_mqtt_common_resp_t *)evt_param;
            if(suback_resp_ptr)
            {
                if(suback_resp_ptr->result == QCM_MQTT_RES_OK)
                {
                    user_mqtt_info("MQTT SUBACK Success, msg_id: %d", suback_resp_ptr->msg_id);
                }
                else
                {
                    user_mqtt_error("MQTT SUBACK Failed, msg_id: %d, result: %d", suback_resp_ptr->msg_id, suback_resp_ptr->result);
                }
            }
            // 无论参数是否为空，都释放信号量，避免等待卡死
            qosa_sem_release(cx_mqtt_sem);
            break;
        }
        case QCM_MQTT_CLIENT_UNSUBSCRIBE_EVENT:
        {
            // 取消订阅事件
            qcm_mqtt_common_resp_t *unsub_resp_ptr = (qcm_mqtt_common_resp_t *)evt_param;
            if(unsub_resp_ptr)
            {
                if(unsub_resp_ptr->result == QCM_MQTT_RES_OK)
                {
                    user_mqtt_info("MQTT Unsubscribe Success, msg_id: %d", unsub_resp_ptr->msg_id);
                }
                qosa_sem_release(cx_mqtt_sem);
                //qosa_free(unsub_resp_ptr);
            }
            break;
        }
        case QCM_MQTT_CLIENT_UNSUBACK_EVENT:
        {
            // 取消订阅应答事件（UNSUBACK）
            qcm_mqtt_common_resp_t *unsuback_resp_ptr = (qcm_mqtt_common_resp_t *)evt_param;
            if(unsuback_resp_ptr)
            {
                if(unsuback_resp_ptr->result == QCM_MQTT_RES_OK)
                {
                    user_mqtt_info("MQTT UNSUBACK Success, msg_id: %d", unsuback_resp_ptr->msg_id);
                }
                else
                {
                    user_mqtt_error("MQTT UNSUBACK Failed, msg_id: %d, result: %d", unsuback_resp_ptr->msg_id, unsuback_resp_ptr->result);
                }
            }
            qosa_sem_release(cx_mqtt_sem);
            break;
        }
        case QCM_MQTT_CLIENT_PUBLISH_EVENT:
        {
            // 发布事件
            qcm_mqtt_common_resp_t *pub_resp_ptr = (qcm_mqtt_common_resp_t *)evt_param;
            if(pub_resp_ptr)
            {
                if(pub_resp_ptr->result == QCM_MQTT_RES_OK)
                {
                    user_mqtt_info("MQTT Publish Success, msg_id: %d", pub_resp_ptr->msg_id);
                }
                else
                {
                    user_mqtt_error("MQTT Publish Failed, msg_id: %d, result: %d", pub_resp_ptr->msg_id, pub_resp_ptr->result);
                }
                qosa_sem_release(cx_mqtt_sem);
                //qosa_free(pub_resp_ptr);
            }
            break;
        }
        case QCM_MQTT_CLIENT_NEW_MESSAGE_EVENT:
        {
            // 接收消息事件
            // 注意：evt_param 实际类型是 qcm_mqtt_common_resp_t*，其 data 指向 qcm_mqtt_new_msg_notify_t
            qcm_mqtt_common_resp_t *resp_ptr = (qcm_mqtt_common_resp_t *)evt_param;
            if (resp_ptr == QOSA_NULL)
            {
                user_mqtt_error("NEW_MESSAGE evt_param is NULL");
                break;
            }

            qcm_mqtt_new_msg_notify_t *new_msg_ptr = (qcm_mqtt_new_msg_notify_t *)resp_ptr->data;
            if (new_msg_ptr == QOSA_NULL)
            {
                user_mqtt_error("NEW_MESSAGE resp_ptr->data is NULL");
                qosa_free(resp_ptr);
                break;
            }

            user_mqtt_info("NEW_MESSAGE notify: client_id=%d store_id=%d wait_cnt=%u", (int)resp_ptr->client_id,
                           (int)new_msg_ptr->store_id, (unsigned int)qcm_mqtt_client_wait_read_cnt(resp_ptr->client_id));

            qcm_mqtt_recv_pub_t recv_pub;
            memset(&recv_pub, 0, sizeof(recv_pub));

            qcm_mqtt_eercode_e ret = qcm_mqtt_client_read_subcribe_message(resp_ptr->client_id, new_msg_ptr->store_id, &recv_pub);
            if (ret != QCM_MQTT_RES_OK)
            {
                user_mqtt_error("read_subcribe_message failed: %d", (int)ret);
            }
            else
            {
                user_mqtt_info("Received topic: %.*s", recv_pub.topic.data_len, recv_pub.topic.data_ptr);
                user_mqtt_info("Received payload(%d): %.*s", recv_pub.payload.data_len, recv_pub.payload.data_len, recv_pub.payload.data_ptr);

                // 注意：payload.data_ptr 可能不是以null结尾的字符串
                char *payload_str = qosa_malloc(recv_pub.payload.data_len + 1);
                if (payload_str)
                {
                    char topic_str[96] = {0};
                    int tlen = (int)recv_pub.topic.data_len;

                    if (tlen > (int)sizeof(topic_str) - 1)
                    {
                        tlen = (int)sizeof(topic_str) - 1;
                    }
                    if (tlen > 0 && recv_pub.topic.data_ptr != QOSA_NULL)
                    {
                        memcpy(topic_str, recv_pub.topic.data_ptr, (size_t)tlen);
                    }

                    memcpy(payload_str, recv_pub.payload.data_ptr, recv_pub.payload.data_len);
                    payload_str[recv_pub.payload.data_len] = '\0';
                    /* 断路器协议：按信封 method 分发，topic 仅用于日志与排错 */
                    cx_sw_on_downlink(topic_str, payload_str, (int)recv_pub.payload.data_len);
                    qosa_free(payload_str);
                }
                else
                {
                    user_mqtt_error("malloc payload_str failed, len = %u", (unsigned int)recv_pub.payload.data_len);
                }

                qcm_mqtt_free_data(&recv_pub.topic);
                qcm_mqtt_free_data(&recv_pub.payload);
            }

            // 释放 SDK 分配的通知结构体
            if (resp_ptr->data != QOSA_NULL) {
                qosa_free(resp_ptr->data);
            }
            qosa_free(resp_ptr);

            break;
        }
        case QCM_MQTT_CLIENT_CLOSE_EVENT:
        {
            // TCP关闭事件
            qcm_mqtt_common_resp_t *common_resp_ptr = (qcm_mqtt_common_resp_t *)evt_param;
            if(common_resp_ptr)
            {
                cx_uart_log("MQTT TCP Closed, result: %d", common_resp_ptr->result);
                cx_mqtt_connected = 0;
                cx_mqtt_tcp_opened = 0;
                s_link_broken = 1;      // 通知监控任务尽快重连
                //qosa_free(common_resp_ptr);
            }
            break;
        }
        case QCM_MQTT_CLIENT_STATE_EVENT:
        {
            /* 状态事件 = 非主动断开时上报的关闭原因。
             * 注意：evt_param 是 qcm_mqtt_common_resp_t，关闭原因在它的 data 里，
             * 原来直接强转 evt_param 读到的不是 close_cause。*/
            qcm_mqtt_common_resp_t *state_resp = (qcm_mqtt_common_resp_t *)evt_param;
            int state_cause = -1;

            if(state_resp && state_resp->data)
            {
                state_cause = (int)((qcm_mqtt_close_cause_t *)state_resp->data)->close_cause;
            }
            mprintf("[mqtt] state event, close_cause=%d\r\n", state_cause);
            cx_mqtt_connected = 0;
            s_link_broken = 1;          // 通知监控任务尽快重连
            /* 必须释放信号量：SDK 在断开时不会发 CONNECT/SUBACK 事件，
             * 主流程会永久卡在 qosa_sem_wait(QOSA_WAIT_FOREVER) 里不再重连。*/
            qosa_sem_release(cx_mqtt_sem);
            break;
        }
        default:
            user_mqtt_info("MQTT Unknown Event: %d", event_id);
            break;
    }
}

qosa_uint8_t cx_mqtt_client_id = 0;

USER_MQTT_CLINT_STA_T    user_mqtt_clint_sta = USER_MQTT_GPRS_INIT;            //

int user_mqtt_connect_flag = 0;


/*================================================================
 * 链路巡检 / 自动重连
 *================================================================*/

/* 清空信号量里残留的计数。
 * 事件回调在多个事件里都会 release，如果不在每次等待前清掉，
 * qosa_sem_wait 会被上一轮的残留信号立刻唤醒，导致误判连接结果。*/
static void cx_mqtt_sem_reset(void)
{
    int i;

    for(i = 0; i < 32; i++)
    {
        if(qosa_sem_wait(cx_mqtt_sem, QOSA_NO_WAIT) != 0)
        {
            break;
        }
    }
}

/* 关闭并释放当前客户端，回到"未连接"状态。
 * 所有断开动作都收敛到这里，保证不会残留客户端句柄。*/
static void cx_mqtt_client_release(void)
{
    if(cx_mqtt_client_id != 0)
    {
        if(cx_mqtt_connected)
        {
            qcm_mqtt_disc_config_t disc_config;
            memset(&disc_config, 0, sizeof(disc_config));
            cx_mqtt_sem_reset();
            if(qcm_mqtt_client_disconnect(cx_mqtt_client_id, &disc_config) == QCM_MQTT_RES_OK)
            {
                qosa_sem_wait(cx_mqtt_sem, 3000);   // 等 DISCONNECT 事件，超时也继续
            }
        }

        qcm_mqtt_client_close(cx_mqtt_client_id);
        user_mqtt_info("mqtt client released, id=%d", cx_mqtt_client_id);
        cx_mqtt_client_id = 0;
    }

    cx_mqtt_connected   = 0;
    cx_mqtt_tcp_opened  = 0;
    user_mqtt_connect_flag = 0;

    s_link_broken  = 0;
    s_pub_fail_cnt = 0;
    s_nw_fail_cnt  = 0;
    s_link_check_ms = 0;
}

/* 允许 MQTT 连接（收到 MSG_IOT_TASK_START_MQTT 后调用） */
void cx_mqtt_enable(void)
{
    s_mqtt_enabled = 1;
}

/* 调试用：打印当前连接状态（TEMP，定位完可删） */
void cx_mqtt_dump_state(const char *tag)
{
    int ins = -1, sst = -1, rd = -1;

    cx_sim_debug_snapshot(&ins, &sst, &rd);

    cx_uart_log("[dbg]%s en=%d sta=%d conn=%d tcp=%d brk=%d pubfail=%d sn=%d sim=%d reg=%d pdp=%d ins=%d sst=%d rd=%d",
                tag ? tag : "",
                s_mqtt_enabled, (int)user_mqtt_clint_sta,
                (int)cx_mqtt_connected, (int)cx_mqtt_tcp_opened,
                s_link_broken, s_pub_fail_cnt,
                (int)systemset.snuser,
                cx_sim_is_ready(), cx_nw_is_registered(), cx_datacall_is_active(),
                ins, sst, rd);
}

/* 请求"断开 + 重连"。
 * 只置标志，真正的断开/重连由 MQTT 任务串行执行，
 * 避免音频/串口/协议线程跨线程操作 MQTT SDK。*/
void cx_mqtt_request_reconnect(void)
{
    s_mqtt_enabled    = 1;
    s_force_reconnect = 1;
}

/* 链路是否可用：连接标志 + 回调上报 + 发布结果 + SIM/驻网/PDP 周期巡检 */
int cx_mqtt_link_alive(void)
{
    if(user_mqtt_clint_sta != USER_MQTT_CLINT_OK)
    {
        return 0;
    }

    if(cx_mqtt_connected != 1)
    {
        return 0;
    }

    if(s_link_broken)
    {
        user_mqtt_error("link broken reported by event");
        return 0;
    }

    if(s_pub_fail_cnt >= CX_MQTT_PUB_FAIL_LIMIT)
    {
        user_mqtt_error("publish failed %d times continuously", s_pub_fail_cnt);
        return 0;
    }

    /* SIM / 驻网 / PDP 查询有一定开销，按 10s 周期做，不必每拍都查 */
    s_link_check_ms += CX_MQTT_MONITOR_TICK_MS;
    if(s_link_check_ms < CX_MQTT_LINK_CHECK_PERIOD_MS)
    {
        return 1;
    }
    s_link_check_ms = 0;

    if(!cx_sim_is_ready())
    {
        cx_uart_log("[mqtt] link check: SIM lost");
        return 0;
    }

    if(!cx_datacall_is_active())
    {
        cx_uart_log("[mqtt] link check: PDP inactive");
        return 0;
    }

    if(!cx_nw_is_registered())
    {
        s_nw_fail_cnt++;
        cx_uart_log("[mqtt] link check: not registered (%d/%d)", s_nw_fail_cnt, CX_MQTT_NW_FAIL_LIMIT);
        if(s_nw_fail_cnt >= CX_MQTT_NW_FAIL_LIMIT)
        {
            s_nw_fail_cnt = 0;
            return 0;
        }
    }
    else
    {
        s_nw_fail_cnt = 0;
    }

    return 1;
}

/* 监控主循环，由 MQTT 任务每 CX_MQTT_MONITOR_TICK_MS 调一次 */
void cx_mqtt_link_monitor(void)
{
    int sim_ready = cx_sim_is_ready();
    int reg_ok    = sim_ready ? cx_nw_is_registered() : 0;

    /* 网络恢复：SIM 就绪但长期注册不上时，cfun0->cfun1 让模组重新搜网。
     * 必须放在所有 return 之前，保证 MQTT 未使能时也在跑。*/
    cx_sim_recovery_tick(sim_ready && reg_ok);

    /* 1. 外部请求断开重连 */
    if(s_force_reconnect)
    {
        s_force_reconnect = 0;
        if((cx_mqtt_client_id != 0) || (user_mqtt_clint_sta == USER_MQTT_CLINT_OK))
        {
            user_mqtt_info("reconnect requested, release current client");
            cx_mqtt_client_release();
        }
        user_mqtt_clint_sta = USER_MQTT_GPRS_INIT;
        s_retry_delay_ms    = 0;
        s_retry_next_ms     = CX_MQTT_RETRY_MIN_MS;
    }

    if(!s_mqtt_enabled)
    {
        return;
    }

    /* 没写 SN 不联网，与 SendMsg2MainForMqttStart 的原有语义保持一致 */
    if(!systemset.snuser)
    {
        return;
    }

    /* 2. 已连接：做健康检查，掉线则断开并等待重连 */
    if(user_mqtt_clint_sta == USER_MQTT_CLINT_OK)
    {
        if(cx_mqtt_link_alive())
        {
            s_retry_delay_ms = 0;
            s_retry_next_ms  = CX_MQTT_RETRY_MIN_MS;
            return;
        }

        cx_uart_log("[mqtt] link lost, reconnect in %d ms", CX_MQTT_RELINK_DELAY_MS);
        cx_mqtt_client_release();
        user_mqtt_clint_sta = USER_MQTT_GPRS_INIT;
        s_retry_delay_ms    = CX_MQTT_RELINK_DELAY_MS;
        s_retry_next_ms     = CX_MQTT_RETRY_MIN_MS;

        /* 卡被拔掉：PDP 很可能残留假激活，重连前标记需要重新拨号 */
        if(!sim_ready)
        {
            cx_datacall_mark_pdp_stale();
        }
        return;
    }

    /* 3. 未连接：SIM 不在位就不拨号，等卡插回来（拔卡场景）。
     * 卡不在时把查询降频到 5s 一次，避免设备长期无卡空转 AT。*/
    if(s_sim_missing && (++s_sim_check_cnt < 5))
    {
        return;
    }
    s_sim_check_cnt = 0;

    if(!sim_ready)
    {
        if(!s_sim_missing)
        {
            s_sim_missing = 1;
            cx_datacall_mark_pdp_stale();
            cx_uart_log("[mqtt] SIM not ready, waiting for card insert");
        }
        s_retry_delay_ms = 0;
        return;
    }

    if(s_sim_missing)
    {
        s_sim_missing = 0;
        cx_uart_log("[mqtt] SIM ready again, resume connect");
        s_retry_next_ms = CX_MQTT_RETRY_MIN_MS;
    }

    /* 4. 退避计时未到，先等 */
    if(s_retry_delay_ms > 0)
    {
        s_retry_delay_ms -= CX_MQTT_MONITOR_TICK_MS;
        return;
    }

    /* 5. 发起连接 */
    cx_uart_log("[mqtt] connecting... (state=%d)", user_mqtt_clint_sta);
    Mqtt_InitConnect_Start();

    if(user_mqtt_clint_sta == USER_MQTT_CLINT_OK)
    {
        s_retry_delay_ms = 0;
        s_retry_next_ms  = CX_MQTT_RETRY_MIN_MS;
    }
    else
    {
        s_retry_delay_ms = s_retry_next_ms;
        s_retry_next_ms  = (s_retry_next_ms * 2 >= CX_MQTT_RETRY_MAX_MS)
                         ? CX_MQTT_RETRY_MAX_MS
                         : (s_retry_next_ms * 2);
        cx_uart_log("[mqtt] connect failed, retry in %d ms", s_retry_delay_ms);
    }
}


void cx_mqtt_deint(void)
{
    /* 真正的断开动作交给 MQTT 任务，避免跨线程操作 MQTT SDK */
    user_mqtt_info("mqtt deint -> request reconnect");
    cx_mqtt_request_reconnect();
}


/*!
 * @brief MQTT
 * \n
 *
 * @param NULL
 * @return NULL
 * \n
 * @see
 */
/*================================================================
 * Topic 初始化
 *   4gswitch/{productId}/{deviceId}/up/property
 *   ...
 * 拼装与维护统一放在 cx_switch_proto.c，这里只负责把设备 ID 传进去
 *================================================================*/
static void cx_mqtt_topic_init(void)
{
    cx_sw_topics_init(systemset.SN);

    mprintf("[mqtt] up/property  : %s\r\n", cx_sw_topic_up_property);
    mprintf("[mqtt] up/event     : %s\r\n", cx_sw_topic_up_event);
    mprintf("[mqtt] up/response  : %s\r\n", cx_sw_topic_up_response);
    mprintf("[mqtt] down/property: %s\r\n", cx_sw_topic_down_property);
    mprintf("[mqtt] down/request : %s\r\n", cx_sw_topic_down_request);
}




/*!
 * @brief 
 *
 * @param NULL
 * @return NULL
 * \n
 * @see
 */
void Mqtt_InitConnect_Start(void)
{
    int ret=0;

    char data[64] = {0};

    /* 每次尝试都从"检查网络"重新开始：
     * 拔插卡 / 断网恢复后需要重新拉起 PDP，不能沿用上一轮的中间状态。*/
    cx_mqtt_client_release();
    user_mqtt_clint_sta = USER_MQTT_GPRS_INIT;

    do {
        qosa_task_sleep_ms(100);

        switch (user_mqtt_clint_sta) {
            case USER_MQTT_NO_SIGNEL:
            case USER_MQTT_GPRS_INIT:
                /* SIM 不在位（拔卡）时不再空转拨号，直接交给监控任务等待 */
                if(!cx_sim_is_ready())
                {
                    user_mqtt_error("SIM not ready, abort connect");
                    user_mqtt_clint_sta = USER_MQTT_NO_SIGNEL;
                    goto connect_fail;
                }

                user_mqtt_info("check 4G Cat.1 net\r\n");
                ret = cx_datacall_register_ex(NULL, CX_MQTT_ATTACH_WAIT_SEC);
                if(ret != 0)
                {
                    user_mqtt_error("!!!MQTT GPRS CHECK ERROR!!!");
                    user_mqtt_clint_sta = USER_MQTT_NO_SIGNEL;
                    goto connect_fail;
                }
                user_mqtt_clint_sta = USER_MQTT_PARMA_INIT;
                break;
            case USER_MQTT_PARMA_INIT:
                user_mqtt_yeinfo.heartping=0;
                memset(global_imei,  0, 32);
                memset(data,0,sizeof(data));
                /*!
                // 获取IMEI - 新SDK: qosa_dev_get_sim_imei(sim_id, imei, &len)
                    */
                qosa_int32_t imei_len = 32;
                ret = qosa_dev_get_sim_imei(0, global_imei, &imei_len);
                if(ret == QOSA_DEV_ERRID_SUCCESS)
                {
                    global_imei[31]=0;
                    user_mqtt_info("qosa_dev_get_sim_imei:%s", global_imei);
                }
                
                /*!
                // 获取固件版本 - 新SDK: qosa_dev_get_firmware_version(firmware_version, &len)
                    */
                memset(data,0,sizeof(data));
                qosa_int32_t fw_len = sizeof(data);
                ret = qosa_dev_get_firmware_version(data, &fw_len);
                mprintf("qosa_dev_get_firmware_version:%s \n",data);
                
                /*!
                // 获取模块型号 - 新SDK: qosa_dev_get_model(model, &len)
                    */
                memset(data,0,sizeof(data));
                qosa_int32_t model_len = sizeof(data);
                ret = qosa_dev_get_model(data, &model_len);
                mprintf("qosa_dev_get_model:%s \n",data);
                
                /*!
                // 获取SN - 新SDK: qosa_dev_get_sn(SN, &len) 没有simid参数
                    */
                memset(data,0,sizeof(data));
                qosa_int32_t sn_len = sizeof(data);
                ret = qosa_dev_get_sn(data, &sn_len);
                mprintf("qosa_dev_get_sn:%s \n",data);

                /*!
                // 获取产品ID - 新SDK: qosa_dev_get_product_id(product_id, &len)
                    */
                memset(data,0,sizeof(data));
                qosa_int32_t pid_len = sizeof(data);
                ret = qosa_dev_get_product_id(data, &pid_len);
                mprintf("qosa_dev_get_product_id ret=%d; product_id:%s \n",ret,data);
                
                /*!
                // 获取IMSI - 新SDK: qosa_sim_read_imsi(simid, qosa_sim_imsi_t *)
                    */
                memset(global_imsi, 0, 32);
                memset(global_iccid, 0, 32);
                qosa_sim_imsi_t imsi_struct = {0};
                ret = qosa_sim_read_imsi(0, &imsi_struct);
                if(ret == QOSA_SIM_ERR_OK)
                {
                    strncpy(global_imsi, imsi_struct.imsi, 31);
                    global_imsi[31] = '\0';
                    mprintf("qosa_sim_read_imsi:%s\n",global_imsi);
                }
                
                /*!
                // 获取ICCID - 新SDK: qosa_sim_read_iccid(simid, qosa_sim_iccid_t *)
                    */
                qosa_sim_iccid_t iccid_struct = {0};
                ret = qosa_sim_read_iccid(0, &iccid_struct);
                if(ret == QOSA_SIM_ERR_OK)
                {
                    strncpy(global_iccid, iccid_struct.id, 31);
                    global_iccid[31] = '\0';
                    mprintf("qosa_sim_read_iccid:%s\n",global_iccid);
                }
                
                /*!
                // 获取电话号码 - 新SDK: qosa_sim_get_phonenumber(simid, qosa_sim_phonenumber_t *)
                    */
                memset(data,0,sizeof(data));
                qosa_sim_phonenumber_t phonenumber_struct = {0};
                ret = qosa_sim_get_phonenumber(0, &phonenumber_struct);
                if(ret == QOSA_SIM_ERR_OK && phonenumber_struct.num > 0)
                {
                    strncpy(data, phonenumber_struct.list[0].phone_number, sizeof(data) - 1);
                    mprintf("qosa_sim_get_phonenumber ret:%d, phonenumber:%s\n",ret,data);
                }
                else
                {
                    mprintf("qosa_sim_get_phonenumber ret:%d (no phone number)\n",ret);
                }

                /* 断路器协议：一次性生成 5 个 topic */
                cx_mqtt_topic_init();


                user_mqtt_clint_sta=USER_MQTT_AUTH_INIT;
                break;
            case USER_MQTT_AUTH_INIT:                                            //
                user_mqtt_info("USER_MQTT_AUTH_INIT");
                /*!
                // 新SDK不再需要 user_get_puser_info，直接进入连接状态
                // 连接信息将在 USER_MQTT_CONNECTING 阶段通过 qcm_mqtt_client_connect 传递
                    */
                user_mqtt_clint_sta=USER_MQTT_CONNECTING;
                break;
                
            case USER_MQTT_CONNECTING:                                //mqtt连接服务器
                user_mqtt_info("USER_MQTT_CONNECTING");

                /*!
                // 创建MQTT客户端
                    */
                cx_mqtt_client_id = qcm_mqtt_client_create();
                if(cx_mqtt_client_id == 0)
                {
                    user_mqtt_error("mqtt client create failed!!!!");
                    goto connect_fail;
                }
                user_mqtt_info("mqtt_client_id:%d", cx_mqtt_client_id);

                /*!
                // 初始化MQTT配置
                    */
                {
                    qcm_mqtt_config_t mqtt_cfg = {0};
                    char mqtt_server[128];
                    int mqtt_port;
                    qcm_mqtt_eercode_e mqtt_ret;
                    
                    /*!
                    // 获取默认配置
                    */
                    qcm_mqtt_client_default_config(&mqtt_cfg);
                    
                    /*!
                    // 设置基本参数
                    */
                    /* 库默认 QCM_MQTT_DEFAULT_VERSION=3（MQTT 3.1，协议名 MQIsdp）。
                     * 现代 broker 已不支持 3.1，收到 CONNECT 会直接断开（close_cause=1 PEER_RESET），
                     * 必须显式指定 3.1.1，否则永远连不上。 */
                    mqtt_cfg.version = QCM_MQTT_VERSION_V3_1_1;
                    mqtt_cfg.sim_id = cx_nSim;
                    mqtt_cfg.pdp_cid = cx_profile_idx;
                    mqtt_cfg.kalive_time = 1800;  // 保持连接时间（字段名：kalive_time）
                    mqtt_cfg.clean_session = QOSA_TRUE;
                    
                    /*!
                    // SSL配置
                    */
#ifdef CONFIG_QCM_VTLS_FUNC
                    mqtt_cfg.ssl_enable = QOSA_FALSE;  // 暂不使用SSL
                    mqtt_cfg.ssl_config = NULL;
#endif
                    
                    /*!
                    // 遗嘱消息配置
                    */
                    mqtt_cfg.will_flag = 1;
                    mqtt_cfg.will_qos = QCM_MQTT_AT_MOST_ONCE_DELIVERY;  // QOS 0
                    mqtt_cfg.will_retain = QOSA_FALSE;
                    /*!
                    // 遗嘱消息：走 up/event，作为 commLost 事件上报
                    */
                    snprintf(g_will_topic, sizeof(g_will_topic), "%s", cx_sw_topic_up_event);
                    snprintf(g_will_message, sizeof(g_will_message),
                        "{\"msgId\":\"WILL\",\"version\":\"%s\",\"timestamp\":0,"
                        "\"deviceId\":\"%s\",\"method\":\"event\","
                        "\"payload\":{\"type\":\"commLost\",\"level\":\"critical\","
                        "\"description\":\"device offline\",\"extra\":{}}}",
                        CX_SW_PROTO_VERSION, systemset.SN);
                    /*!
                    // 设置遗嘱消息主题和内容（使用 qcm_mqtt_data_info_t 结构体）
                    */
                    mqtt_cfg.will_topic.data_ptr = g_will_topic;
                    mqtt_cfg.will_topic.data_len = strlen(g_will_topic);
                    mqtt_cfg.will_message.data_ptr = g_will_message;
                    mqtt_cfg.will_message.data_len = strlen(g_will_message);
                    
                    /*!
                    // 初始化客户端
                    */
                    mqtt_ret = qcm_mqtt_client_init(cx_mqtt_client_id, &mqtt_cfg, cx_mqtt_event_cb, NULL);
                    if(mqtt_ret != QCM_MQTT_RES_OK)
                    {
                        user_mqtt_error("mqtt client init failed: %d", mqtt_ret);
                        goto connect_fail;
                    }
                    
                    /*!
                    // 获取服务器地址和端口
                    */
                    if(systemset.mqtt_static_addr)
                    {
                        sprintf(mqtt_server, "%s", systemset.wf_mqtt_ip);
                        mqtt_port = systemset.wf_mqtt_port;
                    }else
                    {
                        sprintf(mqtt_server, "%s", cx_auto_config.host_name);
                        mqtt_port = cx_auto_config.port;
                    }
                    user_mqtt_info("mqtt server:%s:%d", mqtt_server, mqtt_port);
                    
                    /*!
                    // 打开TCP连接
                    */
                    cx_mqtt_tcp_opened = 0;  // 重置TCP连接标志
                    cx_mqtt_sem_reset();     // 清掉上一轮残留的信号，避免误判
                    mqtt_ret = qcm_mqtt_client_open(cx_mqtt_client_id, mqtt_server, mqtt_port);
                    if(mqtt_ret != QCM_MQTT_RES_OK)
                    {
                        user_mqtt_error("mqtt client open failed: %d", mqtt_ret);
                        goto connect_fail;
                    }
                    
                    /*!
                    // 等待TCP连接成功事件
                    */
                    user_mqtt_info("====wait TCP open result");
                    if(qosa_sem_wait(cx_mqtt_sem, 20000) != 0)
                    {
                        user_mqtt_error("==== TCP open wait timeout");
                        goto connect_fail;
                    }
                    if(cx_mqtt_tcp_opened == 0)
                    {
                        user_mqtt_error("==== TCP open failed");
                        goto connect_fail;
                    }
                    /*
                     发送MQTT CONNECT报文
                    */
                    const char *client_id = systemset.SN;
                    const char *username = systemset.mqtt_static_addr ? systemset.wf_mqtt_user : cx_auto_config.user_name;
                    const char *password = systemset.mqtt_static_addr ? systemset.wf_mqtt_pwd : cx_auto_config.password;
                    
                    mprintf("[mqtt] CONNECT cid='%s' len=%d user='%s' pwd_len=%d will_flag=%d\r\n",
                        client_id, (int)strlen(client_id), username, (int)strlen(password),
                        (int)mqtt_cfg.will_flag);

                    mqtt_ret = qcm_mqtt_client_connect(cx_mqtt_client_id,
                        client_id, strlen(client_id),
                        username, strlen(username),
                        password, strlen(password));
                    
                    if(mqtt_ret == QCM_MQTT_RES_OK)
                    {
                        user_mqtt_info("====wait connect result");
                        if(qosa_sem_wait(cx_mqtt_sem, 20000) != 0)
                        {
                            user_mqtt_error("==== connect wait timeout");
                            goto connect_fail;
                        }
                        if(cx_mqtt_connected == 0)
                        {
                            user_mqtt_error("==== cx_mqtt_connected is 0");
                            goto connect_fail;
                        }
                    }else{
                        user_mqtt_error("===mqtt connect failed ,ret = %d", mqtt_ret);
                        goto connect_fail;
                    }
                }

                user_mqtt_info("MQTT Connected");

                /*
                订阅下行主题（QoS1）：
                  1. down/property —— control / setTimers
                  2. down/request  —— get / 服务器应答
                */
                qcm_mqtt_sub_topic_t sub_topic1 = {
                    .topic = {cx_sw_topic_down_property, strlen(cx_sw_topic_down_property)},
                    .qos = QCM_MQTT_AT_LEAST_ONCE_DELIVERY
                };

                qcm_mqtt_sub_config_t sub_config1 = {
                    .msg_id = 1,
                    .topics = &sub_topic1,
                    .topic_cnt = 1
                };

                cx_mqtt_sem_reset();
                ret = qcm_mqtt_client_subscribe(cx_mqtt_client_id, &sub_config1);
                if(ret == QCM_MQTT_RES_OK)
                {
                    user_mqtt_info("======wait subscribe result");
                    qosa_sem_wait(cx_mqtt_sem, 10000);
                }
                /*
                第二个订阅主题
                */
                qcm_mqtt_sub_topic_t sub_topic2 = {
                    .topic = {cx_sw_topic_down_request, strlen(cx_sw_topic_down_request)},
                    .qos = QCM_MQTT_AT_LEAST_ONCE_DELIVERY
                };

                qcm_mqtt_sub_config_t sub_config2 = {
                    .msg_id = 2,
                    .topics = &sub_topic2,
                    .topic_cnt = 1
                };

                cx_mqtt_sem_reset();
                ret = qcm_mqtt_client_subscribe(cx_mqtt_client_id, &sub_config2);
                if(ret == QCM_MQTT_RES_OK)
                {
                    user_mqtt_info("======wait subscribe result2");
                    qosa_sem_wait(cx_mqtt_sem, 10000);
                }

                /* 注册发布通道，协议层由此发出所有上行报文 */
                cx_sw_set_publish(cx_mqtt_pub_buf);

                user_mqtt_clint_sta = USER_MQTT_PUB_REGISTER_MSG;
                user_mqtt_info("MQTT connect OK.");
                break;
            case USER_MQTT_PUB_REGISTER_MSG:

                user_mqtt_clint_sta = USER_MQTT_CLINT_OK;
                user_mqtt_connect_flag = 1;
                user_mqtt_info("USER_MQTT_CLINT_OK");
                SendMsg2MqttForRegisterData();
                break;
            default:
                if(user_mqtt_clint_sta==USER_MQTT_CLINT_OK)
                {
                    user_mqtt_info("USER_MQTT_CLINT_OK");
                }
                else 
                {
                    user_mqtt_error("should not goto here %d", __LINE__);
                    user_mqtt_clint_sta=USER_MQTT_GPRS_INIT;
                }
                break;
        }
    }while(user_mqtt_clint_sta!=USER_MQTT_CLINT_OK);

    /* 走到这里说明本次连接成功，清掉巡检计数 */
    s_link_broken     = 0;
    s_pub_fail_cnt    = 0;
    s_nw_fail_cnt     = 0;
    s_link_check_ms   = 0;
    s_retry_delay_ms  = 0;
    s_retry_next_ms   = CX_MQTT_RETRY_MIN_MS;
    user_mqtt_info("Mqtt_InitConnect_Start OK");
    return;

connect_fail:
    /* 任何一步失败都统一收尾：释放客户端，退避重试交给监控任务 */
    user_mqtt_error("connect failed at state %d, release client", user_mqtt_clint_sta);
    cx_mqtt_client_release();
    user_mqtt_clint_sta = USER_MQTT_GPRS_INIT;
    return;
}



/*================================================================
 * 上行发送
 *
 * 函数名沿用旧名，内部全部改走断路器协议，
 * 上层(cx_net_data_task / cx_offline_data 等)的调用点不用动。
 *================================================================*/

static unsigned short cx_pub_msg_id = 0;

/* 协议层的发布通道：直接发、不等信号量，避免阻塞定时线程 */
int cx_mqtt_pub_buf(const char *topic, const char *payload, int len, int qos)
{
    qcm_mqtt_pub_config_t pub_config;
    qcm_mqtt_eercode_e ret;

    if (topic == QOSA_NULL || payload == QOSA_NULL || len <= 0)
    {
        return -1;
    }
    if (user_mqtt_clint_sta != USER_MQTT_CLINT_OK)
    {
        return -1;      /* 未连上，上层按失败处理 */
    }

    memset(&pub_config, 0, sizeof(pub_config));
    pub_config.msg_id = ++cx_pub_msg_id;
    pub_config.qos    = (qos == 0) ? QCM_MQTT_AT_MOST_ONCE_DELIVERY
                                   : QCM_MQTT_AT_LEAST_ONCE_DELIVERY;
    pub_config.retain = QOSA_FALSE;
    pub_config.topic.data_ptr   = (char *)topic;
    pub_config.topic.data_len   = strlen(topic);
    pub_config.payload.data_ptr = (char *)payload;
    pub_config.payload.data_len = len;

    ret = qcm_mqtt_client_publish(cx_mqtt_client_id, &pub_config);
    if (ret != QCM_MQTT_RES_OK)
    {
        user_mqtt_error("publish failed(ret=%d) topic=%s", ret, topic);
        /* 连续发布失败通常意味着底层 socket 已断（断网/拔卡），
         * 累加到阈值后由巡检任务主动断开重连，不必等 keepalive 超时。*/
        if (s_pub_fail_cnt < 0x7FFFFFFF)
        {
            s_pub_fail_cnt++;
        }
        return -1;
    }

    s_pub_fail_cnt = 0;
    user_mqtt_yeinfo.heartping++;
    return 0;
}

/* 属性上报：开关状态 + 电参量 + 信号
 * 这条链路由 GNSS 定时器(MSG_IOT_TASK_SENDDATA_MQTT)驱动，
 * 与协议自身 tick 重叠，所以走节流版本，避免同一周期重复上报。*/
void MqttPubUserSensorData(void)
{
    cx_sw_report_periodic();
}

/* GGA 不在断路器协议范围内，保留空实现避免上层改动 */
void MqttPubUserSensorGGAData(char *gga, int len)
{
    (void)gga;
    (void)len;
}

/* 上线流程：上电事件 -> 当前状态 -> 主动拉取配置 */
void MqttPubUserRegisterData(void)
{
    cx_sw_report_event("powerOn", "info", "device boot");
    cx_sw_report_property();
    cx_sw_request_server("getAll");
}

/* 事件上报 */
void MqttPubUserAlarmData(qosa_int32_t index)
{
    cx_sw_report_alarm((int)index);
}

/* 新协议的应答由 cx_switch_proto 在下行处理时直接发出 */
void MqttPubUserReSensorData(qosa_int32_t index1, qosa_int32_t index2)
{
    (void)index1;
    (void)index2;
}

/* 蓝牙数据不在本协议范围内，仅清理缓存避免堆积 */
void MqttPubUserBTData(void)
{
    cx_bt_data_clean();
}

void MqttPubUserBTMacData(void)
{
    cx_bt_mac_data_clean();
}
