# 自己编译和改代码

给 fork 本项目的开发者：从零装环境，到把固件刷进圆屏、把 App 装上手机。

## 1. 要装的东西

| 东西 | 版本 | 用途 |
|---|---|---|
| ESP-IDF | 5.5.2 | 编固件 |
| JDK | 17 | 编安卓 App（AGP 8.7） |
| Android SDK | compileSdk 35 | 编安卓 App，Android Studio 自带 |
| 硬件 | 微雪 ESP32-S3-Touch-AMOLED-1.75C | 圆屏 |

`tools/idf.sh` 找 IDF 的顺序：

1. 环境变量 `IDF_PATH`（已经 `source export.sh` 过的就用它）。
2. 否则用 `RD_IDF_HOME`，默认是 `../DivelinkOS/.cache`。这条是作者自己的目录布局，你多半用不上，设好 `IDF_PATH` 就行。

## 2. 固件

```bash
tools/idf.sh build
tools/idf.sh -p /dev/cu.usbmodem101 flash monitor   # 端口按你的机器改
```

首次烧录会覆盖出厂固件，先备份：`esptool.py read_flash 0 ALL factory.bin`。

`tools/idf-devlink.sh` 是作者个人版（带 devlink 现场回传，见 [devlink.md](devlink.md)），你不需要。它要求 `~/.s3gate-devlink/ota.key`，没有这个文件会编译失败。

算法的电脑端测试命令见第 5 节。

## 3. 安卓 App

### 3.1 申请三个 Key

App 不填 Key 也能编、能装、能连圆屏。缺哪个 Key，对应的功能就不能用，界面上会写「需要 … Key」。

| Key | 去哪申请 | 管什么 | 没填会怎样 |
|---|---|---|---|
| 高德安卓 SDK Key | 高德开放平台 → 控制台 → 应用 → 添加 Key，服务平台选「Android 平台」 | 搜地点、算路、导航、底图 | 导航和搜索全不能用 |
| 高德 Web 服务 Key | 同一个应用里再加一个 Key，服务平台选「Web 服务」 | SDK 出底图失败时的静态图兜底 | 只是少了兜底 |
| 和风天气 Key | 和风天气控制台 → 项目 → 凭据 | 天气、降水、预警、空气 | 没有天气 |

高德安卓 Key 绑定「包名 + 签名 SHA1」，两项都要填对，否则 SDK 报 Key 校验失败：

- 包名：`io.github.pathgao.s3gate`。你改了 `applicationId` 就填你的。
- SHA1：编 debug 包用的是本机的 debug 签名，每台电脑都不一样。查法：

  ```bash
  keytool -list -v -keystore ~/.android/debug.keystore -storepass android | grep SHA1
  ```

  换电脑或自己配了 release 签名，要把新的 SHA1 也加到这个 Key 上。

和风天气的新账号会分配一个专属 API Host（形如 `abcd1234.qweatherapi.com`），在控制台的「设置」里能看到。老账号可以不填，默认用 `devapi.qweather.com`。

### 3.2 填进 local.properties

写在 `android/local.properties`。这个文件不进 git，构建时检查会拦住写进其他文件的 Key。

```properties
sdk.dir=/Users/你/Library/Android/sdk
amap.key=高德安卓 SDK Key
amap.webKey=高德 Web 服务 Key
qweather.key=和风 Key
qweather.host=abcd1234.qweatherapi.com
```

### 3.3 编译和安装

在 `android/` 目录下：

```bash
./gradlew installPublicDebug        # 编并装到 adb 连着的手机
./gradlew assemblePublicDebug       # 只出 apk：app/build/outputs/apk/public/debug/
./gradlew test                      # 单元测试
```

JDK 不是 17 时先设 `JAVA_HOME`，例如 Homebrew 装的：

```bash
export JAVA_HOME=/opt/homebrew/opt/openjdk@17/libexec/openjdk.jdk/Contents/Home
```

两个版本（flavor）：

- `public`：给所有人用的版本，用这个。
- `personal`：作者个人版，多一个「开发调试」页，连作者的 devlink 中转服务器。

debug 包里有「假仪表」，没有圆屏也能把 App 的流程走一遍。

## 4. 一些不显然的事

- 摩托模式按汽车算路，只多了「不走高速」。高德的摩托车算路（车型 11）是收费接口，要单独开商务工单，没开通会返回错误 16。MotoNav 也是按汽车算。
- 地图只接了高德一家，没有 Google 或 OSM 版本。
- 2026-12-08 起换了分区表（OTA 双分区 + 崩溃转储），之前刷过的板子要整刷一次。

## 5. 电脑上跑测试

在仓库根目录跑。

