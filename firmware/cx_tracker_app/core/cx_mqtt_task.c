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

/*#include "ql_api_osi.h"
#include "ql_api_nw.h"
#include "ql_api_dev.h"
#include "ql_api_datacall.h"
#include "quec_pin_index.h"


#include "ql_api_ntrip_rtk.h"
#include "ql_uart.h"
#include "ql_gpio.h"

#include "sockets.h"
#include "lwip/ip_addr.h"
#include "lwip/ip6_addr.h"

#include "lwip/netdb.h"
#include "lwip/netif.h"
#include "lwip/inet.h"
#include "lwip/tcp.h"*/
#include "qosa_sys.h"

#include "cx_system.h"
#include "cx_uart.h"
#include "cx_mqtt_task.h"
#include "cx_quence_msg.h"

#include "user_mqtt.h"

#define CX_MQTT_TASK_PRIO           12
#define CX_MQTT_TASK_STACK_SIZE     10*1024  // 重连逻辑调用链更深，恢复 10KB
#define CX_MQTT_TASK_EVENT_CNT      8

qosa_task_t cx_mqtt_task_handle = QOSA_NULL;
qosa_msgq_t cx_mqtt_queue = QOSA_NULL;
qosa_sem_t  cx_mqtt_sem = QOSA_NULL;


static void cx_mqtt_process_pthread(void *arg)
{
    cx_event_t event_msg = {0};
    // int ret = 0;
    int dbg_tick = 0;   /* TEMP: 每 30s 打一次状态，确认任务在跑 */
    cx_uart_log("[dbg]mqtt task entry");

    while(1)
    {
        /* 不无限等待：每 CX_MQTT_MONITOR_TICK_MS 醒一次做链路巡检，
         * 这样断网/拔插卡后能自动重连，而不是永远卡在等消息上。*/
        if(qosa_msgq_wait(cx_mqtt_queue, (qosa_uint8_t *)&event_msg, sizeof(cx_event_t),
                          CX_MQTT_MONITOR_TICK_MS) == 0)
        {
            switch(event_msg.id) {
            case MSG_IOT_TASK_START_MQTT:
                /* 允许连接；若已连接则断开重连（改配置/改SN后会走这里） */
                cx_mqtt_enable();
                cx_mqtt_request_reconnect();
                cx_uart_log("[dbg]got START_MQTT msg");
                break;
            case MSG_IOT_TASK_START_BT_SCAN:
                // 
                break;
            default:
                break;
            }
        }

        if(++dbg_tick >= 10)
        {
            dbg_tick = 0;
            cx_mqtt_dump_state("tick");
        }

        /* 链路巡检 + 自动重连 */
        cx_mqtt_link_monitor();
    }

    qosa_task_delete(cx_mqtt_task_handle);
}

int cx_mqtt_task_init(void)
{
    int err = QOSA_OK;

    err = qosa_sem_create(&cx_mqtt_sem, 0);
    if (err != QOSA_OK)
    {
        mprintf("qosa_sem_create failed!!!!");
        return err;
    }

    err = qosa_msgq_create(&cx_mqtt_queue, sizeof(cx_event_t), 10);  // Optimized from 20 to 10
    if (err != QOSA_OK) 
    {
        mprintf("qosa_msgq_create failed!!!!");
        return err;
    }

    err = qosa_task_create(&cx_mqtt_task_handle, 
                        CX_MQTT_TASK_STACK_SIZE,
                        CX_MQTT_TASK_PRIO, 
                        "cx_mqtt_pthread", 
                        cx_mqtt_process_pthread, 
                        QOSA_NULL);

    if(err != QOSA_OK)
    {
        cx_uart_log("cx_mqtt_pthread");
        return err;
    }

    cx_uart_log("[dbg]mqtt task created, prio=%d stack=%d", CX_MQTT_TASK_PRIO, CX_MQTT_TASK_STACK_SIZE);
    
    return err;
}

