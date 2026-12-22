/*================================================================
 * HLW8032 电能计量模块驱动
 *
 * 24 字节帧结构（高字节先发）：
 *   [0]  State       0x55 正常 / 0xAA 误差修正失效 / 0xFx 对应路溢出
 *   [1]  0x5A        检测寄存器，固定值
 *   [2]  VP(3)       电压参数寄存器（出厂常数）
 *   [5]  V (3)       电压寄存器
 *   [8]  CP(3)       电流参数寄存器（出厂常数）
 *   [11] C (3)       电流寄存器
 *   [14] PP(3)       功率参数寄存器（出厂常数）
 *   [17] P (3)       功率寄存器
 *   [20] Update       bit7 = PF 进位标志，bit6/5/4 = 电压/电流/功率已更新
 *   [21] PF(2)       脉冲计数 0~65535
 *   [23] CheckSum     [2]..[22] 之和的低 8 位
 *
 * 换算：V = (VP/V)*Kv，I = (CP/C)*Ki，P = (PP/P)*Kv*Ki
 *================================================================*/

#include <stdio.h>
#include <string.h>

#include "qosa_sys.h"
#include "qosa_log.h"
#include "qosa_rtc.h"
#include "qosa_uart.h"
#include "qosa_pinctrl.h"
#include "qosa_gpio.h"

#include "cx_uart.h"
#include "cx_meter.h"

/* 双帧长度的接收缓冲：够拼一帧，多余的自然丢弃 */
static qosa_uint8_t  s_rx[CX_METER_FRAME_LEN * 2];
static int           s_rx_len;

static cx_meter_data_t s_data;
static float         s_kv = CX_METER_KV_DEFAULT;
static float         s_ki = CX_METER_KI_DEFAULT;
static int           s_upd7 = -1;              /* 上一帧 PF 进位位，-1 表示还没收到帧 */
static qosa_uint32_t s_pf_wraps;
static qosa_uint32_t s_last_ok_ms;             /* 最近一次解出合格帧的时刻 */
static int           s_opened;
static int           s_open_err;               /* qosa_uart_open 的返回码，诊断用 */
static int           s_last_mux_err;           /* 最近一次 qosa_pin_set_func 的返回码 */
static int           s_silent;                 /* 1 = 探测模式，回调不消费数据 */

static qosa_uint32_t meter_now_ms(void)
{
    return qosa_get_running_time();
}

static int meter_is_state_byte(qosa_uint8_t b)
{
    return (b == 0x55) || (b == 0xAA) || ((b & 0xF0) == 0xF0);
}

static qosa_uint32_t meter_u24(const qosa_uint8_t *p)
{
    return ((qosa_uint32_t)p[0] << 16) | ((qosa_uint32_t)p[1] << 8) | (qosa_uint32_t)p[2];
}

static qosa_uint8_t meter_checksum(const qosa_uint8_t *f)
{
    qosa_uint8_t sum = 0;
    int i;

    for (i = 2; i < 23; i++)
    {
        sum = (qosa_uint8_t)(sum + f[i]);
    }
    return sum;
}

/*----------------------------------------------------------------
 * 单帧解码
 *----------------------------------------------------------------*/
