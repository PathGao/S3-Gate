# devlink 的 Mac 端

协议见 `docs/devlink.md`。这里有五个程序，都在 `tools/devlink` 这个 uv 项目里：

| 命令 | 作用 |
|---|---|
| `devlink-bridge` | 常驻。MQTT → `~/.s3gate-devlink/devlink.sqlite`，语音转文字，崩溃转储解析，事件行打到标准输出 |
| `devlink-mcp` | stdio MCP server，给 Claude Code 查库、发命令、推固件（仓库根目录 `.mcp.json` 已注册，名字 `devlink`） |
| `devlink-gate` | 对当前 commit 跑主机测试和固件构建，结果记进库。`push_ota` 只认通过的记录 |
| `devlink-autopilot` | 常驻。设备出事就开一轮无头 Claude Code 修固件、推 OTA，每轮记进 `~/.s3gate-devlink/journal.md` |
| `devlink-sim` | 圆屏 + App 模拟器，联调和测试用 |
| `devlink-call` | 在命令行经 MCP 调一个工具，排查用：`devlink-call status` |

下面的命令都在仓库根目录下跑，前缀 `uv run --project tools/devlink`（下文简写成 `dl`）：

```bash
alias dl='uv run --project tools/devlink'
```

## 1. 配置

```bash
mkdir -p ~/.s3gate-devlink
cp tools/devlink/config.example.toml ~/.s3gate-devlink/config.toml
```

要改的：`[broker]` 的 host 和 mac 账号密码（VPS 上 `/etc/mosquitto/s3g/creds.txt`），`[ota]` 的 `upload_target`、`http_base`、`build_dir`，`[autopilot]` 的 `repo`、`worktree`。没有配置文件时每个命令都会报「找不到配置文件」并告诉你从哪复制。

OTA 签名密钥：32 字节原始二进制，默认 `~/.s3gate-devlink/ota.key`（`[ota] key` 可改）。固件构建时读同一个文件，所以先有密钥再构建：

```bash
head -c 32 /dev/urandom > ~/.s3gate-devlink/ota.key && chmod 600 ~/.s3gate-devlink/ota.key
```

依赖：`brew install mosquitto whisper-cpp`（mosquitto 只有本地测试要），whisper 模型 `~/.s3gate-devlink/models/ggml-small.bin`。崩溃解析借 DivelinkOS 的 ESP-IDF（同 `tools/idf.sh`），不用另装。

## 2. 起 bridge

```bash
dl devlink-bridge >> ~/.s3gate-devlink/bridge.out 2>> ~/.s3gate-devlink/bridge.err
```

标准输出只有下面这些行，一行一个事件：

```
DEVLINK CONNECTED broker=… session=1
DEVLINK MARK dev=AB12 id=3 t=123456
DEVLINK AUTO_MARK dev=AB12 id=5 why=…
DEVLINK SNAP dev=AB12 id=5 missing=0 path=~/.s3gate-devlink/snaps/AB12-…-s5.png
DEVLINK VOICE dev=AB12 id=4 ms=4200 status=done text="限速牌显示不对"
DEVLINK CRASH dev=AB12 cd=5 fw=… status=parsed|no_elf|parse_error|incomplete sig=… top=…
DEVLINK OTA dev=AB12 st=recv|ready|applied|retry|abort|selftest_err|reject pct=100 reason=… sid=7
DEVLINK BOOT dev=AB12 reset=panic fw=… ota_state=pending_verify
DEVLINK VALID dev=AB12 fw=…
DEVLINK E2E dev=AB12 sid=7
DEVLINK ROLLBACK dev=AB12 fw=<回到的版本> pushed=<被回滚的版本> sid=7
DEVLINK OVERSIZE dev=AB12 what=voice|core|snap bytes=<声明的长度> limit=<上限>
```

几条处理规则：

- OTA 事件、`valid`、OTA 后的 `boot`、ota 的 `reject` 都带 `sid`，bridge 按 `sid` 找会话；没有 `sid` 才退回这台设备最新的会话。`valid` 没带 `sid` 时找推送的 fw 就是现在跑的 fw、还没结束的那次（中间 `ready`/`applied` 丢了也认）。
- `e2e` 事件（新固件自检在问回路通不通）：bridge 提交后马上回 `{"op":"e2e_ack","sid":<同一个 sid>}`，打一行 `DEVLINK E2E`。bridge 不跑，新固件等不到确认会回滚（`no_e2e_ack`）。带 `pre` 的 `e2e` 是下好待切换的固件在问 Mac 在不在：照样回，不打行；没回就不切换，一直等。MCP 的 `send` 不发 `e2e_ack`。
- 判重复在判重启之前：同一 type 的 seq 和上一帧相同就丢弃（QoS1 重投、App 补发）。只有 seq=0 且内容和上一帧不同才算新开机（上次开机这个 type 只发出 seq=0 就崩了）。
- 语音结束帧声明超过 300000 字节（30 秒 × 8000 字节再留 25%）、转储结束帧声明超过 256 KB（coredump 分区大小）时整段丢弃，记一条 `_oversize` 事件，不按声明分配内存；转储这种情况不回 `cd_ack`。
- 转储文件是 coredump 分区的原始数据（24 字节头 + ELF + 填充 + CRC32），用 `esp_coredump --core-format raw` 解析。

