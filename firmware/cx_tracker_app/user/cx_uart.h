#ifndef CX_UART_H
#define CX_UART_H

#ifdef __cplusplus
extern "C" {
#endif

#include "qosa_def.h"
#include "qosa_sys.h"

/*===========================================================================
 *Definition
  ===========================================================================*/
#define CX_USB_PRINTER_ENABLE   1

#define CX_UART1_PORT           QOSA_UART_PORT_1
#define CX_UART2_PORT           QOSA_UART_PORT_2
#define CX_UART3_PORT           QOSA_UART_PORT_3





/*===========================================================================
 *  Macro Definition
 ===========================================================================*/

#define CONFIG_UNIRTOS_UART_DEMO_TASK_STACK_SIZE 4096
#define UNIR_UART_DEMO_TASK_PRIO                 QOSA_PRIORITY_NORMAL

#define GNSS_UART_PORT                          QOSA_UART_PORT_2
#define BLE_UART_PORT                           QOSA_UART_PORT_0
#define EXT_UART_PORT                           QOSA_UART_PORT_1

#define UNIR_TEST_UART_TX_PIN                    UNIR_UART1_TX_PIN
#define UNIR_TEST_UART_RX_PIN                    UNIR_UART1_RX_PIN
#define UNIR_TEST_UART_PIN_FUNC                  UNIR_UART1_PIN_FUNC
/* 引脚定义需参照实际平台的PINMUX表格进行配置，各平台定义存在差异 
  The pin definitions need to be configured according to the PINMUX table of the actual platform.
  There are differences in the definitions for each platform.*/
#define BLE_UART0_TX_PIN                        (39)
#define BLE_UART0_RX_PIN                        (38)
#define BLE_UART0_PIN_FUNC                      (1)

#define EXT_UART1_TX_PIN                        (18)
#define EXT_UART1_RX_PIN                        (17)
#define EXT_UART1_PIN_FUNC                      (1)

#define GNSS_UART2_TX_PIN                        (29)
#define GNSS_UART2_RX_PIN                        (28)
#define GNSS_UART2_PIN_FUNC                      (3) // Alternate Function 3 UART3

#define UNIR_UART3_TX_PIN                        (62)
#define UNIR_UART3_RX_PIN                        (63)
#define UNIR_UART3_PIN_FUNC                      (3)

#define WIFI_BUFFER_DATA_LEN                    (2048)

/*===========================================================================
  *  Enum
  ===========================================================================*/

/**
  * @enum  qosa_uart_demo_case_e
  * @brief uart test case.
  */
typedef enum
{
    QOSA_UART_DEMO_OUTPUT = 0,       /*!< UART output test: continuous printing test */
    QOSA_UART_DEMO_READ_1,           /*!< UART read test 1: read as much as received */
    QOSA_UART_DEMO_READ_2,           /*!< UART read test 2: read 1024 bytes every 5 seconds, other caching (can be used to test flow control) */
    QOSA_UART_DEMO_BAUDRATE,         /*!< UART baud rate switching test: test switching between various baud rates */
    QOSA_UART_DEMO_CHANGE_CCIO_MODE, /*!< CCIO mode switching test: AT mode for 20s, user UART mode for 20s, print prompts during switching (this test is only for EIGEN platform, no effect on other platforms) */
    QOSA_UART_DEMO_MAX,
} qosa_uart_demo_case_e;

void unir_demo_uart_case_switch(qosa_uart_demo_case_e caseNo);
void unir_uart_demo_init(void);




/*========================================================================
 *  Variable Definition
 *========================================================================*/


/*========================================================================
 *  function Definition
 *========================================================================*/



#define DEBUG_ENABLE 1
#if DEBUG_ENABLE > 0
extern int mprintf(const char *fmt, ...);
//#define cx_uart_log(format, ...)  mprintf( "%s() %d " format "\r\n", __FUNCTION__, __LINE__,##__VA_ARGS__)

#undef printf
extern int printf(const char *fmt, ...);

extern int cx_uart_log(const char *fmt,...);
#else
#define mprintf(FORMAT,...)
#define cx_uart_log(fmt, ...)
#endif


extern int cmdprintf(int idx,const char *fmt, ...);
extern char g_gga_buffer[];
extern void cx_uart_init(void);
extern void cx_gnss1_send(unsigned char *buffer,int len);
extern void cx_eg800z_aux_send(unsigned char *buffer,int len);
extern void cx_uart_br_config(int com,int br);
extern void cx_uart_bitrate_check();
extern void cx_uart_set_br(int uart_idx,int br);
extern void cx_uart_set_br_init(void);
extern void bt_uart_rx_callback(void);

#ifdef __cplusplus
} /*"C" */
#endif

#endif /* CX_UART_H */

