#ifndef __CX_METER_H__
#define __CX_METER_H__

/*================================================================
 * HLW8032 电能计量模块驱动（50A 穿心互感器版）
 *
 * 模块 P1 三针：5V / GND / TX（只发不收）
 *   - 4800bps，起始位 + 8 数据位 + 偶校验 + 停止位（8E1）
 *   - 24 字节一帧，帧头 State + 0x5A，末字节为前 21 字节之和的低 8 位
 *   - 帧间隔实测约 107ms（手册标称 50ms）
 *
 * 接在模组 AUX_UART 上（28 脚 = AUX_RXD），原 GNSS 用同一个 UART，
 * 本项目不用 GNSS，故整路让给计量。
 *================================================================*/

#include "qosa_def.h"
#include "qosa_uart.h"

/* 1 = 用计量模块顶替 ADC 假数据；量产保持 1 */
#ifndef CX_SW_METER_ENABLE
#define CX_SW_METER_ENABLE          (1)
#endif

/* 引脚/端口对照（权威来源：SDK 自带 qos_applications/apps/uart_demos/uart_demo.h 的
 * PINMUX 表，与本模组同平台）：
 *      UART0 = 38(RX)/39(TX) func 1
 *      UART1 = 17(RX)/18(TX) func 1   <-- 本项目用这一路
 *      UART2 = 28(RX)/29(TX) func 3
 *      UART3 = 63(RX)/62(TX) func 3
 *
 * 实测（$$rxlevel）：计量模块 TX 接在模组 17 脚上，采样 300 次 high=199 low=101
 * flip=92（DATA-OK）；28/29 脚全高、零跳变，没有信号。
 * 所以必须 端口(UART1) 与 引脚(17/18)+功能号(1) 三者一致，缺一不可：
 * 之前只改引脚、仍开 PORT_2，或只开 PORT_2 不配引脚，都是 ok=0。 */
#define CX_METER_UART_PORT          QOSA_UART_PORT_1
#define CX_METER_RX_PIN             (17)        /* UART1_RX，EVB 丝印 RXD2 */
#define CX_METER_TX_PIN             (18)        /* UART1_TX，模块只发不收，仅为配全 */
#define CX_METER_PIN_FUNC           (1)         /* 17/18 脚的 UART1 功能号 */

/* 1 = 初始化时把 17/18 脚复用成 UART1（必须开，实测必需） */
#ifndef CX_METER_SET_PINMUX
#define CX_METER_SET_PINMUX         (1)
#endif
#define CX_METER_BAUD               QOSA_UART_BAUD_4800

#define CX_METER_FRAME_LEN          (24)
#define CX_METER_STALE_MS           (3000)      /* 超过 3 秒没收到合格帧判为掉线 */

/* 标定系数：V = (VP/V)*Kv，I = (CP/C)*Ki，P = (PP/P)*Kv*Ki
 * Kv 出厂默认 537（按厂家示例帧反解），首次上电后用 $$metercal 实测覆盖
 * Ki 与 CT 变比有关，默认 1.0 只保证量级，必须实测标定 */
#ifndef CX_METER_KV_DEFAULT
#define CX_METER_KV_DEFAULT         (537.0f)
#endif
#ifndef CX_METER_KI_DEFAULT
#define CX_METER_KI_DEFAULT         (1.0f)
#endif

/* 空载死区（A）：电流低于该值时，功率寄存器读数是噪声，功率与 PF 直接报 0。
 * 实测未标定 Ki 时空载 0.08A 会算出 209W，会误触发超功率保护。
 * 50A 量程下 0.12A 只占 0.24% FS，当空载判掉是安全的；
 * 实测标定 Ki 后可下调到 0.05 左右。 */
#ifndef CX_METER_I_DEADBAND
#define CX_METER_I_DEADBAND         (0.12f)
#endif

typedef struct
{
    float         voltage;      /* 有效值 V */
    float         current;      /* 有效值 A */
    float         power;        /* 有功功率 W */
    float         apparent;     /* 视在功率 VA */
    float         power_factor; /* 功率因数 */
    float         frequency;    /* 频率 Hz（HLW8032 无频率寄存器，按 50 固定） */
    qosa_uint32_t pf_count;     /* PF 脉冲累计（含 65536 进位） */
    qosa_uint32_t frames_ok;    /* 上电以来合格帧数 */
    qosa_uint32_t frames_bad;   /* 上电以来校验失败帧数 */
    qosa_uint8_t  state;        /* 最近一帧 State 寄存器 */
    qosa_uint8_t  valid;        /* 1 = 3 秒内收到过合格帧 */
} cx_meter_data_t;

/* 初始化串口与解析状态，返回 0 成功 */
int  cx_meter_init(void);

/* 引脚电平诊断：把 pin 临时切成 GPIO 输入采样 samples 次（1ms 间隔），
 * 统计高电平和低电平个数以及跳变次数。用于判断计量模块 TX 是否真的有数据。
 * 返回 0 成功，-1 引脚不存在 */
int  cx_meter_rx_level(int pin, int samples, int *high, int *low, int *flip);

/* 取一份快照（内部已判掉线） */
void cx_meter_get(cx_meter_data_t *out);

/* 1 = 模块在线 */
int  cx_meter_online(void);

/* 标定系数读写 */
float cx_meter_kv(void);
float cx_meter_ki(void);
void  cx_meter_set_kv(float kv);
void  cx_meter_set_ki(float ki);

/* 用万用表实测值反解系数，返回 0 成功 */
int  cx_meter_cal_voltage(float real_v);
int  cx_meter_cal_power(float real_w);

/* 端口扫描：把 port 当计量口试 ms 毫秒，返回收字节数与合格帧数 */
int  cx_meter_probe(int port, int ms, int *out_bytes, int *out_frames);

/* 端口/引脚/复用号三维试探：把 pin 设成 func，用 port 听 ms 毫秒 */
int  cx_meter_mux_try(int port, int pin, int func, int ms, int *out_bytes, int *out_frames);

/* 取最近一次试探的错误码：mux_rc = qosa_pin_set_func 返回，open_rc = qosa_uart_open 返回 */
int  cx_meter_last_err(int *mux_rc, int *open_rc);

#endif /* __CX_METER_H__ */
