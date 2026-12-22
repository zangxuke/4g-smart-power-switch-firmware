#include "cx_auto_config.h"


#define TEST 0
#define MQTT_TEST 0

const CX_AUTO_CONFIG_T cx_auto_config=
{
    "demo\0", // product key placeholder
    1883,
    "broker.example.com\0",   // MQTT broker (placeholder)
    "000000\0",
    "demo_user\0",
    "demo_password\0",
    "\0",

};
/*
"0x":LBS(纬度)；
"0y":LBS(经度)；
"1x":GPS(纬度)；
"1y":GPS(经度)；
"mc":wifi mac值，最多上传5个；空时为大写NULL
"bs":基站信息，“imei=xxxxx&bts=xxxxx&nearbts=xxxx|xxxx|xxxx”，其中bts字段拼接如下：mcc,mnc,lac,cellid,bdm
"ba":电量百分比；
"tm":运行时长,自模块上电开机算起；
"gm":GSM信号强度；(可选) 
"gn":GPS卫星数量；（可选）；
"1s":速度；（可选： km/h）
"1d":方向；（可选： 0~360度，0为正北，90为东，180为南，270为西）
"1h":海拔；（可选：单位，米）
"1a":GPS坐标定位精度；（可选：定位精度，米）
"gs":加速度传感器；（可选）G-sensor;暂时不用
"as":空气压力传感器；（可选）；暂时不用
"gt":"GPS数据上传间隔，单位秒，数值等同于工作模式；可选
*/

char *const GpsUpdateData[UPDATELEN]={\
"0x", "0y", "1x", "1y", "mc", "ba", "tm", "gm", \
"gn", "1s", "1d", "1h", "1a", "gs", "as", "bs", \
"gt", "wf", "qt", "un", "tm"};


/**
"g":加速度传感器报警级别，分012345等级，0为关闭，1为最敏感，5为最不敏感（可选）
"s":远程开关机命令，a5a5为开机，5a5b为关机，其它为不处理；（可选）
"l":实时获取位置，5a5b为获取位置，其它不处理（可选）
"r":恢复出厂指令，5a5b为恢复出厂，其它为不处理；（可选）
"e":远程关闭发动机指令，5a5b为关闭发动机，其它为不处理；（可选）；
"p":远程断电指令，5a5b为关闭电源，其它为不处理；（可选）；
"i":设置GPS数据上传时间间隔，单位秒，设备根据时间间隔区分具体模式；
省电模式:10秒、20秒、40秒、60秒，120秒，240秒，300秒；
定是模式:10分钟、30分钟、1小时，2小时，4小时，6小时，8小时，10小时，12小时，24
小时
在线模式:0，设备不再主动上传数据，用户通过type为"l"的指令主动获取位置；
"a":音频获取模式，0为单次获取，1为实时模式，有声音自动上传
"j":近距离报警发射信号强度设置，1~7共7个等级
"aud_t": tts text 
"h":high，跌落的高度
"fs":fall speed，跌落速度
"ac":acceleration that often appeared in crash,碰撞的加速度
"av":设置音量，范围1~11,其中11音量最大，1音量最小，默认音量为7



*/
char *const GpsSettingData[SETTINGLEN]=
  {"g",        "s",        "l",        "r",        "e",    "p",      "i",       "s_aud", \
   "hat",      "u",        "f",        "d",        "b",    "j",      "aud_t",   "h", \
   "fs",       "ac",       "ti",       "tl",       "av",   "wf_addr","wf_en",   "wf_mqtt", \
   "gnss_en",  "g_wf",     "a_speed",  "a_effect", "car",  "ble",    "hat1",    "uart1_cmd", \
   "uart2_cmd","uart3_cmd","uart4_cmd","uart5_cmd","u_delay","silent_t", "rtk_mode","ntrip", \
   "silent_sw", "ext_vdd", "update",   "appkey","rtcm_mqtt","chip_id","gnss_cnt",  "gnss_br", \
   "atsleep", "ble_play",  "esp_en",   "ps", "hat_audio","ir","als","uart_cmd",\
   "http",      "record_t","aud_stop_del","uwb_ota","reconnect","uwb_en","sleep_dis","\0"};
/*
"v",:震动报警
"o",:防拆报警
"p",:低电报警
"s",:位移报警
"e",:SOS 报警
"b",:蓝牙断开告警
"k",:特殊告警（开枪）
"d",:近距离告警
*/

char *const alarm_define[20] = {"v",  "o",    "p",    "s",      "e",    "b",   "k",  "d",
                            "uncap","uncap","fall", "silent", "silent","power"};


char * const fota_error_info[10] = {
    "Start",
    "BinFileError",
    "InternalError",
    "IPError",
    "NoBinFind",
    "CanNotDownloadBinFile",
    "Success"
};




