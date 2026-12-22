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
#include "qosa_power.h"

#include "qosa_log.h"
#include "qosa_datacall.h"
#include "qosa_ip_addr.h"
#include "qosa_adc.h"
#include "qosa_sim.h"
#include "qosa_dev1.h"

#include "cx_uart.h"

#include "cx_flash.h"
#include "cx_system.h"
#include "cx_datacall.h"

Module_Data_T module_data;
int g_network_status = 0;

/* 拔卡/换卡后 PDP 可能残留"假激活"，下一次拨号前需要先停掉 */
static int s_pdp_stale = 0;

void cx_datacall_mark_pdp_stale(void)
{
    s_pdp_stale = 1;
}

/* 复用同一个 conn 句柄做状态查询：qosa_datacall_conn_new 每次调用都会产生新对象，
 * 巡检是秒级的，必须复用，否则一直在申请内存。*/
static qosa_datacall_conn_t cx_datacall_conn_get(void)
{
    static qosa_datacall_conn_t s_conn = 0;
    static qosa_uint8_t s_sim  = 0xFF;
    static qosa_uint8_t s_cid  = 0xFF;

    if((s_conn == 0) || (s_sim != CX_SIM_IDX) || (s_cid != CX_PROFILE_IDX))
    {
        s_conn = qosa_datacall_conn_new(CX_SIM_IDX, CX_PROFILE_IDX, QOSA_DATACALL_CONN_TCPIP);
        s_sim  = CX_SIM_IDX;
        s_cid  = CX_PROFILE_IDX;
    }

    return s_conn;
}

/* PDP 是否处于激活状态（巡检用，不阻塞） */
int cx_datacall_is_active(void)
{
    qosa_datacall_conn_t conn = cx_datacall_conn_get();

    if(conn == 0)
    {
        return 0;
    }

    return (qosa_datacall_get_status(conn) == QOSA_TRUE) ? 1 : 0;
}

/* ================= SIM 实时状态 + 掉卡恢复 =================
 * qosa_sim_read_status() 只返回**缓存**状态：实测拔卡后缓存会变成 NOT_INSERTED，
 * 但卡插回后缓存长期不刷新（十几分钟仍是 NOT_INSERTED），导致设备再也连不上。
 * 因此这里做两件事：
 *   1) 用异步 qosa_sim_get_status() 拉实时状态；
 *   2) 卡判定缺失超时后，做一次 cfun0 -> cfun1，逼模组重新检测 SIM。
 * 本板 SIM 插拔检测脚未接（ins 恒为 REMOVED），不能作为判据。*/

static volatile int s_sim_rt_status  = -1;   /* 异步查到的实时状态，-1 表示还没有结果 */
static volatile int s_sim_rt_pending = 0;    /* 异步查询是否在飞 */
static int          s_sim_rt_wait    = 0;    /* 在飞计数，超时兜底 */

static int s_sim_lost_ticks = 0;   /* 连续不健康节拍（1 拍 ≈ 1s） */
static int s_sim_lost_th    = 20;  /* 本次触发 cfun 重扫的阈值 */
static int s_sim_cfun_step  = 0;   /* 0=空闲 1=已发 cfun0，等下一拍发 cfun1 */

static void cx_sim_status_cb(void *ctx, void *argv)
{
    qosa_sim_get_status_cnf_t *cnf = (qosa_sim_get_status_cnf_t *)argv;

    (void)ctx;
    if(cnf != NULL)
    {
        s_sim_rt_status = (int)cnf->status;
    }
    s_sim_rt_pending = 0;
    s_sim_rt_wait    = 0;
}

static void cx_sim_cfun_cb(void *ctx, void *argv)
{
    (void)ctx;
    (void)argv;
}