autopilot 另外打 `DEVLINK CYCLE`、`DEVLINK CYCLE_DONE`、`DEVLINK HALT`。

bridge 用持久会话（固定 client_id，clean_session=false）。Mac 睡着或 bridge 没跑时，上行帧在 VPS 的 broker 上排队（VPS 配置把队列放大到 20 万条，客户端 14 天不上线才清），醒来连上后按顺序补收补处理。

## 3. 在 Claude Code 里被事件唤醒

让 Claude Code 用 Monitor 工具挂在 bridge 输出上（每个事件一条通知，最长 30 分钟要重新挂）：

```
Monitor(
  description="S3-Gate 圆屏事件",
  timeout_ms=1800000,
  command="tail -n 0 -F ~/.s3gate-devlink/bridge.out ~/.s3gate-devlink/bridge.err | grep --line-buffered -E '^DEVLINK (MARK|AUTO_MARK|SNAP|VOICE|CRASH|OTA|BOOT|VALID|ROLLBACK|HALT|CYCLE_DONE)|Traceback|出错'"
)
```

收到 `MARK`/`VOICE` 后用 MCP 的 `marks`、`logs(mark=N)` 看现场；`CRASH` 后用 `coredumps(id=…)` 看调用栈。

MCP 工具：`status`、`logs`（since/until、mark 前后 N 秒、grep、limit）、`metrics`、`events`、`marks`（含语音转写）、`snaps`（截屏 PNG 路径，用 Read 看图）、`coredumps`（id、reparse）、`send`（下行命令，等 ack；不发 `ota`，`args` 里的 `op` 和参数 `op` 不一致就不发）、`push_ota`（dry_run 可选，固件只能经它推）。

## 4. 推固件

```bash
dl devlink-gate              # 主机测试（README 里那组 cc 命令）+ tools/idf-devlink.sh build（个人版，开 devlink）+ 核对构建配置，记进库
dl devlink-call push_ota '{"dry_run": true}'
dl devlink-call push_ota
```

gate 的主机测试读仓库 README「电脑上跑算法测试」下面那个代码块里所有 `cc -I ` 开头的命令（含 `components/devlink` 的测试），同一代码块里的变量行（`J=...`）先执行。`HOST_TESTS_LIST=1 bash tools/devlink/autopilot/host_tests.sh` 只列出选中的命令。构建过了还要看 `build/config/sdkconfig.h`：`CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE` 和 `CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH` 必须是 1，否则 gate 不过（沿用旧 `sdkconfig` 时会这样，删掉 `sdkconfig` 重新构建）。

`push_ota` 的护栏（代码里检查，谁调都一样）：工作区干净；HEAD 有通过的 gate 记录且 bin 的 sha256 就是 gate 那次构建的；bin 比 commit 新；一小时内不超过 `[ota] max_per_hour` 次（默认 4）；签名密钥存在且是 32 字节。通过后把 bin 以 sha256 为文件名 scp 到 VPS，HEAD 一下 URL 核对长度，把 ELF 按 sha 前 16 位登记到 `~/.s3gate-devlink/elf/`（之后崩溃转储靠它解析），最后发带 `sig` 的 `ota` 命令（`sig` = HMAC-SHA256(密钥, `"<sid>|<size>|<sha256>|<url>"`)，见 `docs/devlink.md` 第 2 节）。

## 5. autopilot

触发：崩溃转储处理完、`auto_mark`、语音转写完、回滚。同一时刻只跑一轮，排队的同类事件合并进下一轮。

一轮：在专用 worktree（默认 `../S3-Gate-devlink-auto`，分支 `devlink-auto`，第一次从 main 分出）里跑

```
claude -p --output-format json --permission-mode dontAsk --permission-prompts none \
  --mcp-config ~/.s3gate-devlink/cycles/<N>-mcp.json --strict-mcp-config --max-budget-usd 5 \
  --allowedTools Read Edit Write Glob Grep mcp__devlink__* "Bash(<gate 命令>*)" "Bash(tools/idf-devlink.sh build*)" \
                 "Bash(cc *)" "Bash(/tmp/test_*)" "Bash(git add*)" "Bash(git commit*)" "Bash(git status*)" …
```

prompt 模板是 `tools/devlink/autopilot/prompt.md`。没有 git push、reset、checkout，没有任意 shell，不改全局 Claude 设置。MCP server 和 gate 从这个仓库（不是 worktree）跑，worktree 里改 `tools/devlink/` 骗不过护栏。

代码里的护栏（除了 push_ota 那几条）：

