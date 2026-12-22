/*===========================================================================
 * include files
 ===========================================================================*/
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>



#include "qosa_sys.h"
#include "qosa_log.h"
#include "qosa_uart.h"
#include "qosa_gpio.h"
#include "qosa_def.h"


#include "cx_system.h"
#include "cx_uart.h"
#include "cx_gps.h"
#include "cx_uart_cmd.h"
#include "cx_quence_msg.h"
#include "cx_flash.h"
#include "cx_protocol_json.h"
#include "cx_bt_zdzt.h"
#include "qosa_pinctrl.h"
//#include "cx_acm0_uart.h"


/*===========================================================================
 *Definition
 ===========================================================================*/

#define CX_UART_RX_BUFF_SIZE                2048
#define CX_UART_TX_BUFF_SIZE                2048
#define MIN(a,b) ((a) < (b) ? (a) : (b))
#define USB_UART_SEND_MAX                   1024

#define CX_GNSS_LINE_BUF_SIZE               (CX_UART_RX_BUFF_SIZE + 129)

#define CX_MAIN_GNSS1_UART                  QOSA_USB_PORT_ACM0
#define CX_EC800G_AUX_UART                  QOSA_USB_PORT_ACM0

/*===========================================================================
 * Variate
 ===========================================================================*/

static char printk_buf[USB_UART_SEND_MAX + 8];


static void cx_uart_handle_rx(qosa_uart_port_number_e port, int cmd_index)
{
    static unsigned char rx_buf[CX_UART_RX_BUFF_SIZE + 1];
    int available = qosa_uart_read_available(port);
    int read_len = 0;

    if (available <= 0)
        return;

    read_len = qosa_uart_read(port, rx_buf, (unsigned int)MIN(available, CX_UART_RX_BUFF_SIZE));
    if (read_len <= 0)
        return;

    rx_buf[read_len] = '\0';
    cx_uart_cmd_parse((char *)rx_buf, read_len, cmd_index);
}

/*===========================================================================
 * Functions
 ===========================================================================*/
int mprintf(const char *fmt, ...)
{
    va_list args;
    int count;
    int len;

    // if(systemset.mprint_disable == 1)
    //     return 0;
    
    memset(printk_buf, 0, sizeof(printk_buf));
    va_start(args, fmt);
    count = vsnprintf(printk_buf, USB_UART_SEND_MAX, fmt, args);
    printk_buf[count]=0;
    len =  strlen(printk_buf);
    len = len > USB_UART_SEND_MAX ? USB_UART_SEND_MAX : len;
    qosa_uart_write(QOSA_USB_PORT_ACM0, (qosa_uint8_t *)printk_buf, len);
    va_end(args);
    return count;
}

/*===========================================================================
 * Functions
 ===========================================================================*/
int cmdprintf(int idx,const char *fmt, ...)
{
    va_list args;
    int count;
    int len;


    memset(printk_buf, 0, sizeof(printk_buf));
    va_start(args, fmt);
    count = vsnprintf(printk_buf, USB_UART_SEND_MAX, fmt, args);
    printk_buf[count]=0;
    len =  strlen(printk_buf);
    len = len > USB_UART_SEND_MAX ? USB_UART_SEND_MAX : len;
    if(idx == 0)
        qosa_uart_write(QOSA_USB_PORT_NMEA, (qosa_uint8_t *)printk_buf, len);
    else if(idx == 1)
        qosa_uart_write(CX_EC800G_AUX_UART, (qosa_uint8_t *)printk_buf, len);
        
    va_end(args);
    return count;
}

int cx_uart_log(const char *fmt, ...)
{
    va_list args;
    int count;
    int len;

    // if(systemset.mprint_disable == 1)
    //     return 0;
    
    memset(printk_buf, 0, sizeof(printk_buf));
    va_start(args, fmt);
    count = vsnprintf(printk_buf, USB_UART_SEND_MAX, fmt, args);
    printk_buf[count]=0;
    len =  strlen(printk_buf);
    len = len > USB_UART_SEND_MAX ? USB_UART_SEND_MAX : len;
    printk_buf[len] = '\r';
    printk_buf[len+1] = '\n';
    /* DEBUG-R1: NMEA 口在部分板上未枚举到主机，导致 cx_uart_log 的调试信息
     * 全部丢失。同时写一份到 ACM0（与 mprintf 同路），保证日志可见。*/
    qosa_uart_write(QOSA_USB_PORT_ACM0, (qosa_uint8_t *)printk_buf, len+2);
    qosa_uart_write(QOSA_USB_PORT_NMEA, (qosa_uint8_t *)printk_buf, len+2);
    va_end(args);
    return count;
}


