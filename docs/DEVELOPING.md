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

算法的电脑端测试命令见 [README](../README.md)。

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

更多文档：[架构](ARCHITECTURE.md) · [App 设计](phone-app-design.md) · [操作逻辑](operation-logic.md) · [MotoNav 协议](motonav-protocol.md)
