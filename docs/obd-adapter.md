# OBD 适配器：Vgate iCar Pro 2S

2026-12-07 调研。只读网页和公开代码，没有实机。每条结论后面带出处；搜不到的写「没查到」。

## 0. 结论

汽车模式固定配 **Vgate iCar Pro 2S**。查下来它对我们是个合适的选择，原计划基本不用推翻：

- **能直连**。它是双模：手机用的经典蓝牙叫 `Android-Vlink`（配对码 1234），BLE 叫 `IOS-Vlink`（不用配对）。ESP32-S3 只有 BLE，所以仪表连 `IOS-Vlink`。BLE 接口是服务 `18F0`、通知 `2AF0`、写入 `2AF1`，2026 年 11 月有两个开源项目在 2S 上实测过。ARCHITECTURE 里「待核对」的那组 UUID 是对的。
- **够快**。实测每秒约 30–34 个请求。转速和车速可以做到每秒 10 次以上，原计划的 3–5 Hz 偏保守。
- **命令够用**。它答自己是 ELM327 v2.3。`ATRV`（读电压）、`ATSH`（改报头）、`ATCRA`（只收某个电脑的回包）都有开源项目在 2S 上用过。所以按车型发私有请求（Mode 22）在适配器这一侧没障碍，限制在车型资料。
- **省电要固件配合**。它熄火后约 15–30 分钟自己睡，睡着 3 mA，不会耗坏电瓶。但只要仪表一直连着、一直问，它就不睡。所以仪表在熄火后要主动断开，并且别频繁重连。
- **一次只让一个设备连**。手机 App（Car Scanner 等）连着时仪表连不上。这和 `phone-app-design.md` D1「仪表是唯一连接者」一致。
- **私有数据有开源库**。OBDb（CC BY-SA 4.0）按车型收录了私有请求，其中有部分车型的档位（含 P/R/N/D）、胎压、总里程、电车电量。这让 data-sources 里几项「拿不到」变成「部分车型能拿到，按车型做」。车门、车灯在抽查的车型里基本没有。

改变的原计划（细节在第 7 节）：

```
原计划                               现在
───────────────────────────────────  ─────────────────────────────────────────
UUID 18F0/2AF0/2AF1 待核对           两个开源项目在 2S 上实测过，仍要自己扫一次
初始化 ATZ ATE0 ATL0 ATS0 ATH0 ATSP0  加 ATAT1、ATI、ATDPN、存协议号、锁定发动机电脑
转速车速每轮 3–5 Hz                   每秒约 30 个请求，转速车速可到 10 Hz 以上；多 PID 合并一次问
电压问 0142                           问 ATRV（适配器自己量），0142 只作备选
断线只管重连                          熄火后主动断开，重连要退避，否则适配器不睡
P/R、胎压、车门车灯 = 拿不到           档位、胎压、总里程部分车型可走私有 PID；车门车灯仍基本拿不到
```

---

## 1. 连接

