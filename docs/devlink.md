# devlink：现场调试回传

核对日期：2026-12-08。状态：在 main 里，作者个人调试用，默认关（`CONFIG_DEVLINK=n`）。

开关：

- 固件：公开版 `tools/idf.sh build`（`build/`）不带 devlink；个人版 `tools/idf-devlink.sh build`（`build-devlink/`，多读 `sdkconfig.devlink`）。两种构建用同一张分区表，来回刷不用整片擦。个人版构建还要仓库外的 OTA 签名密钥（第 2 节）。
- App：`publicDebug`/`publicRelease` 不带 devlink，`personalDebug`/`personalRelease` 带（Gradle productFlavors，devlink 源码只在 `android/app/src/personal/`）。
- Mac 端：`tools/devlink/`，配置和密钥在 `~/.s3gate-devlink/`，不进仓库。

圆屏在车上实测时，把日志、指标、崩溃转储、按键标记和语音送到 Mac 上的 agent；agent 改完代码，把新固件推回圆屏。全程不插 USB，不经过任何 Claude App。

原则：用户只管骑车。发现问题、记录、修复、烧录都自动完成，不要求用户按键或确认。骑行中自动重启、丢掉当前行程数据是可以接受的（用户 2026-12-08 决定）。

## 链路

```
 圆屏 S3-Gate                       安卓 App（已有）             VPS（公网）             Mac
┌──────────────────┐   BLE 通知    ┌──────────────┐  MQTT/TLS  ┌──────────┐  MQTT/TLS ┌──────────────────────┐
│ components/devlink│ ───0x01帧───▶ │ 原样转发字节   │ ─────────▶ │ mosquitto │ ────────▶ │ bridge → SQLite       │
│  日志环形缓冲       │              │              │            │          │           │ MCP server（Claude Code）│
│  指标 / 事件 / 语音 │ ◀──#DL,json── │ 下行命令       │ ◀───────── │          │ ◀──────── │ push_ota / 发命令       │
│  崩溃转储          │   BLE 写      └──────────────┘            │ HTTP 固件目录│ ◀─scp──── │                        │
│  OTA（安静时刻切换）│ ───WiFi 连手机热点，HTTP 下载固件──────────▶ │          │           │                        │
└──────────────────┘                                          └──────────┘           └──────────────────────┘
```

- 小数据（日志、指标、事件、语音、崩溃转储）走现有 BLE 连接，由 App 转发。不开 WiFi，不和地图帧抢射频。
- OTA 固件走 WiFi：只在收到 OTA 命令时打开 WiFi，连手机热点，从 VPS 下载，校验后关掉 WiFi。WiFi 和 BLE 共用射频，同时开时各分一半时间（乐鑫 coexist 文档），所以骑行中不开。
- MCP server 在 Mac 上，VPS 只做中转。设备和 Mac 都在 NAT 后面，只能都主动连 VPS。

## 1. BLE 上行帧（圆屏 → App）

走现有 NUS TX 通知。文字通知（`G,…`、`U,1`、`K,…`）首字节都是可打印字符；devlink 帧首字节固定 `0x01`，App 按首字节区分。

```
0x01 | type u8 | seq u16 LE | payload（≤ MTU-3-4 字节）
```

`seq` 按 type 各自从 0 递增、回绕；接收端靠它发现丢帧。