/* 发起一次实时状态查询（在飞去重 + 超时兜底） */
static void cx_sim_request_rt(void)
{
    if(s_sim_rt_pending)
    {
        if(++s_sim_rt_wait < 30)
        {
            return;
        }
        s_sim_rt_pending = 0;   /* 长时间没回调，放弃这一拍 */
    }

    s_sim_rt_pending = 1;
    s_sim_rt_wait    = 0;
    if(qosa_sim_get_status(CX_SIM_IDX, cx_sim_status_cb, NULL) != QOSA_SIM_ERR_OK)
    {
        s_sim_rt_pending = 0;
    }
}

/* 网络恢复节拍：由 MQTT 链路巡检每秒调一次。
 * net_ok = SIM 就绪 && 已驻网。
 * 判据同时覆盖两种故障：
 *   a) 拔卡后模组不再识别卡片（SIM 不到 READY）
 *   b) 卡插回后模组仍停在"无服务"（SSIM READY 但注册不上）
 * 两种情况都靠 cfun0 -> cfun1 强制重扫射频/SIM 才能恢复。*/
void cx_sim_recovery_tick(int net_ok)
{
    if(net_ok)
    {
        if(s_sim_cfun_step || s_sim_lost_ticks)
        {
            cx_uart_log("[sim] network healthy, recovery state cleared");
        }
        s_sim_lost_ticks = 0;
        s_sim_lost_th    = 20;
        s_sim_cfun_step  = 0;
        return;
    }

    if(s_sim_cfun_step == 0)
    {
        if(++s_sim_lost_ticks < s_sim_lost_th)
        {
            return;
        }
        s_sim_lost_ticks = 0;
        s_sim_cfun_step  = 1;
        cx_uart_log("[sim] no service %ds, force cfun0 to rescan", s_sim_lost_th);
        qosa_dev_set_cfun(CX_SIM_IDX, QOSA_DEV_FUNC_0, cx_sim_cfun_cb, NULL);
        return;
    }

    /* cfun0 已下发，下一拍恢复 cfun1：模组会重新初始化 SIM 状态机并重新搜网 */
    s_sim_cfun_step = 0;
    cx_uart_log("[sim] restore cfun1, rescan SIM/network");
    qosa_dev_set_cfun(CX_SIM_IDX, QOSA_DEV_FUNC_1, cx_sim_cfun_cb, NULL);

    /* 持续故障时指数退避，避免反复折腾射频 */
    s_sim_lost_th *= 2;
    if(s_sim_lost_th > 300)
    {
        s_sim_lost_th = 300;
    }
}

/* SIM 是否在位且就绪：拔卡场景下据此停止一切拨号/MQTT 重连尝试 */
int cx_sim_is_ready(void)
{
    qosa_sim_status_e status = QOSA_SIM_STATUS_UNKNOWN;
    qosa_sim_insert_stat_e ins;
    int rt;

    cx_sim_request_rt();

    /* 优先用实时状态 */
    rt = s_sim_rt_status;
    if(rt >= 0)
    {
        if(rt == QOSA_SIM_STATUS_READY)
        {
            return 1;
        }
        if((rt == QOSA_SIM_STATUS_NOT_INSERTED) ||
           (rt == QOSA_SIM_STATUS_BLOCKED)      ||
           (rt == QOSA_SIM_STATUS_SIM_PUK)      ||
           (rt == QOSA_SIM_STATUS_SIM_PUK2))
        {
            return 0;
        }
        /* BUSY / PIN 待输入等中间态：让上层继续重试 */
        return 1;
    }

    /* 还没有实时结果，回落缓存判定。插拔检测脚不可用，不能只凭它判死 */
    ins = qosa_sim_read_insert_stat(CX_SIM_IDX);
    if(qosa_sim_read_status(CX_SIM_IDX, &status) == QOSA_SIM_ERR_OK)
    {
        if(status == QOSA_SIM_STATUS_READY)
        {
            return 1;
        }
        if((status == QOSA_SIM_STATUS_NOT_INSERTED) ||
           (status == QOSA_SIM_STATUS_BLOCKED)      ||
           (status == QOSA_SIM_STATUS_SIM_PUK)      ||
           (status == QOSA_SIM_STATUS_SIM_PUK2))
        {
            return 0;
        }
        return (ins == QOSA_SIM_INSERT_STAT_REMOVED) ? 0 : 1;
    }

    return (ins == QOSA_SIM_INSERT_STAT_INSERTED) ? 1 : 0;
}