```bash
cc -I main test/test_level.c main/level.c -lm -o /tmp/test_level && /tmp/test_level
cc -I main test/test_rot.c main/rot.c -lm -o /tmp/test_rot && /tmp/test_rot
cc -I main test/test_s3ext.c main/s3ext.c main/climb_view.c main/motonav.c main/phone_apply.c -lm -o /tmp/test_s3ext && /tmp/test_s3ext
cc -I main test/test_ride_model.c main/ride_model.c main/power_est.c main/model.c main/coach.c main/s3ext.c main/climb_view.c main/hr.c -lm -o /tmp/test_ride_model && /tmp/test_ride_model
cc -I main test/test_model.c main/model.c main/coach.c -lm -o /tmp/test_model && /tmp/test_model
cc -I main test/test_coach.c main/coach.c -lm -o /tmp/test_coach && /tmp/test_coach
cc -I main test/test_csc.c main/csc.c -lm -o /tmp/test_csc && /tmp/test_csc
cc -I main test/test_speed.c main/speed.c -o /tmp/test_speed && /tmp/test_speed
cc -I main test/test_motonav.c main/motonav.c -lm -o /tmp/test_motonav && /tmp/test_motonav
cc -I main test/test_mapfc.c main/mapfc.c -lz -lm -o /tmp/test_mapfc && /tmp/test_mapfc
cc -I main test/test_hr.c main/hr.c main/pwr.c -lm -o /tmp/test_hr && /tmp/test_hr
cc -I main -I main/dials test/test_dial_codes.c main/dials/dial_codes.c -o /tmp/test_dial_codes && /tmp/test_dial_codes
cc -I main test/test_lean.c main/lean.c -lm -o /tmp/test_lean && /tmp/test_lean
cc -I main test/test_onboard.c main/onboard.c -lm -o /tmp/test_onboard && /tmp/test_onboard
cc -I main test/test_gforce.c main/gforce.c -lm -o /tmp/test_gforce && /tmp/test_gforce
cc -I components/devlink test/test_dl_ring.c components/devlink/dl_ring.c -o /tmp/test_dl_ring && /tmp/test_dl_ring
cc -I components/devlink test/test_dl_ota_sm.c components/devlink/dl_ota_sm.c -o /tmp/test_dl_ota_sm && /tmp/test_dl_ota_sm
cc -I components/devlink test/test_dl_frame.c components/devlink/dl_frame.c components/devlink/dl_logq.c components/devlink/dl_ring.c -o /tmp/test_dl_frame && /tmp/test_dl_frame
cc -I components/devlink test/test_dl_ulaw.c components/devlink/dl_ulaw.c -o /tmp/test_dl_ulaw && /tmp/test_dl_ulaw
cc -I components/devlink test/test_dl_auto.c components/devlink/dl_auto.c -o /tmp/test_dl_auto && /tmp/test_dl_auto
J=../DivelinkOS/.cache/esp-idf/components/json/cJSON   # IDF 自带的 cJSON
cc -I components/devlink -I $J test/test_dl_cmd.c components/devlink/dl_cmd.c $J/cJSON.c -lm -o /tmp/test_dl_cmd && /tmp/test_dl_cmd
M=../DivelinkOS/.cache/esp-idf/components/mbedtls/mbedtls   # IDF 自带的 mbedtls（ota 签名用 HMAC-SHA256）
cc -I components/devlink -I test -I $J -I $M/include -DMBEDTLS_CONFIG_FILE='"dl_mbedtls_host.h"' test/test_dl_sig.c components/devlink/dl_sig.c components/devlink/dl_cmd.c $J/cJSON.c $M/library/md.c $M/library/sha256.c $M/library/platform_util.c -lm -o /tmp/test_dl_sig && /tmp/test_dl_sig
cc -I components/devlink test/test_dl_valid.c components/devlink/dl_valid.c -o /tmp/test_dl_valid && /tmp/test_dl_valid
cc -I components/devlink test/test_dl_evfmt.c components/devlink/dl_evfmt.c -o /tmp/test_dl_evfmt && /tmp/test_dl_evfmt
cc -I components/devlink test/test_dl_snap.c components/devlink/dl_snap.c -o /tmp/test_dl_snap && /tmp/test_dl_snap
sh test/test_dl_cfgcheck.sh
```

`test_s3ext` 还读 `test/vectors/s3ext.txt`（S3 扩展协议的共享测试向量，App 的 `:core` 测试读同一个文件）。

## 6. 联调工具

```bash
tools/preview.sh --replay 协议日志.log grid out.png   # App 导出的协议日志喂给解析器，渲染这个表盘
tools/export_dials.sh                                 # 表盘清单和预览图，打进 App（android/app/src/main/assets/dials）
python3 tools/gen_dial_codes.py                       # 改了 tools/dial_codes.json 或 registry.c 后重新生成 main/dials/dial_codes.c/.h（对不上会报错），再重生成中文字体
LV_FONT_CONV="npx --offline -y lv_font_conv" bash tools/regen_cn.sh   # 加了新汉字后只重生成中文字体（main/fonts/font_cn*），同时更新 build-preview 的缓存
```

更多文档：[架构](ARCHITECTURE.md) · [App 设计](phone-app-design.md) · [操作逻辑](operation-logic.md) · [MotoNav 协议](motonav-protocol.md) · [README](../README.md)