| type | 名字 | payload |
|---|---|---|
| 1 | LOG | UTF-8 文本。第一行 `#L <first_seq> <lost>`，后面每行 `<ms>\t<日志行>`。ms 是开机毫秒，`lost` 是缓冲覆盖掉没发出去的条数 |
| 2 | METRIC | JSON，每 5 秒一条：`{"t":ms,"up":s,"heap":B,"heap_min":B,"psram":B,"cpu":%,"spd":kmh,"mode":"moto","phone":1,"rssi":-60,"lv_max":ms,"push_max":ms,"fw":"<elf sha 前 9 位>"}`。拿不到的键不写。`lv_max`：这 5 秒里画屏任务一圈（等 `disp_lock` + `lv_timer_handler`）最长几毫秒；`push_max`：送屏一帧最长几毫秒。两个都是看卡顿用的，正常几十毫秒以内，几百就是用户能感到的卡（2026-12-08） |
| 3 | EVENT | JSON，见下面的事件表 |
| 4 | AUDIO | `mark_id u32 LE | off u32 LE | 数据`。8 kHz、单声道、G.711 μ-law，每字节一个样本 |
| 5 | AUDIO_END | JSON `{"id":N,"bytes":B,"rate":8000,"fmt":"ulaw"}` |
| 6 | CORE | `off u32 LE | 数据`。数据是 coredump 分区从头开始的 `bytes` 字节原样（`esp_core_dump_image_get` 给的地址和长度）：24 字节头（`data_len`、`version`、`tasks_num`、`tcb_sz`、`mem_segs_num`、`chip_rev`，各 u32 LE；`data_len` 等于总长 `bytes`，`version` 是 0x0102 = ELF + CRC32）+ ELF + 对齐填充 + 末尾 4 字节 CRC32。不是裸 ELF：ELF 从偏移 24 开始，`esp-coredump` 要用 `--core-format raw` 读 |
| 7 | CORE_END | JSON `{"bytes":B,"fw":"<elf sha 前 9 位>"}`。`fw` 是上传时正在跑的固件，不一定是崩溃时那个（OTA 刚换过时不一样）；崩溃时的 sha 在转储 ELF 的 `ESP_CORE_DUMP_INFO` 注释里，Mac 端以它为准。固件开机时不解析转储，只原样读 |
| 8 | SNAP | `id u32 LE | off u32 LE | 数据`。截屏：最近交给送屏的那块帧缓冲（没转角度），每 2×2 取平均缩成 233×233，再行程编码：每段 3 字节 `n u8（1–255）| 像素 RGB565 u16 LE`（`components/devlink/dl_snap.h`）。不经过 LVGL，画屏任务卡死也截得到 |
| 9 | SNAP_END | JSON `{"id":N,"bytes":B,"w":233,"h":233,"fmt":"rle565"}` |

EVENT：

| ev | 字段 | 什么时候 |
|---|---|---|
| `boot` | `reset`、`fw`（elf sha 前 9 位）、`ota_state`、`part`；回滚后多 `rollback`（原因）；OTA 后第一次开机多 `sid` | 每次开机。`sid` 是切过去的那次 OTA 会话号（NVS 里记的），新固件待验证的第一次开机、以及被回滚后旧固件的那次开机才带 |
| `ota` | `st`、`sid`，另按 `st` 带：`recv` 带 `pct`；`retry` 带 `reason`、`try`；`abort` 带 `reason`；`selftest_err` 带 `step`（`mark` 或 `rollback`）、`err`（esp_err 名字） | `st` 取 `recv`、`ready`、`applied`、`retry`、`abort`、`selftest_err`。每条都带当前 OTA 会话的 `sid`，接收端按它对会话，不按「设备最新一轮」猜 |
| `valid` | OTA 后第一次开机时带 `sid`；`phone_ms`、`ack_ms`、`wifi_ms`：手机连回来、收到 `e2e_ack`、连上热点时的开机毫秒（-1 = 不要求或没等过；没有 `sid` 时不带 `wifi_ms`） | 新固件自检通过、确认写成功以后 |
| `e2e` | `sid`（这次 OTA 的会话号，没有就是 0）；`pre`：1 = 切换前问 Mac 在不在 | 新固件待验证、手机连着、还没收到 `e2e_ack` 时，每 10 秒一条；新固件下好待切换、手机连着时也每 10 秒一条，带 `pre`（第 4 节） |
| `ack` / `reject` | `op`；`reject` 带 `reason`；`op` 是 `ota` 的 `reject` 带 `sid` | 每条命令回一个 |
| `auto_mark` | `id`、`t`、`why`（`panic`、`int_wdt`、`task_wdt`、`wdt`、`log_errors`、`heap_low`、`phone_drop_moving`、`nav_stale_moving`） | 自动标记。`nav_stale_moving`：导航中、手机连着，表盘上显示「数据中断」（`main/ride_state.h` 的 `ride_nav_stale`：手机 6 秒没有任何消息，或收到过 `#SA` 导航心跳之后 6 秒没有新的；到达、巡航时只看前一条），而且最近 10 秒内车在动；一段中断只报一次 |
| `mark` | `id`、`t` | 人打的标记 |
| `voice` | `id`、`bytes`、`ms` | 录音结束 |
| `coredump` | `bytes` | 开机发现崩溃转储 |
| `snap` | `id`、`bytes`、`why`（自动标记的原因，或 `cmd`） | 截了一张屏，随后用 SNAP 帧上传。自动标记（开机那几种除外）都截一张，`id` 就是标记编号；`snap` 命令另取一个编号（和标记共用计数器）。一次只留一张，上一张没传完就不截 |

