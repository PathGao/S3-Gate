# S3-Gate

微雪 ESP32-S3-Touch-AMOLED-1.75C 圆屏的车载仪表固件，三种模式：

- 摩托：兼容 MotoNav 安卓 App 的蓝牙协议，显示导航。
- 自行车：码表，连蓝牙速度/踏频/心率传感器，或用手机 GPS 速度。
- 汽车：连 Vgate iCar Pro 2S 等 BLE OBD2 适配器，显示转速、车速、水温。

## 声明

本项目仅限学习和研究用途，不是合格的车载导航产品。导航和车况数据可能延迟、出错或中途停止更新。骑车开车时以实际路况、交通标志和法规为准，不要把本仪表当作唯一的导航依据。使用造成的任何后果由使用者自行承担。

本项目与 MotoNav 及其作者无关，只兼容它公开的蓝牙协议。

## 构建与烧录

从零装环境、申请高德和和风的 Key、编安卓 App，见 [docs/DEVELOPING.md](docs/DEVELOPING.md)。

```bash
tools/idf.sh build
tools/idf.sh -p /dev/cu.usbmodem101 flash monitor
```

2026-12-08 起换了分区表（OTA 双分区 + 崩溃转储），之前刷过的板子要用上面的 `flash` 整刷一次（bootloader、分区表、应用一起写），之后照常。

作者自己调试用的现场回传（devlink，默认关）见 [docs/devlink.md](docs/devlink.md)。

电脑上跑算法测试：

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

联调工具：

```bash
tools/preview.sh --replay 协议日志.log grid out.png   # App 导出的协议日志喂给解析器，渲染这个表盘
tools/export_dials.sh                                 # 表盘清单和预览图，打进 App（android/app/src/main/assets/dials）
python3 tools/gen_dial_codes.py                       # 改了 tools/dial_codes.json 或 registry.c 后重新生成 main/dials/dial_codes.c/.h（对不上会报错），再重生成中文字体
LV_FONT_CONV="npx --offline -y lv_font_conv" bash tools/regen_cn.sh   # 加了新汉字后只重生成中文字体（main/fonts/font_cn*），同时更新 build-preview 的缓存
```

首次烧录会覆盖出厂固件，烧录前请自行备份出厂镜像（例如 `esptool.py read_flash 0 ALL factory.bin`）。

文档：[架构](docs/ARCHITECTURE.md) · [路线图](docs/ROADMAP.md) · [ESP32-S3 开发建议](docs/esp32-s3-dev-notes.md)

## 许可

本仓库自己的代码和文档用 [PolyForm Noncommercial 1.0.0](LICENSE.md)：个人、学习、研究等非商业用途可以自由使用、修改和分发。商业用途不在此许可范围内，需要另行取得作者授权。

第三方部分保留各自的许可：

- LVGL（MIT）、ESP-IDF 和 NimBLE（Apache-2.0）：构建时由组件管理器拉取，不在本仓库里。
- 字体：源字体和许可文件在 `tools/fonts/`，生成文件和源字体的对照见 [main/fonts/FONTS.md](main/fonts/FONTS.md)。
- 从 OpenRide 移植的安卓代码和图标保留文件头里的 Apache-2.0 声明。
- 汽车图标取自 Google Material Icons（Apache-2.0）。
- 摩托模式兼容 MotoNav 安卓 App 的蓝牙协议。[docs/motonav-protocol.md](docs/motonav-protocol.md) 只描述接口，不含其实现代码。
