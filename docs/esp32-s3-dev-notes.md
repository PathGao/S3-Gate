# ESP32-S3 开发建议

写给想在 ESP32-S3 上做圆屏、LVGL、BLE 项目的人。内容来自 S3-Gate 这个车载仪表固件的开发过程。

核对日期：2026-12-08。

## 0. 先看这里

### 0.1 我们的平台

| 项 | 值 |
|---|---|
| 板子 | 微雪 ESP32-S3-Touch-AMOLED-1.75C（芯片 v0.2，8 MB 八线 PSRAM，32 MB 四线 flash） |
| 屏 | CO5300 AMOLED，466×466 圆形，QSPI，TE 接 GPIO 13 |
| 软件 | ESP-IDF 5.5.2、LVGL 9.5、NimBLE |
| 手机 | 安卓 App 经 BLE 推导航数据和整帧地图（兼容 MotoNav App 的协议，见 [motonav-protocol.md](motonav-protocol.md)） |

### 0.2 数字怎么读

每个数字后面标来源：

- **板上日志**：我们自己的固件打的串口日志。日志行名写在括号里，比如 `disp: push … avg`。
- **构建产物**：`xtensa-esp32s3-elf-size` 读 ELF，或构建脚本的输出。
- **主机**：电脑上编译同一份 C 代码跑出来的。
- **模拟器**：安卓模拟器上跑 App 量的。
- **出处**：别人的数字，附链接和条件，不代表我们的板子。
- **未实测**：只是推断或做法，没量过。

数字以仓库当前代码和配置为准。

## 1. 显示与刷新

### 1.1 结论

| 建议 | 依据 |
|---|---|
| QSPI 先试 80 MHz，出花点再退回 40 MHz | 整屏 466×466×2 = 434 KB。40 MHz 一帧 25 ms，80 MHz 一帧 11.7 ms（板上日志 `disp: push … avg`，转 0°）。板级包默认 40 MHz。80 MHz 在我们这块板上能用，装车振动、温度下还没验证 |
| 别指望超过 80 MHz | S3 的 GP-SPI 时钟源是 APB 80 MHz，最小分频 1（IDF `components/soc/esp32s3/include/soc/clk_tree_defs.h`）。只有 80、40、26… 这些值真正生效。80 MHz 时理论 10.9 ms，我们实测 11.7 ms，已用到约 93% |
| 送屏要等 TE | CO5300 每 16.79–16.96 ms 扫一遍屏（板上日志 `push … te N us`），消隐期 TE 拉高。不等 TE 时 40 MHz 写一帧 25 ms，比扫描慢，屏上会出现一条新旧分界线跟着跑 |
| 写得比扫描慢时，从扫描线后面写 | 写一屏的时间 T 小于一遍扫描：消隐一开始就写。T 在 1 到 2 遍扫描之间：等扫描走过要写的第一行再写，这一遍全是旧图，下一遍全是新图。T 超过约 2 × 16.8 ms 一定撕裂。实现在 `main/disp.c wait_te()` |
| 用两块整帧缓冲 + LVGL DIRECT 模式，画和送并行 | `flush_cb` 交出一帧就返回，LVGL 下次要写这块缓冲时才在 `flush_wait_cb` 里等。以前 LVGL 每帧干等推送约 25 ms，帧率被「画 + 推」串在一起压住 |
| 只送改过的行 | 静止表盘只有数字在变时，送屏平均 1–5 ms（板上日志 `push … avg`，转 0°）。地图表盘在 0° 时平均 10–11 ms（同一日志，自行车地图表盘导航中） |
| 送屏用内部 RAM 的小 DMA 缓冲轮转 | 两块各 16 行（约 15 KB），算一段发一段，片选一直拉低，各段之间不重发命令。整帧缓冲留在 PSRAM，DMA 只碰内部 RAM |
| 旋转放在送屏时做，界面代码不管角度 | 0° 两个像素一起换字节序；90/270° 按画面的行连续读；180° 倒着搬；其他角度定点双线性，四个邻点同色直接取。触摸坐标用同一套公式反算（`main/rot.c rot_point`，主机测试 `test/test_rot.c`） |
| 任意角度是送屏的瓶颈 | 改进前整屏推送：0° 11.7 ms，90° 约 17 ms，30° 约 63 ms（板上日志）。63 ms 超过两遍扫描，仍会撕裂。现在任意角度也只送脏区，核 1 空闲时帮算旋转（`rot2` 任务），**改后未实测** |
| 把 LVGL 刷新周期设得接近扫描周期 | 我们是 `LV_DEF_REFR_PERIOD=15`，扫描约 16.8 ms，两者有拍频。改成按 TE 驱动刷新**未实测** |