int printf(const char *fmt, ...)
{
    va_list args;
    int count;
    int len;

    memset(printk_buf, 0, sizeof(printk_buf));
    va_start(args, fmt);
    count = vsprintf(printk_buf, fmt, args);
    printk_buf[count]=0;
    len =  strlen(printk_buf);
    len = len > USB_UART_SEND_MAX ? USB_UART_SEND_MAX : len;
    printk_buf[len] = '\r';
    printk_buf[len+1] = '\n';
    qosa_uart_write(QOSA_USB_PORT_NMEA, (qosa_uint8_t *)printk_buf, len+2);
    va_end(args);
    return count;
}

void cx_gnss1_send(unsigned char *buffer,int len)
{
    qosa_uart_write(CX_MAIN_GNSS1_UART, (qosa_uint8_t *)buffer, len);
}

void cx_eg800z_aux_send(unsigned char *buffer,int len)
{
    qosa_uart_write(CX_EC800G_AUX_UART, (qosa_uint8_t *)buffer, len);
}




/*===========================================================================
 *  Static API Functions
 ===========================================================================*/
/**
 * @brief UART事件回调处理函数
 *
 * 该函数用于�?�理UART�?口的各�?�事件指示，包括接收数据、发送完成和发送缓冲区低水位等事件�?
 * 当事件发生时，会将事件信�?通过UART发送出去�?
 *
 * @param cb_param UART回调参数结构体指针，包含�?口号、事件ID和用户数�?等信�?
 */
/*===========================================================================
 *  Static API Functions
 ===========================================================================*/
/**
 * @brief UART事件回调处理函数
 *
 * 该函数用于�?�理UART�?口的各�?�事件指示，包括接收数据、发送完成和发送缓冲区低水位等事件�?
 * 当事件发生时，会将事件信�?通过UART发送出去�?
 *
 * @param cb_param UART回调参数结构体指针，包含�?口号、事件ID和用户数�?等信�?
 */
/*===========================================================================
 *  Static API Functions
 ===========================================================================*/
/**
 * @brief UART事件回调处理函数
 *
 * 该函数用于�?�理UART�?口的各�?�事件指示，包括接收数据、发送完成和发送缓冲区低水位等事件�?
 * 当事件发生时，会将事件信�?通过UART发送出去�?
 *
 * @param cb_param UART回调参数结构体指针，包含�?口号、事件ID和用户数�?等信�?
 */
static char wifi_r_data[WIFI_BUFFER_DATA_LEN + 10] = {0};
void bt_uart_rx_callback(void) {
    int read_len = 0, copy_len = 0;
    // if(systemset.esp32_flag) {
    //     // if esp32 is ok, will use other function
    //     return;
    // }
    do{
        memset(wifi_r_data, 0, WIFI_BUFFER_DATA_LEN + 10);
        read_len = 0;
        read_len = qosa_uart_read(BLE_UART_PORT, (unsigned char *)wifi_r_data, WIFI_BUFFER_DATA_LEN);
        
        // 打印接收到的数据，调试用
        // if(read_len > 0) {
        //     mprintf("[BLE RX] len=%d data=", read_len);
        //     for(int i = 0; i < read_len; i++) {
        //         if((wifi_r_data[i] == 0x55) && (i > 0) && (wifi_r_data[i-1] == 0xaa))
        //             mprintf("\r\n[BLE RX] ");
                
        //         mprintf("%02x ", (unsigned char)wifi_r_data[i]);
        //     }
        //     mprintf("\r\n");
        // }
        
        cx_bt_data_parse((uint8_t *)wifi_r_data, read_len);
        copy_len += read_len;
    }while(read_len > 0);
}

void cx_uart_usb_notify_cb(qosa_uart_cb_param_t *cb_param)
{
    qosa_uart_port_number_e port = cb_param->port;
    if (cb_param->event_id & QOSA_UART_EVENT_RX_INDICATE)
    {
        /* USB ACM0: idx=1 (cmdprintf -> CX_EC800G_AUX_UART) */
        cx_uart_handle_rx(port, 1);
    }
}

static void cx_uart_nmea_notify_cb(qosa_uart_cb_param_t *cb_param)
{
    qosa_uart_port_number_e port = cb_param->port;

    if (cb_param->event_id & QOSA_UART_EVENT_RX_INDICATE)
    {
        /* USB NMEA: idx=0 (cmdprintf -> QOSA_USB_PORT_NMEA) */
        cx_uart_handle_rx(port, 0);
    }
}