- autopilot 轮次里的 push_ota 另查：在 `devlink-auto` 分支、本轮恰好 1 个 commit、是起点的后代、本轮没推过、没熔断，并且从上次成功推送的 commit（没推过就是 autopilot 第一轮开始时的 HEAD）到 HEAD 的完整差异没碰受保护路径。受保护路径有两类。一是 gate 会执行或读取的东西：`tools/devlink/`、`README.md`、`test/`、`tools/idf.sh`、`tools/idf-devlink.sh`、`sdkconfig.devlink`、`CMakeLists.txt`、`components/*/CMakeLists.txt`、`sdkconfig.defaults`、`partitions.csv`。二是固件里的救命代码（OTA 下载和切换、签名验证、自检判定、帧编解码、命令解析）：`components/devlink/devlink.c`、`components/devlink/Kconfig`、`components/devlink/dl_ota*`、`dl_valid*`、`dl_sig*`、`dl_frame*`、`dl_cmd*`、`dl_evfmt*`（都在 `components/devlink/` 下），以及 `main/ble.c` 里 devlink 的分流。匹配方式：以 `/` 结尾是目录前缀，带 `*` 的按 fnmatch，其余是完整路径。`main/ble.c` 不整份保护（它还管 MotoNav、码表传感器、OBD 等全部蓝牙功能），只看差异里增删的行和改动所在的函数，含 `#DL,`、`devlink`、`ble_phone_bin`、`ble_phone_mtu`、`ble_phone_rssi`、`ble_phone_bulk_ms`、`s_dl_bulk_ms` 就拒绝。配置里的 `protected_paths` 只能往上加。救命代码只能由人审核后手动推送（人跑 `push_ota` 不受这条限制）。
- 每轮结束查 main 没动、分支只前进，否则熔断。分支上比上次成功推送多出来的 commit（被拒的、gate 不过的、推送后又提交的）存成 `~/.s3gate-devlink/cycles/<N>-rejected.patch`，然后在 autopilot 专用 worktree 里 reset 回上次成功推送的 commit，不留给下一轮。
- 熔断：同一崩溃签名（调用栈前 4 帧函数名的哈希）在修复推送后又出现 2 次，或新固件被回滚 2 次。熔断后不再开新轮，journal 写「需要人处理」。处理完：`dl devlink-autopilot --resume`（同时清掉推送基线，下一轮开始时的 HEAD 是新基线，所以先把分支整理好再 resume）。

记录：每轮一行进库里 `cycles` 表，同时追加一节到 `~/.s3gate-devlink/journal.md`（触发、诊断、改了哪些文件、commit、测试和构建、有没有 OTA、之后设备有没有发 valid）。只看这个文件就够。

```bash
dl devlink-autopilot            # 常驻
dl devlink-autopilot --once     # 检查一次
dl devlink-autopilot --status   # 熔断状态和最近几轮
```

## 6. 常驻（launchd）

Mac 必须开着、不睡眠，autopilot 才能跑。睡着时事件在 broker 上排队，醒来 bridge 补收，autopilot 接着处理（只看它第一次启动之后的事件）。

防睡眠：系统设置 → 电池 → 选项 →「电源适配器供电时防止自动进入睡眠」，合盖仍会睡。或者在一个终端里挂 `caffeinate -s`（接电源时有效）。

`tools/devlink/autopilot/com.s3gate.devlink.plist.example` 是 bridge 的 launchd 示例，仓库里只放了文件，没有安装。装法：

```bash
sed -e "s#REPO#$PWD#" -e "s#/Users/USER#$HOME#" tools/devlink/autopilot/com.s3gate.devlink.plist.example \
  > ~/Library/LaunchAgents/com.s3gate.devlink-bridge.plist
launchctl bootstrap gui/$(id -u) ~/Library/LaunchAgents/com.s3gate.devlink-bridge.plist
# autopilot：复制一份，Label 改 com.s3gate.devlink-autopilot，devlink-bridge 改 devlink-autopilot，日志名改 autopilot.out/err
# 停：launchctl bootout gui/$(id -u)/com.s3gate.devlink-bridge
```

## 7. VPS（Debian 13）

```bash
bash tools/devlink/vps/gen-certs.sh <VPS 域名或 IP>          # Mac 上：自签 CA + 服务器证书，CA 私钥不离开 Mac
scp -r tools/devlink/vps ~/.s3gate-devlink/pki <vps>:/root/s3g-setup/
ssh <vps> 'bash /root/s3g-setup/vps/setup.sh /root/s3g-setup/pki'
```

`setup.sh` 幂等，装 mosquitto（TLS 8883，账号 mac/app，ACL：mac 读 up/app 写 down，app 写 up/app 读 down）和 darkhttpd（只读、不列目录，端口 8780，目录 `/srv/s3g-fw`）。端口被别的程序占着就停下不动，不碰 3x-ui/xray，不动 iptables，ufw 开着才加放行规则。云厂商安全组要放行 TCP 8883 和 8780。

## 8. 测试

```bash
cd tools/devlink
uv run pytest -q                  # 本地 mosquitto（随机端口）上跑 sim → bridge → SQLite → MCP，autopilot 整圈，VPS 配置
uv run python tests/falsify.py    # 证伪：逐条把被测代码改坏，确认对应测试变红，再改回
```