### 1.2 不适用的路

- **PPA / 2D-DMA 硬件旋转**：只有 ESP32-P4 有，S3 没有（[LVGL PPA 文档](https://docs.lvgl.io/9.5/integration/chip_vendors/espressif/hardware_accelerator_ppa.html)）。
- **esp_lvgl_port 的防撕裂模式**：只对 RGB 和 MIPI-DSI 屏开放，QSPI 只有 `NONE` 和 `TE_SYNC`。它的 `sw_rotate` 只转 90° 的倍数，不能和 direct mode 一起用（[esp_lvgl_port README](https://github.com/espressif/esp-bsp/blob/master/components/esp_lvgl_port/README.md)）。
- **PIE SIMD 做任意角旋转**：S3 的 PIE 没有 gather、没有非对齐访问，旋转每个像素的源地址都不同，向量化不了（[bitbank 的分析](https://bitbanksoftware.blogspot.com/2024/01/surprise-esp32-s3-has-few-simd.html)）。
- **esp_lvgl_port 的 S3 汇编混合函数**：官方测 S3 上 RGB565 填充 0.196 对 1.146 周期/像素（[test_apps/simd](https://github.com/espressif/esp-bsp/tree/master/components/esp_lvgl_port/test_apps/simd)，128×128 缓冲）。但它的 CMakeLists 只对 LVGL 9.1.x 编这些文件。我们是 9.5，帧缓冲在 PSRAM，**未实测**收益。

## 2. 内存 / PSRAM

### 2.1 结论

| 建议 | 依据 |
|---|---|
| 不要默认开 `SPIRAM_XIP_FROM_PSRAM` | 它同时开 `FETCH_INSTRUCTIONS` 和 `RODATA`，开机把代码和只读数据都拷进 PSRAM。我们只读数据约 5 MB（字体、缩略图、整屏底图），开着时 PSRAM 堆只剩 2240K；只留 `FETCH_INSTRUCTIONS` 后是 6970K（板上日志 `esp_psram: Adding pool of …K`） |
| 关掉 RODATA 之前，先想清楚写 flash 的代价 | 两项都开时写 flash 不关 cache（IDF `spi_flash_os_func_app.c`）。只开一项等于普通模式：写 NVS 时两个核上非 IRAM 代码停到写完。栈在 PSRAM 的任务不能调 flash 接口（IDF 会断言） |
| 先查只读数据里是什么 | 用 `xtensa-esp32s3-elf-nm` 按符号汇总。我们的 `.flash.rodata` 5,254,620 B，其中字体位图 2,903,164 B、预览图 129 张 1,565,544 B（构建产物）。资源才是大头，代码 `.flash.text` 只有 1,161,072 B |
| 每个模块各一份的大静态变量放 PSRAM | 开 `CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY`，变量加 `EXT_RAM_BSS_ATTR`。我们 24 个表盘各有一份 1768 B 的状态副本，同一时间只用一份。搬走以后 `.dram0.bss` 从 139,560 B 降到 72,696 B（构建产物，当前构建） |
| 不画图的任务，栈放 PSRAM | `xTaskCreatePinnedToCoreWithCaps(..., MALLOC_CAP_SPIRAM)`。前提是这个任务不调 flash 接口。我们的 `obd`、`thumb`、`mapjob` 都这样放 |
| 内存日志要打「最小」和「最大连续块」 | 我们每 10 秒打一行（`mem: PSRAM 剩 … 最小 … 最大块 …；内部 剩 …`）。分配失败常常是最大块不够，不是总量不够 |
| 用 LVGL 的 clib malloc 时，留意 16 KB 阈值 | `SPIRAM_MALLOC_ALWAYSINTERNAL=16384`（IDF 默认）：16 KB 以内的 `malloc` 先占内部 RAM。LVGL 对象、样式都是小块，所以都落在内部 RAM |

### 2.2 我们板上的内部 RAM

| 场景 | 内部 RAM 剩 | 最小 | 最大块 | 来源 |
|---|---|---|---|---|
| 开机，自行车普通表盘 | 82,747 B | 47,311 B | 40,960 B | 板上日志 `mem:` |
| 自行车地图表盘，导航中 | 50,155 B | 38,471 B | 31,744 B | 板上日志 `mem:` |

内部 RAM 是 S3 上最紧的东西。IRAM 里 `.iram0.text` 102,659 B（构建产物），LVGL 绘图函数放不进去（见第 7 节）。

### 2.3 不建议

- **PSRAM 120 MHz**：IDF 5.5.2 标为实验功能，开机后温度变化约 20 °C 可能随机崩溃（[flash_psram_config](https://docs.espressif.com/projects/esp-idf/en/v5.5.2/esp32s3/api-guides/flash_psram_config.html)）。装车温差远超这个数。四线 flash + 八线 PSRAM 时，flash 也得一起上 120 MHz。
- **为省内部 RAM 把 DCache 从 64 KB 缩到 32 KB**：每帧都在 PSRAM 帧缓冲上画和旋转，**未实测**会慢多少，我们没做。
- **资源分区 + mmap，同时又开着 XIP**：XIP 两项都开时 IDF 不关 cache，也不检查 mmap。写 flash 时读 mmap 区可能读到坏数据（[spi_flash_concurrency](https://docs.espressif.com/projects/esp-idf/en/release-v5.5/esp32s3/api-reference/peripherals/spi_flash/spi_flash_concurrency.html)）。xiaozhi 用资源分区但 S3 默认不开 XIP（[78/xiaozhi-esp32](https://github.com/78/xiaozhi-esp32) 的 `sdkconfig.defaults.esp32s3`、`main/assets.cc`）。

## 3. 图像传输与解码

### 3.1 结论

| 建议 | 依据 |
|---|---|
| 手机渲染好再发，仪表只做取样 | 仪表不画矢量地图。手机出成品图，仪表按车头方向旋转取样 |
| 能用语义类别就别发 RGB | 我们的地图帧是每像素 4 位类别（路、水、绿地……），颜色仪表自己配。同一帧 8 位调色板中位 17.2 KB，4 位类别中位 13.4 KB（模拟器）。不压缩是 137 KB |
| 用 deflate，不用 JPEG/PNG | 同样 40 帧暗色地图：调色板 + deflate 平均 19.9 KB，JPEG 质量 75 是 24.1 KB、质量 90 是 40.6 KB，PNG 46.0 KB（模拟器）。JPEG 还会让路边发糊，解出来每像素 2 字节 |
| 用 ROM 里的 tinfl 解 deflate | 不加代码。530×223 的 4 位帧（2,138 B）解码 2.6 ms；1000×1000 四色底图（约 20 KB）解码 60–68 ms（板上日志 `map: 全彩帧 …`、`map: 底图 …`） |
| 帧按 16×16 分块存 | 旋转取样读 PSRAM 时局部性好。主机上量过按行排压缩后小一点（13.1 对 13.4 KB），但仪表要多倒腾一遍，所以不用 |
| 解码别放在 BLE 主机任务里 | NimBLE 主机任务在核 0、优先级 21。解码 60 ms 期间手机还在写，ACL 缓冲可能耗尽丢包（[esp-idf #10849](https://github.com/espressif/esp-idf/issues/10849)、[NimBLE-Arduino #614](https://github.com/h2zero/NimBLE-Arduino/issues/614)）。我们改成主机任务只收片，收齐后交给 `mapjob` 任务（核 0、优先级 4、栈在 PSRAM）解，解完再回确认 |
| 预览图在后台核预解码 | 129 张 200×200 JPEG 编进固件，LVGL 自带 tjpgd 解一张 26–41 ms（板上日志 `thumb: decode … in N us`）。翻页动画开始时就在核 0 的后台任务里解下一张，吸附结束时已经解好 |

### 3.2 有出处、未实测

- **esp_new_jpeg**：S3 上有 SIMD，直出 RGB565。Espressif 测 320×240、4:2:0 约 66 fps（[组件页](https://components.espressif.com/components/espressif/esp_new_jpeg)）。闭源，常驻约 10 KB DRAM。我们没换。
- **资源转成 RGB565 原始数据放 flash 分区**：Espressif 的 [esp_mmap_assets](https://github.com/espressif/esp-iot-solution/tree/master/components/display/tools/esp_mmap_assets) 支持构建期打包和运行期拷贝或 mmap。注意 2.3 节的 XIP 坑。

## 4. BLE 吞吐与连接参数

### 4.1 安卓手机实际给的连接参数

一次连接的过程（板上日志 `ble: phone 连接参数：…`）：

```
时刻（开机后）  间隔      PHY   MTU  数据长度（仪表收 / 发）
2644 ms        30 ms     1M    23   27 / 27     刚连上
3201 ms        7.5 ms    2M    517  27 / 251    安卓自己升 MTU、PHY
4603 ms        15 ms     2M    517  251 / 251   仪表连上 2 秒后请求 15 ms
supervision 一直是 5000 ms（手机定的）
```

### 4.2 结论

| 建议 | 依据 |
|---|---|
| 先把连接参数打出来，再谈优化 | 连上、参数变化、PHY 变化、数据长度变化各打一行（`main/ble.c ble_log_link`）。上面那张表就是这样拿到的。没有这行日志，下面每条都只能猜 |
| MTU 两头都设 517 | 仪表 `ble_att_set_preferred_mtu(517)`，App `requestMtu(517)`。注意 sdkconfig 里 `ATT_PREFERRED_MTU` 默认 256，运行时设的才算数 |
| 2M PHY 让手机发起 | App 调 `setPreferredPhy`，sdkconfig 开 `LE_2M_PHY`。实测 0.6 秒内升到 2M |
| 外设别全靠手机定间隔 | 安卓 HIGH 会给 7.5 ms，对仪表只是多耗电。我们连上 2 秒后请求 15 ms（latency 0、supervision 4 s），已经在 11.25–15 ms 的不再请求 |
| 多条连接的间隔取整数倍 | OBD 和传感器（仪表当中心）用 45 ms：既是 15 ms 的 3 倍，也是 11.25 ms 的 4 倍。依据是 Espressif 的[多连接指南](https://docs.espressif.com/projects/esp-idf/en/v5.5.2/esp32s3/api-guides/ble/ble-multiconnection-guide.html)，收益**未实测** |
| `BT_CTRL_BLE_MAX_ACT` = 连接数 + 广播 + 扫描 | 我们 4 + 1 + 1 = 6。同一份多连接指南 |
| 安卓写大块数据只用 Write Without Response，一次一条 | 等 `onCharacteristicWrite` 再发下一条。和 [Nordic Android-BLE-Library](https://github.com/NordicSemiconductor/Android-BLE-Library)、[Gadgetbridge](https://codeberg.org/Freeyourgadget/Gadgetbridge) 的串行队列一样 |
| 安卓 HIGH 只在传大块时用 | 我们只在写地图帧时要 HIGH，写完 2 秒回 BALANCED。依据是 [BluetoothGatt.requestConnectionPriority](https://developer.android.com/reference/android/bluetooth/BluetoothGatt#requestConnectionPriority(int)) 的文档。省电多少**未实测** |
| 大块数据分片带偏移，收齐校验合格才回确认 | 仪表按偏移落位，位图去重。缺片时马上报缺哪些片，App 只补这些；原来的 8 秒整份重发留作兜底。补片思路参考 [InfiniTime BLEFS](https://github.com/InfiniTimeOrg/InfiniTime/blob/main/doc/BLEFS.md) 和 [Nordic DFU 的 PRN](https://github.com/NordicSemiconductor/Android-DFU-Library) |
| 通知发不出去要当正常情况处理 | 板上日志出现过 `ble: 10 秒内 40 条通知没发出去`。`ble_gatts_notify_custom` 返回 `BLE_HS_ENOMEM` 时，要紧的确认记下来，下一秒补发（`main/bulk_ack.c`，主机测试 `test/test_bulk_ack.c`） |
| NimBLE 日志降到 WARNING | INFO 每次 notify、write 都打一行。按我们的通知和 OBD 写入频率算，每秒约 40–80 行，占 115200 串口三四成（估计），打印时还堵核 0。Espressif 的吞吐示例也是这么配的（[throughput_app](https://github.com/espressif/esp-idf/tree/v5.5.2/examples/bluetooth/nimble/throughput_app)） |
| 扫描时开重复过滤表定时刷新 | `CONFIG_BT_CTRL_DUPL_SCAN_CACHE_REFRESH_PERIOD=5`：第一次信号弱被忽略的设备，5 秒后会再报。不用为清过滤表而重启扫描 |
| 记住地址的设备直接连，不扫 | OBD 接头记住地址后按地址 `ble_gap_connect`，省掉扫描 |

### 4.3 吞吐

- 我们**没有实测**仪表端 BLE 吞吐。手机侧可以从协议日志里同一帧第一片到确认的时间差估。
- 有出处的上限：Espressif 在 7.5 ms、DLE 251、2M 下测到写约 1.33 Mbps、通知 1.34–1.38 Mbps（屏蔽箱，[throughput_app README](https://github.com/espressif/esp-idf/tree/v5.5.2/examples/bluetooth/nimble/throughput_app)）。我们地图要 6–16 KB/s（按车速和出帧频率估），远低于这个数。
- 分片对齐：MTU 517 时我们每片 485 字节数据 + 15 字节头。Espressif 示例把载荷取成 495 字节，正好两个 251 字节链路层包（`bleprph_throughput/main/main.c` 注释 `Exactly aligns with 2 LL packets`）。我们**没改、未实测**。

## 5. 系统 / 任务 / 看门狗

### 5.1 任务怎么分核

| 任务 | 核 | 优先级 | 栈在 | 说明 |
|---|---|---|---|---|
| NimBLE 控制器 / 主机 | 0 | 23 / 21 | 内部 | sdkconfig 绑核 0 |
| `push`（送屏） | 0 | 6 | 内部 | 要高于同核的地图取样，否则写显存时被抢、写入拉长到撕裂 |
| `map2`（地图取样下半） | 0 | 5 | 内部 | |
| `mapjob`（地图帧解码） | 0 | 4 | PSRAM | 不调 flash 接口 |
| `thumb`（预览图预解码） | 0 | 3 | PSRAM | |
| `lvgl` | 1 | 5 | 内部 | 核 1 留给 LVGL |
| LVGL 绘制线程 ×2 | 不绑 | 3 | 内部 | `LV_DRAW_SW_DRAW_UNIT_CNT=2` |
| `rot2`（帮算旋转） | 1 | 1 | 内部 | 只吃核 1 的空闲时间 |

### 5.2 结论

| 建议 | 依据 |
|---|---|
| 别让高优先级任务等低优先级的帮手 | `push` 和 `rot2` 从同一个计数器领活；`push` 领完就把 `rot2` 手上没交的收回自己算，从不等它。帮手可能正被 LVGL 抢走 |
| 低优先级帮手要阻塞等活，别空转 | 任务看门狗盯着两个核的空闲任务（`ESP_TASK_WDT_CHECK_IDLE_TASK_CPU0/1`，超时 5 s）。帮手在核 1 空转会饿死空闲任务 |
| LVGL 任务别用任务通知唤醒 | LVGL 等绘制线程时用的就是任务通知。我们改用一个二值信号量在亮屏时叫醒它（`main/disp.c s_lvgl_wake`） |
| 熄屏时停掉 LVGL 重画登记 | `lv_display_enable_invalidation(false)`：定时器照跑（触摸、按键还要读），但不再画进帧缓冲，核 1 基本空闲。亮屏时整屏标脏重画，推送任务等这一帧画好再开显示，不先闪旧图。省多少电**未实测** |
| 熄屏久了让面板进睡眠 | 熄屏 5 分钟后发 SLPIN（0x10），唤醒先 SLPOUT（0x11）再等 120 ms（CO5300 驱动的 `CO5300_SLEEP_SETTLE_TIME_MS`）。省多少电**未实测** |
| 开动态调频，最低 80 MHz | `esp_pm_configure(240, 80, light_sleep=false)`。不能设 40：S3 的 flash/PSRAM 时钟和 CPU 同源，降到 40 MHz 晶振时要切低速模式（IDF `esp_hw_support/clk_utils.c`），我们代码在 PSRAM 里跑。送屏、LVGL 干活时各持一把 `ESP_PM_CPU_FREQ_MAX` 锁。省电**未实测** |
| 没有 32 kHz 晶振就别指望 BLE 连接下的深度省电 | 这块板的 XTAL_32K 两个脚被 I2C SDA（GPIO 15）和 I2S MCLK（GPIO 16）占了。BLE 连接下 light sleep 只能用主晶振，Espressif 给的 S3 数字是 3.3 mA，32 kHz 晶振时 230 µA（[nimble power_save](https://github.com/espressif/esp-idf/tree/v5.5.2/examples/bluetooth/nimble/power_save)）。我们没做 |

### 5.3 开机时间

一次开机的时间戳（板上日志，日志开头的毫秒数）：

| 阶段 | 改前 | 改后 |
|---|---|---|
| bootloader 加载并校验 6 MB 镜像 | 约 0.9 s | 同（没跳过校验） |
| 代码拷进 PSRAM（1.12 MB） | 约 80 ms | 同 |
| PSRAM 开机自检 | 约 0.24 s | 关掉（`CONFIG_SPIRAM_MEMTEST` 不设） |
| 进 `app_main` | 1534 ms | 1040 ms |
| 屏幕初始化（板级包） | 约 1.37 s | 约 1.36 s |
| 界面就绪 | 3115 ms | 2604 ms |

- 改后同时还做了：bootloader 只打 WARN、按速度优化，启动阶段几个 IDF 组件的 INFO 日志编译时去掉（顶层 `CMakeLists.txt`）。两次是不同构建，差值不全归这几项。
- 剩下最大的一块是屏幕初始化。板级包初始化表里写死了 600 ms + 600 ms 两个延时（`esp32_s3_touch_amoled_1_75c.c` 的 0x2B 和 0x11 两行）。能不能缩短**未实测**。

## 6. 构建与测试

| 建议 | 依据 |
|---|---|
| 纯计算单独成文件，在电脑上测 | 旋转、协议解析、OBD 会话、地图帧解码、手势判定都是纯函数，`cc` 直接编译跑（命令见 README）。`test/` 下 28 个测试文件 |
| 界面在电脑上渲染出图 | `tools/preview.sh` 用同一份表盘代码在主机上画 PNG；`tools/try_dial.sh` 单独编一个表盘。改绘制代码后和改前的图逐像素比对，有差异要说明是不是有意的 |
| 协议日志可以回放 | App 导出协议日志，`tools/preview.sh --replay` 喂给解析器再渲染表盘，不用手机和仪表就能复现 |
| 留一个性能模式 | menuconfig 打开 `S3GATE_PERF`：开机后自动拖选择页、滑表盘、进地图表盘，每秒打 fps、绘制、推屏的平均和最大。交付的固件要关掉 |
| 关键路径的日志要限频 | 送屏每 3 秒一行，内存每 10 秒一行，连接参数 500 ms 内合成一行。115200 串口一个字节约 87 µs，UART FIFO 只有 128 字节，连打几行会卡住调用的任务 |
| 看清镜像大小再定分区 | 当前固件 6,539,216 B（构建产物），factory 分区 8 MB。以后做 OTA 要两个应用分区，32 MB flash 要提前留位置 |

## 7. 踩过的坑

| 坑 | 现象 | 怎么办 |
|---|---|---|
| 板级包没定义 TE 脚 | 不知道能防撕裂 | 1.75C 的 TE 在 GPIO 13，约 60 Hz、高电平约 3% 的方波（板上实测） |
| CO5300 显存比屏宽 | 左边多 6 列，列地址不加偏移就对不上 | 列地址加 6（和板级包 `esp_lcd_panel_set_gap` 一样） |
| CO5300 窗口要偶数对齐 | 局部刷新错位 | 行起点取偶数、终点取奇数（`main/disp.c dirty_rows`）。xiaozhi 的 CO5300 板子用 rounder 回调做同样的事 |
| 1.75 和 1.75C 不是一块板 | 为 1.75 写的固件不能直接刷到 1.75C | 1.75C 对 1.75：屏幕复位 1 对 39，触摸复位 2 对 40。1.75 把 1/2 脚接 SD 卡 |
| `LV_ATTRIBUTE_FAST_MEM_USE_IRAM` 打开后链接失败 | IRAM 代码多了十几 KB，调试异常向量的 `j` 指令跳不到 128 KB 外 | 不开。IRAM 本来也是最缺的 |
| `XIP_FROM_PSRAM` 吃掉 PSRAM | 真地图帧一来，选择页预览图分配失败，只显示名字 | 只留 `FETCH_INSTRUCTIONS`。见 2.1 |
| 栈在 PSRAM 的任务写了 flash | IDF 断言 | 这类任务里不碰 NVS。要存就推给 `esp_timer` 回调做（`main/obd.c save_cb`） |
| 解码放在 NimBLE 主机任务里 | 解码时手机继续写，片可能被丢，App 等 8 秒整份重发 | 主机任务只收片，解码交给工作任务。见 3.1 |
| 通知缓冲满 | `ble_gatts_notify_custom` 返回 ENOMEM，确认丢了 | 检查返回值，要紧的补发。见 4.2 |
| NimBLE 绑定只存在内存 | 不开 `CONFIG_BT_NIMBLE_NVS_PERSIST` 时重启就丢绑定，手机还留着密钥，下次加密失败、连上就断 | 要配对就一起开持久化；擦 flash 重刷后同样会出现「手机有、仪表没有」。我们目前不做配对 |
| macOS 上打开串口会重启板子 | 一开串口工具板子就复位（日志 `rst:0x15 (USB_UART_CHIP_RESET)`） | 想看「跑了一阵以后」的日志，先开串口再复现，或者把关键状态做成定时日志 |
| 送屏任务优先级低于同核的地图取样 | 地图表盘送屏被抢、写入拉长，可能撕裂 | 送屏优先级高于同核所有画图任务。见 5.1 |
| 熄屏后 LVGL 照常画 | 白耗核 1 和 PSRAM 带宽 | 关重画登记。见 5.2 |
| 亮屏先闪熄屏前的旧图 | 亮屏一瞬间看到过时的画面 | 等整屏重画的第一帧送完再开显示（最多等 300 ms） |
| 在表盘自己的回调里切页 | 删掉了正在执行的对象 | 只记一个请求，回调返回后框架再切 |
| 没开 `LV_USE_SNAPSHOT` 又想截对象 | 没有现成接口 | 照 LVGL 9.5 `lv_snapshot_take_to_draw_buf` 的做法建一个临时层画进去（`main/dials/uk_snap.c`）。466×466 RGB565 约 424 KB，走 PSRAM |

## 8. 出处

- ESP-IDF 5.5.2 文档：[速度优化](https://docs.espressif.com/projects/esp-idf/en/v5.5.2/esp32s3/api-guides/performance/speed.html)、[RAM 用量](https://docs.espressif.com/projects/esp-idf/en/v5.5.2/esp32s3/api-guides/performance/ram-usage.html)、[外部 RAM](https://docs.espressif.com/projects/esp-idf/en/v5.5.2/esp32s3/api-guides/external-ram.html)、[flash/PSRAM 配置](https://docs.espressif.com/projects/esp-idf/en/v5.5.2/esp32s3/api-guides/flash_psram_config.html)、[电源管理](https://docs.espressif.com/projects/esp-idf/en/v5.5.2/esp32s3/api-reference/system/power_management.html)
- ESP-IDF 示例：[nimble throughput_app](https://github.com/espressif/esp-idf/tree/v5.5.2/examples/bluetooth/nimble/throughput_app)、[nimble power_save](https://github.com/espressif/esp-idf/tree/v5.5.2/examples/bluetooth/nimble/power_save)
- [espressif/esp-bsp esp_lvgl_port](https://github.com/espressif/esp-bsp/tree/master/components/esp_lvgl_port)
- [espressif/esp-iot-solution esp_mmap_assets](https://github.com/espressif/esp-iot-solution/tree/master/components/display/tools/esp_mmap_assets)
- [78/xiaozhi-esp32](https://github.com/78/xiaozhi-esp32)：同款板子的 CO5300 配置、资源分区、省电定时器
- [NordicSemiconductor/Android-BLE-Library](https://github.com/NordicSemiconductor/Android-BLE-Library)、[Android-DFU-Library](https://github.com/NordicSemiconductor/Android-DFU-Library)
- [Freeyourgadget/Gadgetbridge](https://codeberg.org/Freeyourgadget/Gadgetbridge)
- [InfiniTimeOrg/InfiniTime BLEFS](https://github.com/InfiniTimeOrg/InfiniTime/blob/main/doc/BLEFS.md)
- [esp-idf issue #10849](https://github.com/espressif/esp-idf/issues/10849)、[h2zero/NimBLE-Arduino issue #614](https://github.com/h2zero/NimBLE-Arduino/issues/614)
- [bitbank：ESP32-S3 的 SIMD 指令](https://bitbanksoftware.blogspot.com/2024/01/surprise-esp32-s3-has-few-simd.html)