static void meter_decode(const qosa_uint8_t *f)
{
    qosa_uint32_t vp = meter_u24(f + 2);
    qosa_uint32_t vr = meter_u24(f + 5);
    qosa_uint32_t cp = meter_u24(f + 8);
    qosa_uint32_t cr = meter_u24(f + 11);
    qosa_uint32_t pp = meter_u24(f + 14);
    qosa_uint32_t pr = meter_u24(f + 17);
    qosa_uint8_t  upd = f[20];
    qosa_uint32_t pf = ((qosa_uint32_t)f[21] << 8) | (qosa_uint32_t)f[22];
    int           upd7;
    float         rv;
    float         rc;
    float         rp;

    s_data.state     = f[0];
    s_data.frames_ok = s_data.frames_ok + 1;
    s_last_ok_ms     = meter_now_ms();

    /* 0xAA：芯片误差修正失效，参数寄存器不可用，整帧丢弃，保留上一组值 */
    if (f[0] == 0xAA)
    {
        s_data.frames_bad = s_data.frames_bad + 1;
        return;
    }

    /* PF 进位：Update 的 bit7 每翻转一次代表 PF 溢出一次（+65536 个脉冲） */
    upd7 = (upd >> 7) & 0x01;
    if (s_upd7 < 0)
    {
        s_upd7 = upd7;
    }
    else if (upd7 != s_upd7)
    {
        s_upd7 = upd7;
        s_pf_wraps = s_pf_wraps + 1;
    }
    s_data.pf_count = s_pf_wraps * 65536u + pf;

    /* 寄存器为 0 说明该路还没测出来（无电压/无电流），比值按 0 处理 */
    if (vr == 0 || cr == 0 || pr == 0)
    {
        if (vr != 0 && cr != 0)
        {
            /* 只有功率寄存器异常：功率按电压电流相乘补 */
            rv = (float)vp / (float)vr;
            rc = (float)cp / (float)cr;
            s_data.voltage = rv * s_kv;
            s_data.current = rc * s_ki;
            s_data.power   = s_data.voltage * s_data.current;
        }
        else
        {
            s_data.voltage = 0.0f;
            s_data.current = 0.0f;
            s_data.power   = 0.0f;
        }
    }
    else
    {
        rv = (float)vp / (float)vr;
        rc = (float)cp / (float)cr;
        rp = (float)pp / (float)pr;

        s_data.voltage = rv * s_kv;
        s_data.current = rc * s_ki;
        s_data.power   = rp * s_kv * s_ki;
    }

    /* 空载死区：电流处于噪声量级时功率寄存器不可信（实测 0.08A 报 209W），
     * 功率与功率因数直接归 0，否则会误触发超功率保护。
     * 电流值本身保留，方便现场判断模块是否在正常采样。 */
    if (s_data.current < CX_METER_I_DEADBAND)
    {
        s_data.power = 0.0f;
    }

    s_data.apparent     = s_data.voltage * s_data.current;
    s_data.power_factor = (s_data.apparent > 1.0f) ? (s_data.power / s_data.apparent) : 0.0f;
    /* PF 物理上不可能超过 1：电流未标定时 P/(U*I) 会溢出，钳住避免上报非法值 */
    if (s_data.power_factor < 0.0f)
    {
        s_data.power_factor = 0.0f;
    }
    else if (s_data.power_factor > 1.0f)
    {
        s_data.power_factor = 1.0f;
    }
    s_data.frequency    = (s_data.voltage > 10.0f) ? 50.0f : 0.0f;
    s_data.valid        = 1;
}

/*----------------------------------------------------------------
 * 流式切帧：Windows/RTOS 驱动可能逐字节上报，必须是状态机而不是一次切
 *----------------------------------------------------------------*/
static void meter_consume(void)
{
    int i;
    int found;

    while (s_rx_len >= CX_METER_FRAME_LEN)
    {
        found = -1;
        for (i = 0; i + 1 < s_rx_len; i++)
        {
            if (meter_is_state_byte(s_rx[i]) && s_rx[i + 1] == 0x5A)
            {
                found = i;
                break;
            }
        }

        if (found < 0)
        {
            /* 没有帧头：只保留最后 1 字节（防止帧头被切断） */
            s_rx[0] = s_rx[s_rx_len - 1];
            s_rx_len = 1;
            return;
        }

        if (found > 0)
        {
            memmove(s_rx, s_rx + found, (size_t)(s_rx_len - found));
            s_rx_len -= found;
        }

        if (s_rx_len < CX_METER_FRAME_LEN)
        {
            return;
        }

        if (meter_checksum(s_rx) != s_rx[23])
        {
            s_data.frames_bad = s_data.frames_bad + 1;
            memmove(s_rx, s_rx + 1, (size_t)(s_rx_len - 1));
            s_rx_len -= 1;
            continue;
        }

        meter_decode(s_rx);
        memmove(s_rx, s_rx + CX_METER_FRAME_LEN, (size_t)(s_rx_len - CX_METER_FRAME_LEN));
        s_rx_len -= CX_METER_FRAME_LEN;
    }
}

static void meter_feed(const qosa_uint8_t *data, int len)
{
    int i;
    int room;

    if (len <= 0)
    {
        return;
    }

    room = (int)sizeof(s_rx) - s_rx_len;
    if (len > room)
    {
        /* 缓冲满：丢掉一半重新同步 */
        memmove(s_rx, s_rx + (s_rx_len / 2), (size_t)(s_rx_len - (s_rx_len / 2)));
        s_rx_len -= s_rx_len / 2;
        room = (int)sizeof(s_rx) - s_rx_len;
    }

    for (i = 0; i < len && i < room; i++)
    {
        s_rx[s_rx_len++] = data[i];
    }

    meter_consume();
}

/*----------------------------------------------------------------
 * 串口回调
 *----------------------------------------------------------------*/