void cx_uart_init(void)
{
    // int ret = 0;

    qosa_uart_status_monitor_t monitor = {0};

    qosa_uart_config_t usb_cfg = {0};
    usb_cfg.baudrate = QOSA_UART_BAUD_115200;
    usb_cfg.flow_ctrl = QOSA_FC_NONE;
    usb_cfg.data_bit = QOSA_UART_DATABIT_8;
    usb_cfg.stop_bit = QOSA_UART_STOP_1;
    usb_cfg.parity_bit = QOSA_UART_PARITY_NONE;

    qosa_uart_ioctl(QOSA_USB_PORT_ACM0, QOSA_UART_IOCTL_SET_DCB_CFG, (void *)&usb_cfg);
    
    monitor.callback = cx_uart_usb_notify_cb;
    monitor.event_mask = QOSA_UART_EVENT_RX_INDICATE | QOSA_UART_EVENT_TX_COMPLETE;
    monitor.user_data = "Hello, Uart!";
    qosa_uart_register_cb(QOSA_USB_PORT_ACM0, &monitor);

    /* 配置UART�?口引脚功�? */
    //qosa_pin_set_func(UNIR_UART1_TX_PIN,UNIR_UART1_PIN_FUNC);
    //qosa_pin_set_func(UNIR_UART1_RX_PIN,UNIR_UART1_PIN_FUNC);
    /* 打开UART�?�? */
    qosa_uart_open(QOSA_USB_PORT_ACM0);

    // NMEA UART
    qosa_uart_status_monitor_t monitor_nmea = {0};
    monitor_nmea.callback = cx_uart_nmea_notify_cb;
    monitor_nmea.event_mask = QOSA_UART_EVENT_RX_INDICATE | QOSA_UART_EVENT_TX_COMPLETE;
    monitor_nmea.user_data = "Hello, NMEA Uart!";
    qosa_uart_register_cb(QOSA_USB_PORT_NMEA, &monitor_nmea);
    qosa_uart_open(QOSA_USB_PORT_NMEA);

    /* GNSS / BLE / EXT 三个串口本项目不用：GNSS 与 RTK 未实现，BLE 模块不存在，
     * EXT_UART 与调试口冲突。原 GNSS 那一路(UART2, pin28/29)整路让给 HLW8032 计量，
     * 由 cx_meter_init() 按 4800-8E1 打开，这里不再重复打开，否则会报 OPEN_REPEAT。 */


    return ;
}

void cx_uart_br_config(int com,int br)
{
    int ret = 0;
    qosa_uart_config_t uart_cfg = {0};
    /***********************************************************
    Note start:
        1.If the BAUD rate is QOSA_UART_BAUD_AUTO,a string of 'at'should be sent at least once to identify the baud rate.
        2.Once the baud rate is identified, it cannot be changed unless restarted.
    ************************************************************/
    uart_cfg.baudrate = br;
    uart_cfg.flow_ctrl = QOSA_FC_NONE;
    uart_cfg.data_bit = QOSA_UART_DATABIT_8;
    uart_cfg.stop_bit = QOSA_UART_STOP_1;
    uart_cfg.parity_bit = QOSA_UART_PARITY_NONE;

    ret = qosa_uart_ioctl(com, QOSA_UART_IOCTL_SET_DCB_CFG, (void *)&uart_cfg);
    if (QOSA_UART_SUCCESS != ret)
    {
        mprintf("qosa_uart_ioctl SET_DCB_CFG fail\r\n");
    }

    mprintf("ret: 0x%x\r\n", ret);
}

void cx_uart_bitrate_check()
{
    int flag = 0;
    if((systemset.com1_bitrate < 9600) &&
        (systemset.com1_bitrate > QOSA_UART_BAUD_2000000))
    {
        systemset.com1_bitrate = 115200;
        flag = 1;
    }
    
    if((systemset.com2_bitrate < 9600) &&
        (systemset.com2_bitrate > QOSA_UART_BAUD_2000000))
    {
        systemset.com2_bitrate = 115200;
        flag = 1;
    }
    
    if((systemset.com3_bitrate < 9600) &&
        (systemset.com3_bitrate > QOSA_UART_BAUD_2000000))
    {
        systemset.com3_bitrate = 115200;
        flag = 1;
    }
    if(flag)
    {
        cx_save_flash_params(&systemset);
    }
}

void cx_uart_set_br(int uart_idx,int br) {
    qosa_uart_config_t dcb = {0};
	// ql_uart_get_dcbconfig(uart_idx, &dcb);
	mprintf("[%s][%d]baudrate:%d, data_bit:%d, stop_bit:%d, parity_bit:%d, flow_ctrl:%d \r\n", __func__, __LINE__, dcb.baudrate, dcb.data_bit, dcb.stop_bit, dcb.parity_bit, dcb.flow_ctrl);
	dcb.baudrate = br;
	// ql_uart_set_dcbconfig(uart_idx, &dcb);
    qosa_uart_ioctl(uart_idx, QOSA_UART_IOCTL_SET_DCB_CFG, (void *)&dcb);
}

void cx_uart_set_br_init(void) {
    if(GNSS_NORMAL == systemset.rtk_mode) {
        if(systemset.gnss_br == 0)
            cx_uart_set_br(GNSS_UART_PORT,9600);
        else
            cx_uart_set_br(GNSS_UART_PORT,115200);
    }else {
        cx_uart_set_br(GNSS_UART_PORT,115200);
    }

}
