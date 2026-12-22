#ifndef         _CX_AUTO_CONFIG_H_
#define         _CX_AUTO_CONFIG_H_
#include "qosa_sys.h"

#define UPDATELEN                   32
#define SETTINGLEN                  64

#define MQTT_PK_FLAG   "11"


typedef struct {
    char *pk;
    qosa_uint16_t port;
    char * host_name;
    char * client_id;
    char * user_name;
    char * password;
    char  *pubKey;
}CX_AUTO_CONFIG_T;

extern const CX_AUTO_CONFIG_T cx_auto_config;

extern char *const GpsUpdateData[UPDATELEN];
extern char *const GpsSettingData[SETTINGLEN];
extern char *const alarm_define[];
extern char *const fota_error_info[];

#define ALARM_VIBRATE               0
#define ALARM_REMOVE                1
#define ALARM_LOWERPOWER            2
#define ALARM_SHIFT                 3
#define ALARM_SOS                   4
#define ALARM_BLE_BREAK             5
#define ALARM_SHOOT                 6
#define ALARM_NEAR                  7
#define ALARM_UNCAP_OPEN            8   // 
#define ALARM_UNCAP_CLOSE           9   // not cap hat, will alarm
#define ALARM_FALL                  10
#define ALARM_SILENT                11
#define ALARM_SILENT_END            12
#define ALARM_POWER_OFF             13

#define FOTA_START                  0
#define FOTA_BIN_FILE_ERROR         1
#define FOTA_INTERNAL_ERROR         2
#define FOTA_FTP_IPERROR            3
#define FOTA_FTP_NO_BINFILE         4
#define FOTA_FTP_DOWNLOAD_BREAK     5
#define FOTA_FTP_OK                 6

#define MSG_TYPE                    0
#define MSG_FOTA                    1
#define MSG_PARSE_FAIL              2
#define MSG_UWBFOTA                 3   
#define MSG_UNKONW                  (-1)

#endif