/* 调试用：导出 SIM 原始状态，便于定位"sim=0 但已驻网"这类矛盾 */
void cx_sim_debug_snapshot(int *ins, int *sst, int *rd)
{
    qosa_sim_status_e status = QOSA_SIM_STATUS_UNKNOWN;
    qosa_sim_err_e ret;

    if(ins) *ins = (int)qosa_sim_read_insert_stat(CX_SIM_IDX);

    ret = qosa_sim_read_status(CX_SIM_IDX, &status);
    if(rd)  *rd  = (int)ret;
    if(sst) *sst = (int)status;
}

/* PS 域是否已驻网 */
int cx_nw_is_registered(void)
{
    qosa_uint8_t cs_status = QOSA_NW_NOT_REG;
    qosa_uint8_t ps_status = QOSA_NW_NOT_REG;

    if(qosa_nw_get_reg_status(CX_SIM_IDX, &cs_status, &ps_status) != QOSA_NW_ERR_OK)
    {
        return 0;
    }

    return ((ps_status == QOSA_NW_REG_HOME) || (ps_status == QOSA_NW_REG_ROAMING)) ? 1 : 0;
}

int cx_datacall_register(char *ip)
{
    /* 开机场景：驻网等待给足 120s */
    return cx_datacall_register_ex(ip, 120);
}

int cx_datacall_register_ex(char *ip, qosa_uint32_t attach_wait_sec)
{
    qosa_datacall_errno_e ret = 0;
    // int i = 0;
    qosa_datacall_conn_t conn = 0;
    qosa_datacall_ip_info_t info = {0};
    char ip4_addr_str[64] = {0};
    qosa_uint8_t nSim = CX_SIM_IDX;
    int profile_idx = CX_PROFILE_IDX;
    qosa_datacall_errno_e ip_ret = 0;

    qosa_task_sleep_sec(1);
    cx_uart_log("========== cx_datacall_register start ==========");
    cx_uart_log("wait for network register done");
    
    // 等待网络注册 - 新SDK使用qosa_datacall_wait_attached
    qosa_bool_t is_attached = qosa_datacall_wait_attached(nSim, attach_wait_sec);
    if(is_attached == QOSA_TRUE){
        cx_uart_log("====network registered!!!!====");
    }else{
        g_network_status = 0;
        cx_uart_log("====network register failure!!!!!====");
        goto exit;
    }

    // 创建数据连接对象
    conn = qosa_datacall_conn_new(nSim, profile_idx, QOSA_DATACALL_CONN_TCPIP);

    /* 拔插过卡：先确保 PDP 被真正去激活，否则 get_ip_info 会拿到旧 IP，
     * 后续 MQTT 连接会一直建在一条已经失效的链路上。*/
    if(s_pdp_stale)
    {
        s_pdp_stale = 0;
        cx_uart_log("===PDP stale after SIM swap, deactivate first===");
        qosa_datacall_stop(conn, 5000);
    }
    
    // 检查数据连接信息，判断PDP是否激活。
    // 注意：拔插卡/断网后 PDP 可能已被网络侧去激活，此时 get_ip_info 不一定返回
    // NO_ACTIVE，而是别的错误码，所以这里用"取不到 IP 就重新激活"来兜底。
    ip_ret = qosa_datacall_get_ip_info(conn, &info);
    if (ip_ret != QOSA_DATACALL_OK)
    {
        cx_uart_log("===start data call====");
        // PDP未激活，开始同步激活流程
        ret = qosa_datacall_start(conn, 30);  // 30秒超时
        cx_uart_log("===data call result:%d", ret);
        if(QOSA_DATACALL_OK != ret){
            cx_uart_log("====data call failure!!!!=====");
            goto exit;
        }
        
        // 重新获取IP信息
        ret = qosa_datacall_get_ip_info(conn, &info);
        if(ret != QOSA_DATACALL_OK){
            cx_uart_log("qosa_datacall_get_ip_info ret: %d", ret);
            qosa_datacall_stop(conn, 5000); // 等待最多5秒
            goto exit;
        }
    }
    
    cx_uart_log("info.ip_type: %d", info.ip_type);
    
    // 处理IPv4地址
    if(info.ip_type == QOSA_PDP_IPV4 || info.ip_type == QOSA_PDP_IPV4V6)
    {
        qosa_ip_addr_inet_ntop(QOSA_IP_ADDR_AF_INET, &info.ipv4_ip.addr.ipv4_addr, ip4_addr_str, sizeof(ip4_addr_str));
        cx_uart_log("IPv4 addr: %s", ip4_addr_str);
        if(ip != NULL)
        {
            sprintf(ip, "%s", ip4_addr_str);
        }
        
        qosa_ip_addr_inet_ntop(QOSA_IP_ADDR_AF_INET, &info.pri_dns.addr.ipv4_addr, ip4_addr_str, sizeof(ip4_addr_str));
        cx_uart_log("IPv4 pri_dns: %s", ip4_addr_str);
        
        qosa_ip_addr_inet_ntop(QOSA_IP_ADDR_AF_INET, &info.sec_dns.addr.ipv4_addr, ip4_addr_str, sizeof(ip4_addr_str));
        cx_uart_log("IPv4 sec_dns: %s", ip4_addr_str);
    }
    
    g_network_status = 1;
    return 0;
exit:
    return -1;
}