`applied` 发出后设备马上重启：重启前先把事件环同步发给手机（最多等约 1 秒），连着手机时它会在重启前送出。

限流：devlink 总发送不超过约 4 KB/s（LOG、METRIC、EVENT 优先；AUDIO、SNAP、CORE 在 App 发着地图块时让路）。发不出（没连手机）时日志留在环形缓冲里，连上以后补发；缓冲覆盖了就在 `#L` 行里报 `lost`。

接收端要处理的几种情况：

- 标记打开优先窗口时，LOG 帧会不按 seq 顺序到，按 `#L` 的 first_seq 排序。first_seq 和各 type 的 seq 每次开机都从 0 开始，接收端靠 seq 回到 0 判断重启。
- 手机重连后，AUDIO、SNAP 和 CORE 从偏移 0 重发，按 off 去重。
- 单条 EVENT 或 METRIC 比一帧还长时直接跳过。

## 2. BLE 下行命令（App → 圆屏）

走现有 NUS RX 写入，文字命令 `#DL,<json>`。json 必须是对象。单条不超过 MTU，超了 App 拒发；ota 命令带上签名约 300 字节，所以 MTU 至少要 310 左右。圆屏没连着时 App 直接丢掉命令，不排队。

| op | 字段 | 圆屏行为 |
|---|---|---|
| `mark` | 无 | 同按一下 BOOT 键：打标记 |
| `logs` | `level`（0–5），可选 `tag` | `esp_log_level_set` |
| `reboot` | 无 | 等到安静时刻（见 4 节）再执行 |
| `wifi` | `ssid`、`pass` | 存 NVS（命名空间 `devlink`），OTA 时用 |
| `ota` | `url`（只收 `http://`）、`size`、`sha256`（64 位十六进制）、`sid`（数字或全数字字符串）、`sig`（64 位十六进制，见下） | 先核签名，不对 reject `sig`。再开 WiFi → HTTP 下载到空闲 OTA 分区 → 核对 sha256 → 关 WiFi → 等安静时刻自动切换。失败退避重试，最多 3 次 |
| `ota_cancel` | 无 | 放弃 |
| `cd_ack` | 无 | Mac 确认收到崩溃转储，圆屏擦掉 coredump 分区 |
| `snap` | 无 | 截一张屏上传（不打标记）。上一张还没传完回 reject `busy` |
| `e2e_ack` | `sid`（数字或全数字字符串） | 新固件自检的端到端确认，也是切换前「Mac 在线」的确认（第 4 节）。只由 bridge 收到 `e2e` 事件时自动回，MCP 的 `send` 不发。既不在自检也不在待切换回 reject `idle`，`sid` 对不上回 reject `sid` |

圆屏对每条命令回一个 EVENT `{"ev":"ack","op":…}` 或 `{"ev":"reject",…}`。

ota 命令的签名。NUS 写入不要求配对加密，附近任何手机都能写，所以 ota 命令必须带 Mac 签的 `sig`：

