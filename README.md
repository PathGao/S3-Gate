<p align="center">
  <img src="docs/images/logo.svg" width="128" alt="S3-Gate">
</p>

<h1 align="center">S3-Gate</h1>

<p align="center">
  跑在微雪 1.75 英寸圆屏上的车载仪表固件，摩托、自行车、汽车三种模式，配套安卓 App。
</p>

<p align="center">
  <a href="LICENSE.md"><img src="https://img.shields.io/badge/license-PolyForm%20Noncommercial%201.0.0-blue" alt="许可"></a>
  <img src="https://img.shields.io/badge/ESP--IDF-5.5-e7352c" alt="ESP-IDF 5.5">
  <img src="https://img.shields.io/badge/LVGL-9.5-343839" alt="LVGL 9.5">
  <img src="https://img.shields.io/badge/%E5%B9%B3%E5%8F%B0-ESP32--S3-orange" alt="ESP32-S3">
  <img src="https://img.shields.io/badge/App-Android%208.0%2B-3ddc84" alt="Android 8.0+">
</p>

<p align="center">
  <img src="docs/images/dials.png" width="720" alt="表盘展示：每种模式三个">
</p>

固件用 ESP-IDF 5.5 和 LVGL 9.5，跑在微雪 ESP32-S3-Touch-AMOLED-1.75C（466×466 圆形 AMOLED）上。安卓 App 用 Kotlin 和 Compose，地图和导航用高德。

## 功能

三种模式同一时刻只开一种，在仪表菜单或 App 里切换。App 里列出的表盘有摩托 17 个、自行车 9 个、汽车 71 个（含侧页，清单见 [dials.json](android/app/src/main/assets/dials/dials.json)）。标为 Beta 的表盘上有项目还没有数据来源，默认不显示，可以在 App 里打开。

### 摩托

- 兼容 MotoNav 安卓 App 的蓝牙协议，原版 MotoNav App 可以直接用来导航。
- 导航：转向箭头、距离、车道、红绿灯、限速和电子眼、路况、行程统计。
- 地图：画手机推来的高德底图和路线，小地图表盘有 11 种配色。
- 天气、音乐两个侧页，来电弹出层。
- 板载 QMI8658 算倾角和 G 值。

### 自行车

- 码表：连蓝牙速度/踏频（0x1816）、心率（0x180D）、功率计（0x1818）传感器。没有速度传感器时用手机 GPS 车速。
- 里程、时长、均速、最高速、心率和功率区间。手机连着时还有坡度和累计爬升（手机算）。
- 爬坡：手机识别坡段，仪表画已爬部分的剖面。
- 骑行模型：W'bal、目标功率、推荐档位和踏频（需要在 App 里填骑手和车的参数）。

### 汽车

- 仪表自己连 BLE OBD2 适配器 Vgate iCar Pro 2S（ELM327），不经过手机。
- 转速、车速、水温、电压、油门、油量，车支持时还读进气温度、负荷等。
- 估算平均油耗和续航（车有进气流量 MAF 时按实测算，要先填油箱容量）。
- G 值、罗盘、时钟类表盘。手机在导航时，路口导航表盘显示导航。

### 通用

- 画面自动摆正：按重力方向整屏旋转，字保持正立。
- 自动熄屏、日夜自动亮度、电量提示、快捷面板。
- 时间、模式、表盘、配色、设置存在仪表上，不带手机也能用。

### 安卓 App