qosa_int32_t GetModuleData(void)
{
    qosa_nw_scell_info_t scell_info = {0};
    int battery_vol,bvol;
    qosa_adc_errcode_e ret;
    static uint8_t is_first_run = 1;  // 新增：首次填充标志
    //==================== 新增：ADC电压滑动平均滤波静态缓存 ====================
    static int adc_buf[ADC_FILTER_WIN_NUM] = {0};
    static uint8_t adc_idx = 0;
    int adc_filter_val = 0;
    uint32_t adc_sum = 0;
    //==========================================================================

    // 获取服务小区信息（包含信号强度）
    if(qosa_nw_get_scell_info(0, &scell_info) == QOSA_NW_ERR_OK)
    {
        // 根据不同的RAT类型获取信号强度
        switch(scell_info.act)
        {
            case QOSA_NW_ACT_EUTRAN:
            case QOSA_NW_ACT_EUTRAN_NB_S1_MODE:
            case QOSA_NW_ACT_EUTRA_CONNECTED_TO_A_5GCN:
                // LTE使用rssi，需要转换为0-31的csq值
                // rssi单位是dBm*100，范围通常是-11300到-4800
                if(scell_info.lte.rssi != QOSA_NW_PI_INT16)
                {
                    // 将dBm转换为0-31的csq值：-113dBm=0, -48dBm=31
                    qosa_int16_t rssi_dbm = scell_info.lte.rssi / 100;
                    if(rssi_dbm <= -113)
                        module_data.csq = 0;
                    else if(rssi_dbm >= -48)
                        module_data.csq = 31;
                    else
                        module_data.csq = (qosa_uint8_t)((rssi_dbm + 113) * 31 / 65);
                }
                else
                {
                    module_data.csq = 99; // 无效值
                }
                break;
            case QOSA_NW_ACT_UTRAN:
            case QOSA_NW_ACT_UTRAN_HSDPA:
            case QOSA_NW_ACT_UTRAN_HSUPA:
            case QOSA_NW_ACT_UTRAN_HSPA:
                // WCDMA使用rssi_report，范围0-31或99
                if(scell_info.wcdma.rssi_report != 99)
                {
                    module_data.csq = (qosa_uint8_t)scell_info.wcdma.rssi_report;
                }
                else
                {
                    module_data.csq = 99; // 无效值
                }
                break;
            case QOSA_NW_ACT_GSM:
            case QOSA_NW_ACT_GSM_EGPRS:
            case QOSA_NW_ACT_GSM_COMPACT:
                // GSM使用signal_level，范围-113到-48 dBm
                if(scell_info.gsm.signal_level != QOSA_NW_PI_INT16)
                {
                    qosa_int16_t signal_dbm = scell_info.gsm.signal_level;
                    if(signal_dbm <= -113)
                        module_data.csq = 0;
                    else if(signal_dbm >= -48)
                        module_data.csq = 31;
                    else
                        module_data.csq = (qosa_uint8_t)((signal_dbm + 113) * 31 / 65);
                }
                else
                {
                    module_data.csq = 99; // 无效值
                }
                break;
            default:
                module_data.csq = 99; // 未知RAT类型
                break;
        }
    }
    else
    {
        module_data.csq = 99; // 获取失败
    }

    // 获取电池状态（充电状态、电量百分比、电压）
    ret = qosa_get_vbat_volt(&battery_vol);
    //cx_uart_log("battery_vol=%d\n",  battery_vol);


    //==================== 新增：ADC滑动平均滤波逻辑 ====================
    if(ret == QOSA_ADC_SUCCESS)
    {
        // ---------- 首次运行：用当前值填满窗口，防止开机电压为0 ----------
        if (is_first_run) {
            for (uint8_t i = 0; i < ADC_FILTER_WIN_NUM; i++) {
                adc_buf[i] = battery_vol;
            }
            adc_idx = 0;
            is_first_run = 0;
        }
        // 存入缓存
        adc_buf[adc_idx] = battery_vol;
        adc_idx++;
        if(adc_idx >= ADC_FILTER_WIN_NUM)
            adc_idx = 0;
        // 求和取平均
        adc_sum=0;
        for(uint8_t i = 0; i < ADC_FILTER_WIN_NUM; i++)
        {
            adc_sum += adc_buf[i];
        }
        adc_filter_val = adc_sum / ADC_FILTER_WIN_NUM;
        // 滤波后电压覆盖原始battery_vol，后续全部使用平滑后的值
        battery_vol = adc_filter_val;
    }
    //==================================================================

    {
        if(systemset.chip_id == 4350)
        {// 3.55---4.35
    
            battery_vol = battery_vol < 3550 ? 3550 : battery_vol;
            if(battery_vol < 3550)
            {
                battery_vol = 3550;
            }

            bvol =  ((battery_vol - 3550)  * 100)/ 800;
            bvol = bvol > 100 ? 100 : (bvol < 0 ? 0 : bvol);
        }else
        {// 3.3---4.12
            int low = 3300,mid20 = 3500;
            if(battery_vol > mid20)
            {// 4120
                bvol =  ((battery_vol - mid20)  * 80)/ 612;
                bvol = bvol + 20;
                bvol = bvol > 100 ? 100 : bvol;
            }else
            {
                battery_vol = battery_vol < low ? low : battery_vol;
                bvol =  ((battery_vol - low)  * 20)/ 200;
                bvol = bvol > 20 ? 20 : bvol;
            }
        }
    }
    if(ret == QOSA_ADC_SUCCESS)
    {
        module_data.mvol = bvol;  // 0-100 百分比
        module_data.bvol = battery_vol;     // 单位：mV
    }
    else
    {
        cx_uart_log("qosa_get_vbat_volt=%d\n",  ret);
    }

    return 0;
}
