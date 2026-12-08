# OBD 装车实测清单

固件实现见 [operation-logic.md 第 11 节](operation-logic.md#11-汽车模式仪表直连-obd-接头2026-12-07)，接头调研和要核对的事项（V1–V11）见 [obd-adapter.md](obd-adapter.md) 第 7.6 节。下面按装车顺序排。日志标签都是 `obd`，串口里 `grep "obd:"`。

准备：
- 固件关掉演示数据（menuconfig → S3-Gate → 演示数据 = n）。开着时日志只有一行 `demo build: OBD off`，OBD 不工作。
- 接头插好，车钥匙到 ON 或发动。手机上的 Car Scanner 之类别连这个接头（它一次只让一个设备连）。
- 仪表切到汽车模式。

## R1 开机和内存

- 看：`obd: started, no adapter yet, proto 0, internal free N`。记下 N。
- 看：`obd: car mode on`。不在汽车模式时不扫描，这行不出现就先检查模式。

## R2 扫描和连接（obd-adapter.md V1）

- 看：`obd: found XX:XX:XX:XX:XX:XX rssi=-NN`。20 秒内没出现：表盘、菜单读到的状态是「找不到接头」，日志之后按 2、4、8…60 秒重扫。
  - 没出现时用手机 nRF Connect 扫一下：接头的 BLE 名（2S 是 `IOS-Vlink`）、广播里有没有服务 UUID、RSSI。没记住接头时只连 RSSI ≥ -80 的；广播里没有 18F0/FFF0/FFE0 又名字不在 `obd.c` 的 `NAMES` 里，就要加。
- 看：`obd: connected`、`obd: mtu=NN`、`obd: svc 0x18f0 rx 0x2af0 tx 0x2af1`（其他接头可能是 fff0/fff1/fff2 或 ffe0/ffe1/ffe1）。
- 看：`obd: notify on, tx=0x00NN`。后面带 `(write with rsp)` 说明写特征没有「写不需回应」，记下来。
- 出现 `cccd needs encryption` 说明接头要加密，看下一行是不是 `notify on`。
- 看：`obd: link ready, internal free N min M`。和 R1 的 N 比，记下差值和 M。M 低于 1 KB 要报告。

## R3 初始化（V2、V5、V9）

每条初始化命令和回答都打一行 `obd: 命令 -> 回答`（回车换成 `|`）。逐条核对：

- `ATWS -> ...ELM327 v2.3...`、`ATI -> ELM327 v2.3`。
- `ATRV -> 12.6V` 这种格式。回 `?` 说明不认 ATRV，之后改问 0142。拿万用表量 OBD 口 16 号脚，记下差值（V3）。
- `0100 -> 4100XXXXXXXX`。第一次全自动搜索协议，K 线车可能十几秒。记下支持表原文。回 `NO DATA`、`UNABLE TO CONNECT`：车没上电，状态变「车辆没回应」。
- `ATDPN -> A6` 这类，接着 `obd: protocol 6 saved`。
- `obd: adapter saved`：接头地址存了。下次开机直接连它（`found ... (bound)`）。
- CAN 车：`ATSH7E0 -> OK`、`ATCRA7E8 -> OK`、`0100 -> 4100...`。如果锁定后这条 `0100` 是 `NO DATA`，会接着看到 `ATAR`、`ATSH7DF`，说明发动机电脑不在 7E8，记下来。
- `0120`、`0140`、`0160`… 的回答：记下原文，看有没有 0x2F（油量）、0x42、0x46、0x51、0xA4。
- 看：`obd: phase 1 -> 2`（进入轮询）、`obd: state 4`（实时）。

## R4 轮询（V4）

- 每 5 秒一行：`obd: live 28.0/s rpm 812 kmh 0 cool 85 volt 14.2 fuel 63 thr 15 gear - proto 6 locked`。
  - `/s` 是每秒回包数。低于 10 说明车慢或接头慢；记下来，决定周期要不要放宽。
  - 带 `split`：车不接受 `010C0D` 合并，转速车速分开问了。
  - 值是 -1 / -99 的项：车不支持或读不到。对着 R3 的支持表看对不对。
- 表盘：转速、水温、电压格有数，底部胶囊「实时」。和原车仪表比：转速差 < 50 rpm，水温差 < 3 ℃，车速 OBD 一般比原车表低 0–3 km/h、比 GPS 高几个百分点。
- 开动后看车速：手机连着、导航开着时，车速应该用 OBD 的（比手机跟手，进隧道不断）。
- 档位：`gear` 一直是 `-` 说明车不支持 A4（多数车）。是数字时和实际档位比；P/R/N 标准 OBD 不报，这时应显示「--」。
- 油量：和原车表比。续航要先在 App 填油箱 `tank`。
- 续航：每加满一次油记里程和加油量，算实际油耗，和 `range_km` 反推的平均油耗比。车没有 MAF（R3 的支持表里没有 0x10）时续航只按默认油耗算。
- 负荷：怠速 20–35%，急加速接近 100%。C23 的橙针跟着动。
- 总里程：和原车表比，C23 底部里程格。多数车不支持 0xA6，这时格子一直是「-」。

## R5 熄火和再发动（V8、V9）

- 熄火（钥匙到 OFF）：几秒内 `obd: phase 2 -> 3`、`obd: state 5`。表盘这些格变「--」，胶囊变「未连接」。
- 熄火期间每 5 秒一对 `ATRV -> 12.4V`、`0100 -> NO DATA`。
- 3 分钟内重新发动：`0100 -> 4100...`，回到 `phase 3 -> 2`、实时。从发动到表盘有数应在 5 秒内。
- 熄火 3 分钟以上、电压 < 13.0 V：`obd: ignition off, disconnect to let adapter sleep`。之后 10 分钟内不再连，状态仍是「车辆没回应」。
  - 秒表 + 看接头的灯：断开后多久灯灭（接头睡着）。记下来（V8）。
  - 10 分钟后会重连一次，车还没上电就 15 秒后再断开。看这一次连接会不会把睡着的接头叫醒、重置它的睡眠计时（V8）。
- 停车 10 分钟内想马上用：重启仪表，或者（以后有菜单入口时）点「搜索」。

## R6 断线和重连

- 拔掉接头再插回：`obd: disconnected reason=...`，之后按 2、4、8 秒重扫，插回后自动连上、重新初始化。
- 接头上电时会主动发版本号：如果在轮询中看到 `phase 2 -> 1`，就是认出了它、从头初始化。
- 离开汽车模式（切到摩托或自行车）：`obd: car mode off`、`disconnected`，之后不再扫描。切回来重新连。

## R7 别的设备

- 手机用经典蓝牙连着 `Android-Vlink` 时，仪表能不能连上 BLE（V10）。
- 同时绑定了心率带和功率计、附近又有踏频传感器时，OBD 可能是第 5 条连接，连不上（NimBLE 最多 4 条）。日志会反复 `connect failed`。遇到就记下来。

## R8 忘记接头

现在没有菜单入口（设置页还没有）。要换接头：擦 NVS 命名空间 `obd`，或者以后在菜单里调 `obd_forget()`。