static void meter_uart_cb(qosa_uart_cb_param_t *param)
{
    qosa_uint8_t buf[64];

    if (s_silent)
    {
        return;
    }

    if ((param->event_id & QOSA_UART_EVENT_RX_INDICATE) == 0)
    {
        return;
    }

    while (qosa_uart_read_available(param->port) > 0)
    {
        int n = qosa_uart_read_available(param->port);
        int r;

        if (n > (int)sizeof(buf))
        {
            n = (int)sizeof(buf);
        }

        r = qosa_uart_read(param->port, buf, (unsigned int)n);
        if (r <= 0)
        {
            break;
        }
        meter_feed(buf, r);
    }
}

/*----------------------------------------------------------------
 * 对外接口
 *----------------------------------------------------------------*/
static int meter_open_port(int port)
{
    qosa_uart_config_t         cfg;
    qosa_uart_status_monitor_t mon;
    qosa_uart_error_e          rc;

    memset(&cfg, 0, sizeof(cfg));
    cfg.baudrate   = CX_METER_BAUD;
    cfg.data_bit   = QOSA_UART_DATABIT_8;
    cfg.stop_bit   = QOSA_UART_STOP_1;
    cfg.parity_bit = QOSA_UART_PARITY_EVEN;   /* HLW8032 是 8E1，不是 8N1 */
    cfg.flow_ctrl  = QOSA_FC_NONE;
    qosa_uart_ioctl((qosa_uart_port_number_e)port, QOSA_UART_IOCTL_SET_DCB_CFG, (void *)&cfg);

    memset(&mon, 0, sizeof(mon));
    mon.callback   = meter_uart_cb;
    mon.event_mask = QOSA_UART_EVENT_RX_INDICATE;
    qosa_uart_register_cb((qosa_uart_port_number_e)port, &mon);

    rc = qosa_uart_open((qosa_uart_port_number_e)port);
    s_open_err = (int)rc;
    return (rc == QOSA_UART_SUCCESS) ? 0 : -1;
}

int cx_meter_init(void)
{
    memset(&s_data, 0, sizeof(s_data));
    s_rx_len  = 0;
    s_upd7    = -1;
    s_pf_wraps = 0;
    s_silent  = 0;

    /* 17/18 脚复用成 UART1：实测必需，去掉就一个字节都收不到 */
#if CX_METER_SET_PINMUX
    qosa_pin_set_func((qosa_pin_num_e)CX_METER_RX_PIN, CX_METER_PIN_FUNC);
    qosa_pin_set_func((qosa_pin_num_e)CX_METER_TX_PIN, CX_METER_PIN_FUNC);
#endif

    /* 若平台已先打开过这一路，先关掉再开，避免 BUSY */
    qosa_uart_close(CX_METER_UART_PORT);
    qosa_task_sleep_ms(30);

    if (meter_open_port(CX_METER_UART_PORT) != 0)
    {
        s_opened = 0;
        mprintf("[meter] open uart %d failed, rc=%d\r\n",
                (int)CX_METER_UART_PORT, s_open_err);
        return -1;
    }

    s_opened = 1;
    mprintf("[meter] HLW8032 on uart %d (pin %d/%d func %d), 4800-8E1\r\n",
            (int)CX_METER_UART_PORT, (int)CX_METER_RX_PIN, (int)CX_METER_TX_PIN,
            (int)CX_METER_PIN_FUNC);
    return 0;
}

void cx_meter_get(cx_meter_data_t *out)
{
    if (out == QOSA_NULL)
    {
        return;
    }

    *out = s_data;

    if (s_data.valid == 0)
    {
        return;
    }

    /* 超过 3 秒没有新帧：模块掉线或线松了，标记无效，避免用旧值算电量 */
    if ((meter_now_ms() - s_last_ok_ms) > CX_METER_STALE_MS)
    {
        out->valid = 0;
    }
}

int cx_meter_online(void)
{
    cx_meter_data_t d;

    cx_meter_get(&d);
    return d.valid ? 1 : 0;
}

float cx_meter_kv(void)
{
    return s_kv;
}

float cx_meter_ki(void)
{
    return s_ki;
}

void cx_meter_set_kv(float kv)
{
    if (kv > 0.0f)
    {
        s_kv = kv;
    }
}

void cx_meter_set_ki(float ki)
{
    if (ki > 0.0f)
    {
        s_ki = ki;
    }
}