- `sig` = HMAC-SHA256(key, `"<sid>|<size>|<sha256>|<url>"`) 的小写十六进制。`sid`、`size` 写成十进制数字（不补零，`sid` 在命令里写成字符串也按数字拼），`sha256` 写成小写十六进制，`url` 原样。例：`7|123456|0011…eeff|http://h/fw.bin`。
- key 是 32 字节原始二进制，放仓库外：环境变量 `DEVLINK_OTA_KEY_FILE`，默认 `~/.s3gate-devlink/ota.key`。生成：`head -c 32 /dev/urandom > ~/.s3gate-devlink/ota.key && chmod 600 ~/.s3gate-devlink/ota.key`。固件构建时读这个文件生成 `build/esp-idf/devlink/ota_key/dl_ota_key.h`（不进 git），文件不存在时构建报错；关掉 `CONFIG_DEVLINK` 时不需要。Mac 端用同一个文件签名。换 key 要重新烧固件。
- 缺 `sig` 或格式不对、签名对不上都 reject `sig`。固件比较签名用常数时间。

## 3. MQTT（App ↔ VPS ↔ Mac）

`<id>` 是圆屏蓝牙名后缀（`S3-Gate-XXXX` 的 `XXXX`）。

| 主题 | 方向 | 内容 |
|---|---|---|
| `s3g/<id>/up` | App → Mac | BLE 帧原样（含 `0x01` 首字节），QoS 1 |
| `s3g/<id>/down` | Mac → App | 下行命令的 JSON（不带 `#DL,`），QoS 1。App 加上前缀写给圆屏 |
| `s3g/<id>/app` | App → Mac | 保留消息 `{"online":1,"ble":1,"t":unix}`；遗嘱消息 `{"online":0}` |

App 的 MQTT client id 是 `s3g-app-<id>`。没网时把上行帧落盘排队（最多 1 万帧），有网后按顺序补发。每帧记着它来自哪台仪表（收到时连着的那台），补发到那台的 `s3g/<id>/up`，不管补发时绑的是哪台；旧版本落盘、没记仪表的帧启动时丢掉，计入丢帧数。Mac 端 bridge 用持久会话（clean_session=false）订阅，Mac 离线期间的消息留在 broker 上。

## 4. OTA

- 分区：`ota_0`、`ota_1` 各 12 MB，`otadata`，`coredump` 256 KB，`storage` 7 MB（现在没人用）。第一次要 USB 刷，之后都走 OTA。
- 开 `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`，崩溃转储开 `CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH` 和 `CONFIG_ESP_COREDUMP_DATA_FORMAT_ELF`。这几项只在 `sdkconfig.defaults` 里，ESP-IDF 会保留已有 `sdkconfig` 的旧值，所以 `CONFIG_DEVLINK=y` 而实际生效的 `sdkconfig` 没开时编译直接报错（`components/devlink/dl_cfgcheck.h`）。修法：删掉 `sdkconfig` 重新生成，或 `tools/idf.sh menuconfig` 打开。
- 新固件启动后处于待验证状态，下面几条都过才 `esp_ota_mark_app_valid_cancel_rollback()` 并发 EVENT `valid`。判定逻辑在 `components/devlink/dl_valid.c`（主机测试 `test/test_dl_valid.c`）。
  1. 界面起来后稳定跑满 30 秒。
  2. 重启前手机连着的话，开机 90 秒内手机重新连上，否则回滚 `no_phone_90s`。
  3. 端到端确认：开机 120 秒内收到 Mac 回的 `e2e_ack`，`sid` 和这次 OTA 的会话号一样（没有会话号就是 0），否则回滚 `no_e2e_ack`。手机连着时圆屏每 10 秒发一条 EVENT `{"ev":"e2e","sid":N}`，bridge 收到就回 `{"op":"e2e_ack","sid":N}`。收到它说明「圆屏 → BLE → App → MQTT → Mac → MQTT → App → BLE → 圆屏」整条回路是通的：上行帧、bridge、下行命令的分流和解析都没被新固件改坏。
  4. 这次开机是 WiFi OTA 之后（NVS 里有 `sid`）：收到 `e2e_ack` 以后试连热点，拿到 IP 才算过。下载固件时热点是开着的，现在连不上说明新固件把 WiFi 弄坏了，以后的 OTA 也会下载不了。最多试 2 次（每次最多等 20 秒），都不行回滚 `no_wifi`。连上马上断开、deinit，和 OTA 下载完的做法一样：WiFi 平时不开，省电，也不和 BLE 分射频。先等确认再开 WiFi，免得在手机重连、等确认时抢射频。USB 刷的固件不是待验证，不走自检；没有 `sid` 的待验证开机不要求 WiFi。
  5. 开机 180 秒还没通过就回滚：WiFi 那条没过是 `no_wifi`，否则 `selftest_timeout`（比如界面一直不稳）。不会一直待验证。时间预算：手机最晚 90 秒连回来，确认最晚 120 秒到，两次 WiFi 最多约 45 秒，合计约 165 秒，留 15 秒余量。
  崩溃重启时 bootloader 自动回到旧固件。下次开机的 `boot` 事件 `rollback` 字段写明原因：`no_phone_90s`、`no_e2e_ack`、`no_wifi`、`selftest_timeout`、`mark_failed`、`boot_failed`（没跑到自检就重启了）。通过时 `valid` 事件带各项满足的时刻（`phone_ms`、`ack_ms`、`wifi_ms`），用来调这些窗口。
