#ifndef __CX_DATACALL_H__
#define __CX_DATACALL_H__

#include "cx_system.h"

typedef struct
{
    qosa_uint8_t  creg;            //网络状态
    qosa_uint8_t  cgreg;            //GPRS状态
    qosa_uint8_t  csq;            //信号强度
    qosa_uint32_t  bvol;            //模块电压
    qosa_uint32_t  rawvol;            //模块电压
    qosa_uint32_t mvol;        //电压百分比
    float v;
} Module_Data_T;

#define ADC_FILTER_WIN_NUM 5

#define CX_SIM_IDX          0
#define CX_PROFILE_IDX      1
extern int g_network_status;
extern Module_Data_T module_data;        //模块内部信息合集
extern qosa_int32_t GetModuleData(void);


extern int cx_datacall_register(char *ip);

/* 带驻网等待超时的拨号：attach_wait_sec 为等待网络注册的秒数。
 * 开机用长超时（120s），断网重连用短超时，避免 MQTT 任务被长时间阻塞。*/
extern int cx_datacall_register_ex(char *ip, qosa_uint32_t attach_wait_sec);

/* 以下三个接口供 MQTT 链路巡检使用，均为同步查询、不阻塞 */
extern int cx_datacall_is_active(void);      /* PDP 是否激活 */
extern int cx_sim_is_ready(void);            /* SIM 是否在位且就绪 */
extern int cx_nw_is_registered(void);        /* PS 域是否已驻网 */

/* 拔卡/换卡后模块里的 PDP 可能残留"假激活"状态，get_ip_info 仍能取到旧 IP。
 * 置位后，下一次 cx_datacall_register_ex() 会先 stop 再激活。*/
extern void cx_datacall_mark_pdp_stale(void);

/* 调试用：导出 SIM 原始状态（ins=插拔检测, sst=卡片状态机, rd=读取返回码） */
extern void cx_sim_debug_snapshot(int *ins, int *sst, int *rd);

/* 网络恢复节拍：由 MQTT 链路巡检每秒调用一次。
 * net_ok = (SIM 就绪 && 已驻网)。不健康超时后做 cfun0 -> cfun1，
 * 逼模组重新识别 SIM 并重新搜网（拔插卡 / 掉网场景必需）。*/
extern void cx_sim_recovery_tick(int net_ok);

#endif
