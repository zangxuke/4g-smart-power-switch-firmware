/*================================================================
 * 断路器(4G 开关)硬件抽象层实现
 *
 * 协议层通过本文件操作继电器、指示灯与读取电参量，硬件差异全部收敛在这里。
 *================================================================*/

#include <stdio.h>
#include <string.h>

#include "qosa_sys.h"
#include "qosa_log.h"
#include "qosa_gpio.h"

#include "cx_uart.h"
#include "cx_switch_hal.h"

/* 无条件包含：宏顺序一旦出错，这里的 #if 会把整段计量代码裁掉 */
#include "cx_meter.h"

/* 继电器逻辑状态（与物理状态保持一致） */
static int g_relay_state = 0;
static int g_relay_ready = 0;

/* 指示灯逻辑状态 */
static int g_led_state = 0;
static int g_led_ready = 0;

/* 调试注入的电参量，sim_valid=0 表示未注入 */
static cx_sw_power_t g_sim;
static int g_sim_valid = 0;

/*------------------------------------------------------------------
 * 复用一个输出引脚
 * 返回 1 表示引脚可用，0 表示未接入（逻辑模式）
 *
 * 两个引脚都可能被配置成 -1（硬件未接入），此时这两个函数不会有人调用，
 * 编译器的 -Werror=unused-function 会直接报错，所以整体按需编译。
 *----------------------------------------------------------------*/
#if (CX_SW_RELAY_PIN >= 0) || (CX_SW_LED_PIN >= 0)
static int cx_sw_pin_out_init(int pin, int level)
{
    qosa_pin_cfg_t pin_cfg;

    qosa_memset(&pin_cfg, 0, sizeof(pin_cfg));
    if (qosa_get_pin_default_cfg((qosa_uint8_t)pin, &pin_cfg) != QOSA_GPIO_SUCCESS)
    {
        return 0;
    }

    qosa_gpio_init(pin_cfg.gpio_num,
                   QOSA_GPIO_DIRECTION_OUTPUT,
                   QOSA_GPIO_PULL_NONE,
                   level ? QOSA_GPIO_LEVEL_HIGH : QOSA_GPIO_LEVEL_LOW);
    return 1;
}

static void cx_sw_pin_out_set(int pin, int level)
{
    qosa_pin_cfg_t pin_cfg;

    qosa_memset(&pin_cfg, 0, sizeof(pin_cfg));
    if (qosa_get_pin_default_cfg((qosa_uint8_t)pin, &pin_cfg) == QOSA_GPIO_SUCCESS)
    {
        qosa_gpio_set_level(pin_cfg.gpio_num,
                            level ? QOSA_GPIO_LEVEL_HIGH : QOSA_GPIO_LEVEL_LOW);
    }
}
#endif

void cx_sw_hal_init(void)
{
#if (CX_SW_RELAY_PIN >= 0)
    g_relay_ready = cx_sw_pin_out_init(CX_SW_RELAY_PIN, 0);
    if (g_relay_ready)
    {
        mprintf("[sw_hal] relay ready on pin %d\r\n", CX_SW_RELAY_PIN);
    }
    else
    {
        mprintf("[sw_hal] relay pin %d not found, logical-only mode\r\n", CX_SW_RELAY_PIN);
    }
#else
    g_relay_ready = 0;
    mprintf("[sw_hal] CX_SW_RELAY_PIN not configured, logical-only mode\r\n");
#endif

#if (CX_SW_LED_PIN >= 0)
    g_led_ready = cx_sw_pin_out_init(CX_SW_LED_PIN, 0);
    if (g_led_ready)
    {
        mprintf("[sw_hal] led ready on pin %d\r\n", CX_SW_LED_PIN);
    }
    else
    {
        mprintf("[sw_hal] led pin %d not found, logical-only mode\r\n", CX_SW_LED_PIN);
    }
#else
    g_led_ready = 0;
    mprintf("[sw_hal] CX_SW_LED_PIN not configured, led logical-only\r\n");
#endif

    g_sim_valid = 0;
    qosa_memset(&g_sim, 0, sizeof(g_sim));

    cx_sw_relay_set(g_relay_state);
    cx_sw_led_set(g_led_state);
}

void cx_sw_relay_set(int on)
{
    g_relay_state = on ? 1 : 0;

    if (!g_relay_ready)
    {
        /* 硬件未接入：只维护逻辑状态，定时与上报照常工作 */
        return;
    }

#if (CX_SW_RELAY_PIN >= 0)
    cx_sw_pin_out_set(CX_SW_RELAY_PIN, CX_SW_RELAY_ACTIVE_HIGH ? g_relay_state : (!g_relay_state));
#endif
}

int cx_sw_relay_get(void)
{
    return g_relay_state;
}

void cx_sw_led_set(int on)
{
    g_led_state = on ? 1 : 0;

    if (!g_led_ready)
    {
        return;
    }

#if (CX_SW_LED_PIN >= 0)
    cx_sw_pin_out_set(CX_SW_LED_PIN, CX_SW_LED_ACTIVE_HIGH ? g_led_state : (!g_led_state));
#endif
}

int cx_sw_led_get(void)
{
    return g_led_state;
}

/*----------------------------------------------------------------
 * 调试注入
 *----------------------------------------------------------------*/
int cx_sw_sim_set(float voltage, float current, float power)
{
#if CX_SW_SIM_ENABLE
    /* 电流或功率只给一个时互相补齐，方便按场景只填一项 */
    if (power <= 0.0f && voltage > 0.0f && current > 0.0f)
    {
        power = voltage * current;
    }
    if (current <= 0.0f && voltage > 0.0f && power > 0.0f)
    {
        current = power / voltage;
    }

    g_sim.voltage      = voltage;
    g_sim.current      = current;
    g_sim.power        = power;
    g_sim.frequency    = (voltage > 0.0f) ? 50.0f : 0.0f;
    g_sim.valid        = (voltage > 0.0f || current > 0.0f || power > 0.0f) ? 1 : 0;
    g_sim_valid        = 1;

    mprintf("[sw_hal] sim set U=%d00mV I=%d00mA P=%dW\r\n",
            (int)(voltage * 100.0f), (int)(current * 100.0f), (int)power);
    return 0;
#else
    (void)voltage; (void)current; (void)power;
    return -1;
#endif
}

void cx_sw_sim_clear(void)
{
    g_sim_valid = 0;
    qosa_memset(&g_sim, 0, sizeof(g_sim));
    mprintf("[sw_hal] sim cleared\r\n");
}

int cx_sw_sim_active(void)
{
    return g_sim_valid;
}

void cx_sw_power_read(cx_sw_power_t *p)
{
    if (p == QOSA_NULL)
    {
        return;
    }

    memset(p, 0, sizeof(*p));

    if (g_sim_valid)
    {
        *p = g_sim;
        return;
    }

#if CX_SW_METER_ENABLE
    /* 真实计量：HLW8032 每帧都给电压/电流/功率；3 秒收不到帧视为掉线，
     * 此时 valid=0，协议层不会用旧值累计电量，也不会拿 0 值去误判跳闸 */
    {
        cx_meter_data_t m;

        cx_meter_get(&m);
        if (m.valid)
        {
            p->voltage   = m.voltage;
            p->current   = m.current;
            p->power     = m.power;
            p->frequency = m.frequency;
            p->valid     = 1;
            return;
        }
    }
    /* 计量模块离线：返回 0 且 valid=0 */
    p->valid = 0;
    return;
#else
    /* 未接采样硬件时上报 0，valid=0，平台可据 switch 字段判断开关状态 */
    p->frequency = 0.0f;
#endif
}