- `e2e_ack` 不签名。它只能让一个已经验过签（`ota` 命令的 `sig`）、正在自检的固件转正，或让一个验过签、待切换的固件早点切换，附近有人伪造它的最坏结果是「本该回滚的没回滚」或「Mac 不在时切了、之后回滚」，不能让圆屏装上别的固件。
- 端到端确认要求 bridge 在跑。Mac 睡着或 bridge 没跑时，新固件等不到确认会在开机 120 秒时回滚（原因 `no_e2e_ack`），醒来后 bridge 从 broker 补收，认出回滚。
- 所以切换前先确认 Mac 在线（2026-12-08 定）：新固件下好、校验过以后，手机连着时圆屏每 10 秒发一条 EVENT `{"ev":"e2e","sid":N,"pre":1}`，bridge 照常回 `e2e_ack`（不打 `DEVLINK E2E` 行）。最近 30 秒内收到过才切换。Mac 一直不在就一直等，不过期，醒来回了确认再切。这样推送后 Mac 睡着，好固件不会因为等不到确认被回滚、触发 autopilot 熔断。切完 Mac 马上睡着的那几十秒仍会回滚。
- 写确认失败时不报 `valid`，发 `{"ev":"ota","st":"selftest_err","step":"mark",…}`，下一秒重试，连续 3 次失败就回滚。回滚接口失败返回时发 `step":"rollback"` 的 `selftest_err`，下一秒重试，连续 3 次失败就直接重启（待验证的固件不确认就重启，bootloader 会退回旧固件）。
- 救命代码只能由人审核后手动推送：OTA 下载和切换、签名验证、自检判定、帧编解码、命令解析（`components/devlink/` 的 `dl_ota*`、`dl_sig*`、`dl_valid*`、`dl_frame*`、`dl_cmd*`、`dl_evfmt*`、`devlink.c`、`Kconfig`），以及 `main/ble.c` 里 devlink 的分流。autopilot 改了这些推不出去（第 6 节）。
- 自动切换，不要人确认。下载校验完以后等「安静时刻」：导航中离路口 ≥ 500 米、没有弹出层（来电、配对）、3 秒内没碰屏；还要 Mac 在线（上一条）。都满足就设启动分区并重启。
- devlink 发起的重启（OTA、reboot 命令）跳过主页 3 秒倒数，直接进上次的表盘。
- 固件文件放 VPS 的 HTTP 目录，文件名是 sha256。HTTP 不加密，完整性靠 sha256：sha256 经 MQTT（TLS）和 BLE 送到圆屏，下载完逐字节核对，不对就丢弃。sha256 和地址是不是 Mac 发的，靠 ota 命令的 `sig`（第 2 节）。
- 失败（热点连不上、HTTP 错、长度或 sha256 不对、卡住 30 秒）分别隔 20、40、60 秒重试，每次发 `st:"retry"`，第 4 次失败发 abort。NVS 里没存热点时直接 reject `no wifi`。
- 回滚后旧固件的 boot 事件带 `rollback` 字段（例如 `no_e2e_ack`）和那次 OTA 的 `sid`。
- WiFi 连手机热点。热点要一直开着：用户在手机上一次性关掉「无设备连接时自动关闭热点」，之后不再操作。