| 项 | 结论 | 出处 |
|---|---|---|
| 蓝牙类型 | 双模。经典蓝牙名 `Android-Vlink`，配对码 `1234`，给安卓和 Windows 用；BLE 名 `IOS-Vlink`，不需要系统配对，在 App 里选 | 厂商产品页（[存档](https://web.archive.org/web/20260116193515/https://vgatemall.com/products-detail/i-80/)，原页 [vgatemall.com](https://vgatemall.com/products-detail/i-80/) 本机打不开）；厂商论坛 [安卓连接指南](https://forum.vgatemall.com/showthread.php?tid=3810)、[iOS 连接指南](https://forum.vgatemall.com/showthread.php?tid=3828) |
| 蓝牙版本 | 厂商写 5.2；有零售评测写 5.3 | 厂商产品页存档；[speedXperts 评测](https://speedxperts.com/vgate-icar-pro-2s-bluetooth-obd2-scanner-review/) |
| 仪表能用哪一路 | 只能用 BLE（`IOS-Vlink`）。ESP32-S3 没有经典蓝牙 | [OpenCarMind README](https://github.com/AlveeeRahman/OpenCarMind)「the S3 has no classic radio」 |
| BLE 服务 | `0x18F0`（完整写法 `000018f0-0000-1000-8000-00805f9b34fb`） | [obd2_ble issue #23](https://github.com/dala318/obd2_ble/issues/23)（2026-11-18，设备就是 iCar Pro 2S） |
| 通知特征（适配器 → 仪表） | `0x2AF0`，属性 notify | 同上；[Gnzlt/ESP32-S3-Touch-OBD2 `obd_link.c`](https://github.com/Gnzlt/ESP32-S3-Touch-OBD2/blob/main/main/ble/obd_link.c) 注明「iCar Pro BLE / 2S (field-tested)」 |
| 写特征（仪表 → 适配器） | `0x2AF1`，属性 read/write。有没有「写不需回应」属性没查到，开源代码是连上后看属性再选写法 | 同上 |
| 另一个私有服务 | `bef8d6c9-9c21-4c9e-b632-bd58c1009f9f`，用途没查到。Vgate 的 vLinker 系列用这个编号做串口特征，2S 上不用管它 | obd2_ble issue #23；[OpenCarMind 适配器表](https://github.com/AlveeeRahman/OpenCarMind#adapter-compatibility) |
| BLE 要不要 PIN | 不要。厂商的 iOS 指南明确「不用在系统里配对」。开源实现不做绑定，只有适配器拒绝写入时才发起一次加密 | iOS 连接指南；`obd_link.c`（`sm_bonding = 0`，CCCD 写被拒才 `ble_gap_security_initiate`） |
| 经典蓝牙的 PIN 能不能改 | 不能，固定 1234 | 厂商论坛 [tid=9230](https://forum.vgatemall.com/showthread.php?tid=9230) 管理员回复 |
| 能不能同时连两个 | 一次只接受一个连接。手机 App 连着时，别的设备找不到它 | [Gnzlt README / troubleshooting](https://github.com/Gnzlt/ESP32-S3-Touch-OBD2/blob/main/docs/troubleshooting.md)「The adapter takes one connection at a time」 |
| 手机走经典蓝牙、仪表走 BLE，能不能同时 | **没查到** | — |

**对我们意味着什么**：手机和仪表会抢。按 D1，手机永远不直连适配器，由仪表转发，这条规矩要写进 App 的引导文案（「请勿在 Car Scanner 里连这个适配器」）。另外 BLE 不用配对，任何人走近都能连上它；仪表要按绑定的 MAC 地址连（`#SB,obd`），不要「看到 18F0 就连」，否则会连到邻车的适配器。

## 2. 指令集

| 项 | 结论 | 出处 |
|---|---|---|
| 兼容哪版 ELM327 | 答 `ATI` 为 `ELM327 v2.3`。这是它报的版本号，不等于里面是 ELM 原厂芯片 | [Gnzlt `elm327.c` 注释](https://github.com/Gnzlt/ESP32-S3-Touch-OBD2/blob/main/main/elm/elm327.c)（在车上见到「ATWS ELM327 v2.3」）；[iamcarhacker 评测](https://iamcarhacker.com/vgate-icar-pro-2s-review/)「newer ELM 2.3 chip」 |
| 厂商宣传 | 「兼容全部 OBD2 协议和命令」，最多 208 组通过、屏蔽、流控过滤器，内部串口 3 Mbps，固件可在线升级 | 厂商产品页存档 |
| 厂商扩展指令（类似 STN 的 ST、Vgate 的 VT） | **没查到 2S 的扩展指令表**。Vgate 的 vLinker 系列宣传有 39 条 VT 宏命令并兼容 ST 命令，但 2S 属于 iCar 系列，没找到它支持的证据 | 搜索只找到 vLinker 的销售描述，没有 2S 的文档 |
| `ATRV` 读电压 | 支持。开源仪表在 2S 上每 2 秒问一次 `ATRV`，回「14.7V」这种格式 | Gnzlt [how-it-works](https://github.com/Gnzlt/ESP32-S3-Touch-OBD2/blob/main/docs/how-it-works.md)、[测试回放](https://github.com/Gnzlt/ESP32-S3-Touch-OBD2/blob/main/test/fixtures/cb500x-live.txt) |
| `ATRV` 准不准 | 有一个用户报告老款 iCar Pro（经典蓝牙版）读数比旧适配器低 1 V。2S 没查到。ELM327 有 `ATCV` 校准命令 | 厂商论坛 [tid=8451](https://forum.vgatemall.com/showthread.php?tid=8451)；[ELM327 数据手册](https://www.elmelectronics.com/wp-content/uploads/2016/07/ELM327DS.pdf) |
| `ATSH` 改报头、`ATCRA` 只收某个地址 | 支持。开源仪表在 2S 上用 `ATSHDA10F1` + `ATCRA18DAF110` 锁定发动机电脑，并读到了 Mode 09 的真实回包 | Gnzlt `elm327.c`、[Mode 09 实录](https://github.com/Gnzlt/ESP32-S3-Touch-OBD2/blob/main/test/fixtures/cb500x-mode09-real.txt) |
| `ATMA`（被动监听 CAN 总线） | **没查到在 2S 上用过的直接证据**。旁证：厂商给 2S 写过「tes•LAX CAN Bus Explorer」（一个看 CAN 总线的 iOS App）的连接指南。ELM327 v2.3 标准里有这条命令 | 厂商论坛 [tid=3843](https://forum.vgatemall.com/showthread.php?tid=3843)；ELM327 数据手册 |
| 中速 CAN（MS-CAN，福特等车的第二条总线） | 不支持 | 厂商论坛 [tid=12837](https://forum.vgatemall.com/showthread.php?tid=12837) |
| 多 PID 合并 | ELM327 标准允许 CAN 车一次问最多 6 个 PID（例如 `010C0D` 同时问转速和车速），2S 上开源项目在用。车上电脑接不接受要看车 | ELM327 数据手册；Gnzlt how-it-works |
| 自适应超时 | 用默认的 `ATAT1`。`ATAT2`（更激进）在某些 Vgate 上会漏回包 | Gnzlt `elm327.c` 注释（转引 gps-laptimer 论坛） |

**每秒能问多少个 PID**：

| 来源 | 数字 | 怎么测的 |
|---|---|---|
| [Pelican 实测表](https://pelican.clutch.engineering/handbook/obd/tested-scanners) | 最多 34 个/秒 | 日产 Juke 上一秒内回答的最多参数数 |
| [Gnzlt how-it-works](https://github.com/Gnzlt/ESP32-S3-Touch-OBD2/blob/main/docs/how-it-works.md) | 一个回包约 30 ms，约 30 个请求/秒；转速车速穿插在其他 PID 之间时 16–20 Hz | 本田 CB500X 摩托，ESP32-S3 + NimBLE |
| [iamcarhacker 评测](https://iamcarhacker.com/vgate-icar-pro-2s-review/) | 响应约 21 ms | 没说测法 |

这是「每秒请求数」。一个请求里合并多个 PID 时，每秒拿到的 PID 数可以更多。实际快慢还取决于车：K 线老车每个请求要几百毫秒。

**一个要避开的坑**：ESPHome 的 `ble_elm327` 组件配老款 iCar Pro BLE，跑 30 秒左右就不再更新。作者查到原因在客户端代码：超时后不清缓冲区，迟到的回包被当成下一条命令的回答，从此全部错位；也没有重新初始化。见 [espcomponents issue #327](https://github.com/eigger/espcomponents/issues/327)。我们的状态机已经设计了「回包核对序号」，要再加「超时后清缓冲、连续失败就重新初始化」。

## 3. 省电

| 项 | 结论 | 出处 |
|---|---|---|
| 电流 | 工作 34 mA，睡眠最低 3 mA | 厂商产品页存档 |
| 什么时候睡 | 车熄火或断开后约 15 分钟（厂商论坛管理员两次说 15 分钟，一次说 20 分钟）；有用户说 30 分钟。2S 的说明书原文本机打不开，没核对 | 论坛 [tid=6767](https://forum.vgatemall.com/showthread.php?tid=6767)、[tid=9230](https://forum.vgatemall.com/showthread.php?tid=9230)、[tid=47](https://forum.vgatemall.com/showthread.php?tid=47) |
| 睡眠时间能不能改 | 厂商说可以联系客服改成 5 分钟，用户自己改不了 | 论坛 tid=9230 |
| 怎么醒 | 燃油车：开车后自动醒（BYD 项目的作者写的是「CAN 总线有动静就醒」）。厂商写 2S 支持「无线唤醒」，没说清楚是不是「蓝牙一连就醒」 | 厂商产品页存档；[byd-obd-bridge README](https://github.com/rpanachi/byd-obd-bridge) |
| 电车、混动能不能自动醒 | 有矛盾。厂商 2S 页面写「新增电车自动唤醒，支持混动和纯电」。厂商论坛 2022–2024 年对老款 iCar Pro 说「电车不能自动醒，要拔插」。搜索摘要里有说明书说「电车唤醒目前支持比亚迪和特斯拉」，原文没打开，没核对 | 产品页存档；论坛 [tid=4](https://forum.vgatemall.com/showthread.php?tid=4)、[tid=5](https://forum.vgatemall.com/showthread.php?tid=5) |
| 插着不拔会不会耗电瓶 | 正常睡着不会：3 mA 一个月约 2.2 Ah，60 Ah 电瓶的 4% 左右（按厂商数字算）。风险在「睡不着」：一直被连着时是 34 mA，一天约 0.8 Ah | 按上面电流算 |
| 仪表断开后怎么表现 | 没有专门资料。按厂商说法，断开后计时，到时间就睡 | 论坛 tid=47「20 minutes after disconnection」 |
| 唤醒后要不要重新初始化 | 要。适配器上电时会主动发一行版本号（没人问它也发），之前设的 `ATE0` 等设置都回到默认。开源项目在车上遇到过这行版本号被错当成下一条命令的回包 | Gnzlt `elm327.c` 注释 |

**对我们意味着什么**：

```
时间 ──────────────────────────────────────────────────────────────▶
        熄火            仪表断开                         适配器睡（3 mA）
车      ──┤
仪表    ──轮询────┤ 判定熄火 ─断开─┤ 不再连（或很久才试一次）
适配器  ─────────────────────────────── 计时 15–30 分钟 ──┤ 睡
                                                         ▲
                     仪表如果每分钟重连一次，计时一直被重置，永远不睡
```

仪表板子带锂电池（AXP2101 充电），熄火后可能还开着，所以必须按第 7.5 节限制重连。如果用户把仪表接在熄火就断电的点烟器上、并且关掉电池供电，这件事自然消失。

## 4. 车型覆盖

| 项 | 结论 | 出处 |
|---|---|---|
| 支持的协议 | 厂商写「全部法定 OBD-II 协议」。按 ELM327 标准，这是 SAE J1850 PWM、J1850 VPW、ISO 9141-2（K 线）、ISO 14230-4 KWP2000（K 线，慢速和快速初始化）、ISO 15765-4 CAN（11 位和 29 位，250k 和 500k）。说明书原文本机打不开，这份逐条清单来自搜索摘要 | 厂商产品页存档；ELM327 数据手册 |
| 实车跑过的协议 | 协议 7（CAN 29 位 500k），本田 CB500X 摩托 | [Gnzlt 测试回放](https://github.com/Gnzlt/ESP32-S3-Touch-OBD2/blob/main/test/fixtures/cb500x-live.txt) |
| 官方车型范围 | 所有 OBD2/EOBD 车。欧洲汽油车 2001 年起、柴油车 2003/2004 年起；美国 1996 年起、加拿大 1998 年起。只支持 12 V 汽油车和 6.5 吨以下 12 V 柴油车 | 厂商产品页存档 |
| 国内车 | 没查到厂商对国内车型的说法 | — |
| 不支持 | 24 V 货车；中速 CAN；厂商论坛说它「只是个适配器」，原厂级的全车系统诊断、编码要靠 App，不在它 | 产品页存档；论坛 tid=12837、[tid=8614](https://forum.vgatemall.com/showthread.php?tid=8614) |
| 带安全网关的车 | 以 FCA（Jeep、道奇、克莱斯勒，2018 年起）为例：后装工具能读故障码、VIN、实时数据，清故障码和其他写操作被挡。有人报告老款 iCar Pro BLE 在 Jeep 上要加旁路线才能用某个编码 App。2S 没查到专门报告 | [youcanic：FCA 安全网关](https://www.youcanic.com/fca-security-gateway/) |
| 纯电车能读到什么 | 标准 PID 很少，按车而定。电量（SOC）多数要靠车厂私有请求：例如 OBDb 里比亚迪 Atto 3 的电量在 `7E7` 地址的 `22 0005`；MG4 走标准 `015B`。ABRP 用户用 2S 在雪铁龙 ë-C3、长安深蓝 S07 上遇到电量读错，Car Scanner 却能读对，说明问题在车型资料，不在适配器 | [OBDb BYD-Atto-3](https://github.com/OBDb/BYD-Atto-3)、[OBDb MG-MG4](https://github.com/OBDb/MG-MG4)；[ABRP ë-C3 报告](https://abrp.featurebase.app/p/incorrect-soc-fixed-at-3percent-for-new-citroen-e-c3)、[ABRP 深蓝 S07 报告](https://abrp.featurebase.app/p/deepal-s07-13) |

**对我们意味着什么**：仪表只读不写，安全网关对我们基本没影响（读实时数据不被挡）。会受影响的是 App 的「清故障码」（`#SO` 透传 Mode 04），在网关车上会失败，App 要把失败讲清楚。

## 5. 标准 PID 以外的数据

| 来源 | 有什么 | 能不能用 | 出处 |
|---|---|---|---|
| Vgate 自家 | 没查到 Vgate 自己的车型数据库或 App。厂商论坛的回答都是「我们只是适配器，功能看 App」，推荐 Car Scanner | — | 论坛 tid=8614、[tid=12877](https://forum.vgatemall.com/showthread.php?tid=12877) |
| Car Scanner | 内置很多品牌的「连接配置」，能读丰田、日产、现代起亚、大众系、宝马等的扩展数据；完整功能要付费 | 闭源，数据不能拿来用 | [App Store 页](https://apps.apple.com/app/id1259933623) |
| **OBDb** | 社区维护的车型私有请求库，GitHub 上 942 个仓库，每个车型一份 JSON：发给哪个地址、发什么请求、回包怎么换算。覆盖比亚迪、长安、奇瑞、哈弗、极氪、名爵等国内品牌的部分车型 | 可以用，许可 CC BY-SA 4.0：要署名；把它的数据改编进我们的表，这张表也要按 CC BY-SA 发布。仓库里附言请商用前联系他们（support@clutch.engineering） | [OBDb 组织页](https://github.com/OBDb) |

抽查 7 个车型（2026-12-07 的 `signalsets/v3/default.json`）：

| 车型 | 档位 | P/R/N/D | 胎压 | 总里程 | 电量 | 车门 | 车灯 |
|---|---|---|---|---|---|---|---|
| 丰田卡罗拉 | 有（`7E0` `21 85`、`700` `22 1621`） | 有（`7E0` `21 25` 档位开关 P/R/N/D） | 有（`750` `21 30`） | 有 | — | 没有 | 只有刹车灯和几个报警灯 |
| 本田思域 | 有 | 没看到 | 没有 | 有 | 混动有 | 没有 | 没有 |
| 哈弗 H6 混动 | 有（`7E0` `22 0132`） | 没看到 | 有（`76C` `22 0210`） | 没有 | 有 | 没有 | 没有 |
| 大众高尔夫 | 没有 | 没有 | 只有漏气标志 | 有 | — | 没有 | 没有 |
| 比亚迪 Atto 3 | 没有 | 没有 | 没有 | 没有 | 有 | 没有 | 没有 |
| 名爵 MG4 | 没有 | 没有 | 没有 | 有 | 有 | 没有 | 没有 |
| 特斯拉 Model 3 | 没有 | 没有 | 没有 | 没有 | 没有 | 没有 | 没有 |

结论：

- **适配器这一侧没有障碍**。私有请求就是「`ATSH` 改报头 + `ATCRA` 设收件地址 + 发 `22xxxx`」，2S 都支持（第 2 节）。
- **限制在资料和工作量**。每个车型要单独核对一次，同一车型不同年份也可能不同。车门、车灯这类车身数据在抽查里基本没有。
- **安全网关车**：发给车身电脑的私有请求可能被挡（第 4 节），没实测。

## 6. 可参考的开源实现

| 项目 | 平台 | 和 2S 的关系 | 许可 | 值得看什么 |
|---|---|---|---|---|
| [Gnzlt/ESP32-S3-Touch-OBD2](https://github.com/Gnzlt/ESP32-S3-Touch-OBD2) | ESP32-S3 圆屏，ESP-IDF 5.5，NimBLE，QMI8658 | 实测过 iCar Pro BLE / 2S | MIT | **最接近我们**：BLE 连接与重连（`main/ble/obd_link.c`），ELM327 会话状态机（`main/elm/elm327.c`），轮询调度、档位推算、油耗估算，用录下的对话做电脑上的测试 |
| [AlveeeRahman/OpenCarMind](https://github.com/AlveeeRahman/OpenCarMind) | ESP32-S3，ESP-IDF | 适配器表里有 `18F0` 配置，但只实测过 LELink | MIT | 多家适配器的 UUID 表，配对安全规则 |
| [eigger/espcomponents](https://github.com/eigger/espcomponents)（`ble_elm327`） | ESPHome | 老款 iCar Pro BLE 上出过错位问题（issue #327） | MIT | 反面教材：超时处理 |
| [dala318/obd2_ble](https://github.com/dala318/obd2_ble) | Home Assistant（Python） | issue #23 用 2S 核对了 UUID | MIT | UUID 确认 |
| [rpanachi/byd-obd-bridge](https://github.com/rpanachi/byd-obd-bridge) | ESP32（Arduino） | 用 iCar Pro 读比亚迪海豚 Mini 的私有数据 | 没写许可证，只能看不能抄 | 电车私有请求和「车没上电时读数不可信」的判断 |
| [PowerBroker2/ELMduino](https://github.com/PowerBroker2/ELMduino) | Arduino | 没核对和 BLE、2S 的配合 | MIT | 通用 ELM327 回包解析 |

我们用 ESP-IDF + NimBLE，Gnzlt 的项目用的是同一套（芯片、蓝牙栈、陀螺仪 QMI8658 都一样，屏幕不同），MIT 许可可以直接借代码，保留它的版权声明即可。

---

## 7. 对固件设计的影响

### 7.1 连接流程

```
开汽车模式
   │
   ▼
扫描：只认绑定的 MAC（#SB,obd）；没绑定时列出带 18F0 服务或名字含 Vlink 的设备给 App 选
   │
   ▼
连接 ─▶ 交换 MTU ─▶ 发现服务 18F0 ─▶ 找 2AF0（notify）和 2AF1（write）
   │                                     │
   │                                     ▼
   │                          往 2AF0 的 CCCD 写 0x0001 打开通知
   │                          被拒且原因是「要加密」→ 发起一次加密，不保存绑定
   ▼
初始化（7.2）─▶ 轮询（7.3）
```

- 写入按 MTU − 3 字节分包（ELM 命令都很短，一般一包就够）。2AF1 如果有「写不需回应」属性就用它，快一些。
- 只占一个中心连接。NimBLE 在汽车模式下同时还有手机（外设角色），总数在 4 条以内。

### 7.2 初始化指令序列

每条发出去后，等回包里的 `>` 提示符再发下一条。

| 顺序 | 指令 | 作用 | 超时 |
|---|---|---|---|
| 1 | `ATWS` | 热重启适配器，清掉上次的设置。比 `ATZ` 快。会回版本号 | 4 s |
| 2 | `ATE0` | 关回显：不把我们发的命令再发回来 | 4 s |
| 3 | `ATL0` | 回包不加换行，好解析 | 4 s |
| 4 | `ATS0` | 回包不加空格，省流量 | 4 s |
| 5 | `ATH0` | 回包不带车上电脑的地址（锁定之后才这样，见第 10 步） | 4 s |
| 6 | `ATAT1` | 自适应超时用默认档。不用 `ATAT2` | 4 s |
| 7 | `ATI` | 读版本号，记进日志（预期 `ELM327 v2.3`） | 4 s |
| 8 | `ATRV` | 读电压，顺便确认适配器活着 | 4 s |
| 9 | `ATSPA<n>` 或 `ATSP0` | 选协议。上次存过协议号 n 就先试它，失败自动搜索；第一次用 `ATSP0` 全自动搜索 | — |
| 10 | `0100` | 问「支持哪些 PID」。第一次会触发协议搜索，K 线车要很久 | 存过协议 12 s，全搜 25 s |
| 11 | `ATDPN` | 读选中的协议号，存进 NVS，下次第 9 步直接用 | 4 s |
| 12 | `ATSH7E0` + `ATCRA7E8`（11 位 CAN），或 `ATSHDA10F1` + `ATCRA18DAF110`（29 位 CAN） | 只问发动机电脑、只收它的回包，避免多个电脑同时回答。K 线车跳过 | 4 s |
| 13 | `0120` `0140` `0160` `0180` `01A0` | 其余几张支持表。以后只问支持的 PID | 1.2 s |
| 14 | `0900` → `0902` | 读 VIN（车架号），一次就够。用于按车型选私有 PID 表 | 1 s |

第 12 步之前可以先 `ATH1` 问一次 `0100`，看有几个电脑回答、各自支持什么。档位 PID `01A4` 如果是变速箱电脑（`7E9`）答的，问它时要临时切报头。这一点要在真车上看。

### 7.3 轮询计划

规则沿用 ARCHITECTURE：一次只有一条在路上，回包核对序号。新增两条：能合并就合并（一个请求问多个 PID，并在末尾加回包个数，让适配器收到就返回，不等超时）；每次挑「最过期」的任务先发。

| 任务 | 请求 | 周期 | 说明 |
|---|---|---|---|
| 转速 + 车速 | `010C0D` | 100 ms（约 10 Hz） | 表针要顺。车不接受合并就分两条 |
| 油门 | `0149`（没有就 `0111`） | 200 ms | |
| 档位（车支持时） | `01A4` | 500 ms | 不支持就靠转速÷车速 |
| 油耗用 | `015E`（没有就 `0110` MAF） | 1 s | 续航计算 |
| 水温 | `0105` | 2 s | |
| 电压 | `ATRV` | 2 s | 不支持时 `0142` |
| 油量 | `012F` | 5 s | 显示前平滑 30 秒 |
| 车外温度 | `0146` | 30 s | |
| 总里程 | `01A6` | 60 s | 多数车不支持 |
| 车型私有项 | 按 OBDb 表，`ATSH` 切地址后发 `22xxxx` | 1–10 s | 切回发动机地址再继续常规轮询 |

预算：每秒约 30 个请求。上表在支持合并的 CAN 车上约每秒 20 个，还有余量给 App 的 `#SO` 透传插队。

### 7.4 断线重连

| 情况 | 判定 | 做法 |
|---|---|---|
| 单条超时 | 1.2 s 没收到 `>` | 清接收缓冲；重发一次；再超时跳下一个任务。超时后的第一个回包要核对能对上，对不上就重新初始化 |
| 适配器报错 | 回 `STOPPED`、`?`、`BUFFER FULL`、`CAN ERROR` | 记日志；`?` 说明命令被打断，重发；连续出错重新初始化 |
| 不支持 | `NO DATA` | 这个 PID 本次会话不再问 |
| 熄火 | 连续 6 次失败，并且 3 s 没有任何新值 | 进入「车已熄火」：停止轮询，断开（见 7.5） |
| 适配器突然发版本号 | 没问也收到 `ELM327 v2.3` | 说明它刚上电或重启，丢弃这行，从 7.2 第 1 步重来 |
| 蓝牙断开 | NimBLE 断开事件 | 前 5 分钟每几秒重试；之后间隔翻倍到最多 1 分钟 |

前三行的超时数字和熄火判定取自 Gnzlt 项目的实测值，要在我们的车上再调。

### 7.5 省电

1. 判定熄火后（7.4），读一次 `ATRV`。电压低于 13.0 V（发电机不转）就断开蓝牙，让适配器开始睡眠计时。
2. 断开后，仪表如果还开着（靠自带电池）：重连间隔不小于 10 分钟；连上后先 `ATRV`，仍低于 13.0 V 且 `010C` 没回答，就立刻断开。
3. 仪表开机或手机发来「开汽车模式」时，正常重连。
4. 这一节的阈值（13.0 V、10 分钟）是推测值，依据是「车在发电时电压在 13.5 V 以上」这个常识，要真车验证。最关键的未知是：仪表连一次，会不会把睡着的适配器唤醒并重置它的睡眠计时（V8）。

### 7.6 要在真车上验证的清单

| 编号 | 验证什么 | 怎么验 | 影响 |
|---|---|---|---|
| V1 | GATT 表：18F0/2AF0/2AF1 的属性，2AF1 有没有「写不需回应」，要不要加密，MTU | 手机 nRF Connect 扫 `IOS-Vlink` | 7.1 |
| V2 | `ATI`、`AT@1`、`STI` 的回答（`STI` 回 `?` 说明不认 ST 指令） | 串口终端逐条发 | 有没有扩展指令 |
| V3 | `ATRV` 和万用表在 OBD 口量的差 | 熄火、怠速各量一次 | 电压显示要不要校准 |
| V4 | 每秒请求数：单 PID 和 `010C0D` 合并各测 60 秒 | 仪表日志 | 7.3 的周期 |
| V5 | 测试车的支持表（`0100`–`01A0`），尤其 `01A4` `01A6` `015E` `0149` `012F` | 初始化日志 | 档位、续航方案 |
| V6 | `ATSH` + `22xxxx`：按 OBDb 对测试车发一条私有请求 | 看回包能不能按 OBDb 换算出合理值 | 私有 PID 路线可不可行 |
| V7 | `ATMA` 能不能输出总线报文 | 发 `ATMA`，看几秒后发任意字符能否停下 | 被动监听路线 |
| V8 | 熄火后多久睡（LED 灭）；仪表连一次会不会唤醒它、重置计时 | 秒表 + 看灯；最好串电流表 | 7.5 的重连间隔 |
| V9 | 唤醒后第一行是不是版本号；之前的设置是否丢失 | 日志 | 7.4 |
| V10 | 手机用经典蓝牙连着 `Android-Vlink` 时，仪表能不能连 BLE | 两边同时连 | 用户引导文案 |
| V11 | 有条件时：一台电车（看能不能自动唤醒、能读什么）、一台带安全网关的车 | — | R1、第 4 节 |

## 8. 没查到的

- 手机经典蓝牙和仪表 BLE 能不能同时连（V10）。
- 2S 有没有 VT/ST 扩展指令（V2）。
- `ATMA` 在 2S 上的实测（V7）。
- 2S 说明书原文（manuals.plus 和 FCC 文件站都要人机验证，没打开）。所以协议清单、睡眠时长、电车唤醒车型（「比亚迪和特斯拉」）只看到搜索摘要，没核对原文。
- 蓝牙连接会不会唤醒睡着的适配器（V8）。
- 厂商对国内车型的兼容说法。
- Vgate 自家的私有 PID 库（看起来没有）。
