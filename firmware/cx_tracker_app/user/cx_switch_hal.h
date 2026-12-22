#ifndef __CX_SWITCH_HAL_H__
#define __CX_SWITCH_HAL_H__

/*================================================================
 * 断路器(4G 开关)硬件抽象层
 *
 * 把「继电器动作」「指示灯」「电参量采集」这三件与硬件强相关的事
 * 集中在这里，协议层只调用本文件的接口，不直接碰 GPIO / ADC。
 * 换硬件时只改本文件，协议层无需改动。
 *================================================================*/

#include "qosa_def.h"

/*------------------------------------------------------------------
 * 继电器控制引脚
 *
 * 当前 SDK 包里没有为继电器预留输出引脚（GPIO_REPLAY=5 是本地按键输入，
 * 不能复用），所以默认置 -1 表示「硬件未接入」：
 *   - 逻辑开关状态照常维护、定时任务照常执行、报文照常上报
 *   - 只是不会真的拉 GPIO
 * 接好继电器后，把这里改成实际引脚编号，并确认驱动电平即可。
 *----------------------------------------------------------------*/
#ifndef CX_SW_RELAY_PIN
#define CX_SW_RELAY_PIN             (-1)
#endif

/* 继电器有效电平：1 = 高电平吸合，0 = 低电平吸合 */
#ifndef CX_SW_RELAY_ACTIVE_HIGH
#define CX_SW_RELAY_ACTIVE_HIGH     (1)
#endif

/*------------------------------------------------------------------
 * 指示灯引脚
 *
 * 同样默认 -1（未接入）。灯语模式(ledMode)由协议层决定，
 * 本层只负责把「亮/灭」落到 GPIO，换灯语不需要改这里。
 *----------------------------------------------------------------*/
#ifndef CX_SW_LED_PIN
#define CX_SW_LED_PIN               (-1)
#endif

#ifndef CX_SW_LED_ACTIVE_HIGH
#define CX_SW_LED_ACTIVE_HIGH       (1)
#endif

/*------------------------------------------------------------------
 * 电参量来源
 *
 * 本项目用外挂 HLW8032 计量模块（UART，见 cx_meter.h）取电压/电流/功率，
 * 不再用模组 ADC 采样，ADC 假数据分支已删除。
 * CX_SW_METER_ENABLE 在 cx_meter.h 里定义，默认 1。
 *----------------------------------------------------------------*/

/*------------------------------------------------------------------
 * 电参量：调试注入开关
 *
 * 采样硬件未接时，cx_sw_power_read() 恒返回 0，保护判定与计量上报
 * 都无法验证。置 1 后允许通过 MQTT 下发 control{type:"simPower"} 注入
 * 一组模拟值（电压/电流/功率），用来在整机上验证：
 *   过流/过压/欠压/超功率 跳闸 -> 自动重合闸 -> 锁定 -> 复位
 *
 * 量产固件必须置 0，否则平台可以伪造电量数据。
 *----------------------------------------------------------------*/
#ifndef CX_SW_SIM_ENABLE
#define CX_SW_SIM_ENABLE            (1)
#endif

/*----------------------------------------------------------------
 * 电参量来源：1 = 用 HLW8032 计量模块（默认），0 = 不用（上报 0）
 *
 * 注意！这个宏必须定义在这里（cx_switch_hal.c 包含本头文件之后、
 * 判断 #if CX_SW_METER_ENABLE 之前），否则预处理器看到的是"未定义"
 * 即 #if 0，整段计量代码（含 cx_meter.h 的 include）会被静默裁剪，
 * 表现就是固件内 $$meter 有数据、MQTT 上报却恒为 0。
 *----------------------------------------------------------------*/
#ifndef CX_SW_METER_ENABLE
#define CX_SW_METER_ENABLE          (1)
#endif

typedef struct
{
    float voltage;          /* 电压 V */
    float current;          /* 电流 A */
    float power;            /* 有功功率 W */
    float frequency;        /* 频率 Hz */
    float energy_today;     /* 当日电量 kWh，由协议层累计后回填 */
    float energy_total;     /* 累计电量 kWh，由协议层累计后回填 */
    qosa_uint8_t valid;     /* 1 = 本次采样有效 */
} cx_sw_power_t;

/* 初始化继电器与指示灯引脚（未接入时为空操作） */
void cx_sw_hal_init(void);

/* 继电器动作，on: 1=合闸 0=分闸 */
void cx_sw_relay_set(int on);

/* 读取继电器当前逻辑状态 */
int  cx_sw_relay_get(void);

/* 指示灯亮灭，on: 1=亮 0=灭 */
void cx_sw_led_set(int on);

/* 读取指示灯当前逻辑状态 */
int  cx_sw_led_get(void);

/* 采集一次电参量，未接硬件时返回 0 值且 valid=0 */
void cx_sw_power_read(cx_sw_power_t *p);

/*------------------------ 调试注入（CX_SW_SIM_ENABLE=1 时有效） ------------------------*/
/* 写入一组模拟电参量，字段为 0 表示该字段不参与判定；返回 0 表示成功 */
int  cx_sw_sim_set(float voltage, float current, float power);
/* 清除模拟值，恢复成"无采样硬件"的 0 值状态 */
void cx_sw_sim_clear(void);
/* 当前是否处于注入状态 */
int  cx_sw_sim_active(void);

#endif /* __CX_SWITCH_HAL_H__ */