## 5. BOOT 键（GPIO0）

可选，不按也不影响自动闭环。S3-Gate 现有手势全在触屏和电源键上，BOOT 键没被占用。

- 短按：打标记（截取前 60 秒日志并立刻上传）。
- 按住 ≥ 0.6 秒：录音，松开结束，最长 30 秒。录音期间屏幕顶上显示「● 录音 N 秒」。麦克风和音乐频谱共用，录音时频谱让路。语音转写的文字作为用户的口头需求交给 autopilot。

设备自己也会打标记（`auto_mark`）：开机原因是 panic 或看门狗、10 秒内错误日志超过阈值、内部堆最低值低于阈值、骑行中手机断开、骑行中导航「数据中断」。除了开机那几种，自动标记都顺手截一张屏（SNAP）。

画屏任务（`lvgl_task`）登记在任务看门狗上，5 秒没喂就整机重启（`CONFIG_ESP_TASK_WDT_PANIC`，同时盯两个核的空闲任务）。画屏卡死时屏幕会定在最后一帧，连「数据中断」也画不出；重启后 `boot` 事件 `reset` 是 `task_wdt`，自动标记加崩溃转储告诉我们卡在哪。

## 6. Mac 端

`tools/devlink/`：

- `bridge`：订阅 `s3g/+/up` 和 `s3g/+/app`，写 `~/.s3gate-devlink/devlink.sqlite`；语音转 WAV，有 `whisper-cli` 就转文字挂到标记上；崩溃转储（coredump 分区原始数据，`esp_coredump --core-format raw`）用对应固件的 ELF 解析成调用栈。OTA 事件按 `sid` 对会话，没有 `sid` 才取设备最新的会话。同一 type 先判重复再判重启：seq=0 且内容和上一帧相同是重投，不算新开机。语音声明超过 300000 字节、转储声明超过 256 KB 整段丢弃并记 `_oversize` 事件。标记、崩溃、OTA 状态变化各打一行到标准输出，给 Claude Code 的 Monitor 唤醒用。
- `mcp`：stdio MCP server，读同一个 SQLite。工具：`status`、`logs`、`metrics`、`events`、`marks`、`coredumps`、`send`（下行命令，不发 `ota`）、`push_ota`（上传固件、登记 ELF、发带 `sig` 的 `ota` 命令，固件只能经它推）。
- `gate`：主机测试（README「电脑上跑算法测试」代码块里全部 `cc -I ` 命令）+ 固件构建，再核对构建出来的 `sdkconfig.h` 里回滚和 flash 崩溃转储是开着的。
- `autopilot`：收到崩溃、auto_mark、语音转写、回滚事件就开一轮：在专用 worktree 里用 `claude -p` 诊断、修改、跑测试、构建、commit、`push_ota`。护栏写在代码里：测试或构建不过不推送；每小时最多 4 次 OTA；从上次成功推送到候选 commit 的完整差异不许碰受保护路径（gate 会执行或读取的：测试、构建入口和配置、README、`tools/devlink/`；第 4 节的救命代码和 `main/ble.c` 里 devlink 的分流）；没推出去的 commit 存补丁后退回上次成功推送；同一崩溃修完又出现 2 次或新固件被回滚 2 次就熔断，等人处理。每轮记进 `~/.s3gate-devlink/journal.md`。
- 配置：`~/.s3gate-devlink/config.toml`（broker 地址、账号、CA、VPS 的 ssh 主机名和固件目录、HTTP 地址）；OTA 签名密钥 `~/.s3gate-devlink/ota.key`（32 字节，固件构建读同一个文件）。