int cx_meter_cal_voltage(float real_v)
{
    if (real_v <= 0.0f || s_data.voltage <= 1.0f)
    {
        return -1;
    }

    /* 按当前显示值与实测值的比例直接校正系数 */
    s_kv = s_kv * (real_v / s_data.voltage);
    mprintf("[meter] cal V: real=%.1f shown=%.1f -> Kv=%.2f\r\n",
            (double)real_v, (double)s_data.voltage, (double)s_kv);
    return 0;
}

int cx_meter_cal_power(float real_w)
{
    if (real_w <= 0.0f || s_data.power <= 0.5f)
    {
        return -1;
    }

    /* 功率 = (PP/P)*Kv*Ki，Kv 已定，按比例反解 Ki */
    s_ki = s_ki * (real_w / s_data.power);
    mprintf("[meter] cal P: real=%.0f shown=%.0f -> Ki=%.3f\r\n",
            (double)real_w, (double)s_data.power, (double)s_ki);
    return 0;
}

/*----------------------------------------------------------------
 * 纯监听：假设 port 已经打开，只听 ms 毫秒统计字节/帧
 *----------------------------------------------------------------*/
static int meter_listen(int port, int ms, int *out_bytes, int *out_frames)
{
    static qosa_uint8_t pbuf[64];
    qosa_uint8_t        buf[64];
    int                 plen = 0;
    int                 bytes = 0;
    int                 frames = 0;
    qosa_uint32_t       t0;

    if (out_bytes != QOSA_NULL)
    {
        *out_bytes = 0;
    }
    if (out_frames != QOSA_NULL)
    {
        *out_frames = 0;
    }

    s_silent = 1;

    t0 = meter_now_ms();
    while ((meter_now_ms() - t0) < (qosa_uint32_t)ms)
    {
        int avail = qosa_uart_read_available((qosa_uart_port_number_e)port);

        if (avail <= 0)
        {
            qosa_task_sleep_ms(5);
            continue;
        }
        if (avail > (int)sizeof(buf))
        {
            avail = (int)sizeof(buf);
        }

        {
            int r = qosa_uart_read((qosa_uart_port_number_e)port, buf, (unsigned int)avail);
            int i;

            if (r <= 0)
            {
                break;
            }
            bytes += r;

            for (i = 0; i < r && plen < (int)sizeof(pbuf); i++)
            {
                pbuf[plen++] = buf[i];
            }

            /* 就地切帧统计 */
            i = 0;
            while (plen - i >= CX_METER_FRAME_LEN)
            {
                if (meter_is_state_byte(pbuf[i]) && pbuf[i + 1] == 0x5A
                    && meter_checksum(pbuf + i) == pbuf[i + 23])
                {
                    frames++;
                    i += CX_METER_FRAME_LEN;
                }
                else
                {
                    i++;
                }
            }
            if (i > 0)
            {
                memmove(pbuf, pbuf + i, (size_t)(plen - i));
                plen -= i;
            }
        }
    }

    s_silent = 0;

    if (out_bytes != QOSA_NULL)
    {
        *out_bytes = bytes;
    }
    if (out_frames != QOSA_NULL)
    {
        *out_frames = frames;
    }
    return 0;
}

/*----------------------------------------------------------------
 * 端口扫描：不是计量口就临时打开、听完关掉再恢复计量口
 *----------------------------------------------------------------*/
int cx_meter_probe(int port, int ms, int *out_bytes, int *out_frames)
{
    int ret;

    if (port != (int)CX_METER_UART_PORT)
    {
        if (meter_open_port(port) != 0)
        {
            return -1;
        }
        ret = meter_listen(port, ms, out_bytes, out_frames);
        qosa_uart_close((qosa_uart_port_number_e)port);
        if (meter_open_port((int)CX_METER_UART_PORT) != 0)
        {
            s_opened = 0;
        }
        return ret;
    }

    return meter_listen(port, ms, out_bytes, out_frames);
}

/*----------------------------------------------------------------
 * 引脚复用号试探（诊断用）
 *
 * 关闭串口 -> 把 pin 设成 func -> 重开 -> 听 ms 毫秒 -> 报收字节/帧数。
 * 用途：不同批次固件/不同 pad 的 UART 复用号不一样，用它一次把
 *       0~7 扫一遍，能收到帧的那个 func 就是正确的。
 *----------------------------------------------------------------*/
