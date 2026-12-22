# 联调与验收脚本

依赖：`pip install paho-mqtt pyserial`。仓库内所有 broker / 账号 / 设备号均为占位符，运行前通过参数传入真实环境。

## paho_shell.py — 交互式 MQTT 调试终端

```bash
python paho_shell.py --host <broker> --user <user> --pwd <pwd> --did <SN>
```

启动后订阅 `4gswitch/{pid}/{did}/#`，实时打印设备上行；支持快捷命令：

```text
status       get{type:"status"}          触发属性上报
setting      get{type:"setting"}         读配置
on / off     control{switch}             合闸 / 分闸
sim 230,5    control{simPower}           注入模拟电压/电流（调试固件）
simclear     清除注入
reset        control{type:"reset"}       复位解锁
unbind       control{type:"unbind"}      解绑（保留定时表）
factory      control{type:"factoryReset"} 恢复出厂并重启
q            退出
```

也支持通用方式：`control {"switch":"on"}`、`get {"type":"setting"}`、`setTimers {...}`。

## verify_v13.py — 烧录后两阶段验收

验证：setting 16 字段 / 无重复键 / 无温度字段 / 注入功率后电量累积 / `energyClear` 应答 / 清零后不回跳 / 重启后仍为 0。

```bash
# 阶段 A（需要可注入功率的调试固件 CX_SW_SIM_ENABLE=1）
python verify_v13.py --host <broker> --user <user> --pwd <pwd> --did <SN> --phase a

# 重启设备后跑阶段 B
python verify_v13.py --host <broker> --user <user> --pwd <pwd> --did <SN> --phase b
```

## watch_sim_swap.py — 插拔卡全过程监听

同时监听串口日志（USB CDC，默认 COM18）与 MQTT 上行，用于验证拔卡断链、重连与 `cfun` 重扫恢复。

```bash
python watch_sim_swap.py --serial COM18 --host <broker> --user <user> --pwd <pwd> --did <SN> --duration 150
```