- 连接、对时、切模式、选表盘和配色、改仪表设置、绑定自行车传感器。
- 高德导航和地图出图，和风天气，来电、音乐、通知转发。
- 行程记录，导出 GPX、CSV，自行车和摩托还能导出 FIT。
- 协议日志：导出后可以在电脑上回放（见 [docs/DEVELOPING.md](docs/DEVELOPING.md#6-联调工具)）。
- debug 包带「假仪表」，没有圆屏也能走一遍流程。

## 硬件

| 东西 | 必需 | 说明 |
|---|---|---|
| 微雪 ESP32-S3-Touch-AMOLED-1.75C | 是 | ESP32-S3、8MB PSRAM、32MB Flash，CO5300 466×466 AMOLED，CST9217 触摸，QMI8658 六轴，AXP2101 电源，带锂电充电。不是 1.75（非 C），两块板引脚不同 |
| 安卓手机 | 导航、天气等要 | Android 8.0 及以上。也可以用原版 MotoNav App |
| 蓝牙速度/踏频、心率、功率传感器 | 自行车模式可选 | 标准 BLE 服务 |
| Vgate iCar Pro 2S | 汽车模式要 | 适配器一次只接受一个连接，手机上的 OBD App 连着时仪表连不上 |

板子的引脚和部件细节见 [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md#硬件)。

## 快速开始

装 ESP-IDF 5.5、JDK 17、申请高德和和风的 Key，详细步骤见 [docs/DEVELOPING.md](docs/DEVELOPING.md)。

固件：

```bash
tools/idf.sh build
tools/idf.sh -p /dev/cu.usbmodem101 flash monitor   # 端口按你的机器改
```

安卓 App（先把 Key 写进 `android/local.properties`）：

```bash
cd android
./gradlew installPublicDebug
```

首次烧录会覆盖出厂固件，烧录前请自行备份出厂镜像（例如 `esptool.py read_flash 0 ALL factory.bin`）。

2026-12-08 起换了分区表（OTA 双分区 + 崩溃转储），之前刷过的板子要用上面的 `flash` 整刷一次（bootloader、分区表、应用一起写），之后照常。

电脑上跑算法测试、用协议日志回放表盘，见 [docs/DEVELOPING.md](docs/DEVELOPING.md#5-电脑上跑测试)。

作者自己调试用的现场回传（devlink，默认关）见 [docs/devlink.md](docs/devlink.md)。

## 项目结构

```
S3-Gate/
├── main/                 固件源码：蓝牙、显示、传感器、OBD、协议解析
│   ├── dials/            表盘（car_*、moto_*、bike_*）和它们共用的绘制代码
│   └── fonts/            生成好的 LVGL 字体
├── components/devlink/   作者个人调试用的现场回传，默认关
├── android/              安卓 App
│   ├── core/             纯 Kotlin：协议编解码、导航桥接、爬坡、记录导出
│   └── app/              Compose 界面、蓝牙、高德、手机服务
├── test/                 电脑上跑的 C 测试；vectors/ 是固件和 App 共用的协议测试向量
├── tools/                构建脚本、表盘预览、字体和表盘清单生成
│   └── devlink/          devlink 的 Mac 端
├── docs/                 设计和实现文档
├── partitions.csv        分区表
└── sdkconfig.defaults    固件默认配置
```

## 文档

| 文档 | 内容 |
|---|---|
| [DEVELOPING.md](docs/DEVELOPING.md) | 装环境、编译烧录、编 App、跑测试 |
| [ARCHITECTURE.md](docs/ARCHITECTURE.md) | 硬件、模式、蓝牙、显示、OBD 状态机 |
| [operation-logic.md](docs/operation-logic.md) | 仪表上的操作逻辑和实现记录 |
| [phone-app-design.md](docs/phone-app-design.md) | 手机 App 设计和协议扩展 |
| [motonav-protocol.md](docs/motonav-protocol.md) | MotoNav 蓝牙协议（只描述接口） |
| [obd-adapter.md](docs/obd-adapter.md) | OBD 适配器调研和连接流程 |
| [free-climb.md](docs/free-climb.md) | 自行车爬坡识别 |
| [data-sources.md](docs/data-sources.md) | 表盘上各项数据从哪来 |
| [esp32-s3-dev-notes.md](docs/esp32-s3-dev-notes.md) | ESP32-S3 开发建议 |
| [devlink.md](docs/devlink.md) | 作者个人的现场调试回传 |
| [ROADMAP.md](docs/ROADMAP.md) | 路线图 |
| 装车实测清单 | [OBD](docs/obd-road-test.md) · [地图](docs/map-road-test.md) · [IMU](docs/imu-road-test.md) |
| [android/DESIGN.md](android/DESIGN.md) | App 界面设计规范 |

## 参与贡献

欢迎提 issue 和 PR，流程和提交前要跑的测试见 [CONTRIBUTING.md](CONTRIBUTING.md)。安全问题请按 [SECURITY.md](SECURITY.md) 私下报告。

## 声明

本项目仅限学习和研究用途，不是合格的车载导航产品。导航和车况数据可能延迟、出错或中途停止更新。骑车开车时以实际路况、交通标志和法规为准，不要把本仪表当作唯一的导航依据。使用造成的任何后果由使用者自行承担。

本项目与 MotoNav 及其作者无关，只兼容它公开的蓝牙协议。

## 许可

本仓库自己的代码和文档用 [PolyForm Noncommercial 1.0.0](LICENSE.md)：个人、学习、研究等非商业用途可以自由使用、修改和分发。商业用途不在此许可范围内，需要另行取得作者授权。

第三方部分保留各自的许可：

- LVGL（MIT）、ESP-IDF 和 NimBLE（Apache-2.0）：构建时由组件管理器拉取，不在本仓库里。
- 字体：源字体和许可文件在 `tools/fonts/`，生成文件和源字体的对照见 [main/fonts/FONTS.md](main/fonts/FONTS.md)。
- 从 OpenRide 移植的安卓代码和图标保留文件头里的 Apache-2.0 声明。
- 汽车图标取自 Google Material Icons（Apache-2.0）。
- 摩托模式兼容 MotoNav 安卓 App 的蓝牙协议。[docs/motonav-protocol.md](docs/motonav-protocol.md) 只描述接口，不含其实现代码。