int cx_meter_mux_try(int port, int pin, int func, int ms, int *out_bytes, int *out_frames)
{
    qosa_pinctrl_error_e prc;
    int                  rc;

    if (out_bytes  != QOSA_NULL) { *out_bytes  = 0; }
    if (out_frames != QOSA_NULL) { *out_frames = 0; }

    /* 先把计量口关掉，避免两个口抢同一组引脚 */
    qosa_uart_close(CX_METER_UART_PORT);
    qosa_task_sleep_ms(30);

    prc = qosa_pin_set_func((qosa_pin_num_e)pin, (qosa_uint8_t)func);
    s_last_mux_err = (int)prc;

    s_open_err = 0;
    if (meter_open_port(port) != 0)
    {
        s_opened = 0;
        /* 打开失败也要把计量口恢复回来，别让设备一直哑着 */
        (void)meter_open_port((int)CX_METER_UART_PORT);
        return -1;
    }
    s_opened = 1;

    rc = meter_listen(port, ms, out_bytes, out_frames);

    if (port != (int)CX_METER_UART_PORT)
    {
        qosa_uart_close((qosa_uart_port_number_e)port);
        (void)meter_open_port((int)CX_METER_UART_PORT);
    }

    return rc;
}

int cx_meter_last_err(int *mux_rc, int *open_rc)
{
    if (mux_rc  != QOSA_NULL) { *mux_rc  = s_last_mux_err; }
    if (open_rc != QOSA_NULL) { *open_rc = s_open_err; }
    return 0;
}

/*----------------------------------------------------------------
 * 引脚电平采样（诊断用）
 *
 * 把引脚临时切回 GPIO 输入，按 1ms 间隔采若干次，统计高/低电平与跳变次数。
 * 用途：判断计量模块的 TX 到底有没有在发数据——
 *   高低都明显不为 0、跳变很多 -> 线上确实在传数据（问题在串口配置）
 *   几乎全低                  -> 线被拉到地（短路、虚焊、模块没输出）
 *   几乎全高                  -> 空闲高电平（模块没发帧，或分压没接）
 *----------------------------------------------------------------*/
int cx_meter_rx_level(int pin, int samples, int *high, int *low, int *flip)
{
    qosa_pin_cfg_t    cfg;
    qosa_gpio_level_e lv = QOSA_GPIO_LEVEL_LOW;
    int               h = 0;
    int               l = 0;
    int               f = 0;
    int               prev = -1;
    int               i;

    if (high != QOSA_NULL) { *high = 0; }
    if (low  != QOSA_NULL) { *low  = 0; }
    if (flip != QOSA_NULL) { *flip = 0; }
    if (samples <= 0)
    {
        samples = 300;
    }

    /* 串口外设占着这个脚，先关掉再切功能 */
    qosa_uart_close(CX_METER_UART_PORT);
    qosa_task_sleep_ms(20);

    memset(&cfg, 0, sizeof(cfg));
    if (qosa_get_pin_default_cfg((qosa_uint8_t)pin, &cfg) != QOSA_GPIO_SUCCESS)
    {
        qosa_pin_set_func((qosa_pin_num_e)pin, CX_METER_PIN_FUNC);
        (void)meter_open_port(CX_METER_UART_PORT);
        return -1;
    }

    qosa_pin_set_func((qosa_pin_num_e)pin, 0);          /* AF0 = GPIO */
    qosa_gpio_init(cfg.gpio_num, QOSA_GPIO_DIRECTION_INPUT,
                   QOSA_GPIO_PULL_NONE, QOSA_GPIO_LEVEL_LOW);

    for (i = 0; i < samples; i++)
    {
        if (qosa_gpio_get_level(cfg.gpio_num, &lv) == QOSA_GPIO_SUCCESS)
        {
            int v = (lv == QOSA_GPIO_LEVEL_HIGH) ? 1 : 0;

            if (v)
            {
                h++;
            }
            else
            {
                l++;
            }
            if ((prev >= 0) && (v != prev))
            {
                f++;
            }
            prev = v;
        }
        qosa_task_sleep_ms(1);
    }

    /* 采样完把脚还给串口：固定恢复成实测可用的那组复用，别按被采样脚恢复，
     * 否则把 RX 脚（比如 17）留在 GPIO 功能上会把计量链路弄哑 */
    qosa_pin_set_func((qosa_pin_num_e)CX_METER_RX_PIN, CX_METER_PIN_FUNC);
    qosa_pin_set_func((qosa_pin_num_e)CX_METER_TX_PIN, CX_METER_PIN_FUNC);
    (void)meter_open_port(CX_METER_UART_PORT);

    if (high != QOSA_NULL) { *high = h; }
    if (low  != QOSA_NULL) { *low  = l; }
    if (flip != QOSA_NULL) { *flip = f; }
    return 0;
}
