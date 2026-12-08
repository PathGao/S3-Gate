# 参与贡献

## 提 issue

- 报 bug 用 bug 模板。要写固件版本、App 版本、模式，能复现的附上协议日志。
  - 版本：App 的「关于与诊断」页同时显示 App 和仪表固件的版本。仪表上短按电源键打开快捷面板，点「关于」也能看到固件版本。
  - 协议日志：App「关于与诊断 → 协议日志」里导出。它能在电脑上回放（`tools/preview.sh --replay`），比截图有用。
- 功能建议用功能建议模板。先看 [docs/ROADMAP.md](docs/ROADMAP.md) 和 [docs/phone-app-design.md](docs/phone-app-design.md) 第 2 节，可能已经排上或已经决定不做。
- 安全问题不要开公开 issue，见 [SECURITY.md](SECURITY.md)。

## 提 PR

- 从你 fork 的分支提到 `main`。一个 PR 只做一件事。
- 大改动（新模式、改协议、改分区表）先开 issue 说清楚再动手。
- PR 描述写改了什么、为什么、怎么测的。改了界面附上 `tools/preview.sh` 出的图或实机照片。
- 行为变了，同一个 PR 里改对应的文档（`docs/` 下）。

## 提交前跑什么

环境和命令见 [docs/DEVELOPING.md](docs/DEVELOPING.md)。

| 改了什么 | 要跑 |
|---|---|
| 固件任何代码 | `tools/idf.sh build` 能编过 |
| `main/` 里的纯逻辑（协议解析、算法） | [DEVELOPING.md 第 5 节](docs/DEVELOPING.md#5-电脑上跑测试) 里对应的测试。新加的纯逻辑模块配一个 `test/test_xxx.c`，命令加进第 5 节 |
| 协议（MotoNav 或 S3 扩展） | 同时改 `test/vectors/s3ext.txt`，固件的 `test_s3ext` 和 App 的 `./gradlew test` 都要过 |
| 表盘 | `tools/preview.sh <输出目录> <表盘名>` 出图看一遍。它会先删掉输出目录里已有的 PNG，别指向放着别的图的目录 |
| 表盘编号或清单（`tools/dial_codes.json`、`registry.c`） | `python3 tools/gen_dial_codes.py`，再 `tools/export_dials.sh` |
| 安卓 App | 在 `android/` 下 `./gradlew test` |

能实机测的就实机测，PR 里写明测了什么、没测什么。

## 代码风格

照仓库现有代码写，下面是从现有代码总结的。

C（固件）：

- 4 空格缩进。函数的左花括号另起一行，`if`、`for` 的左花括号不换行。
- 小写加下划线，按模块加前缀（`speed_pick`、`ride_state_update`）。
- 头文件用 `#pragma once`，开头一两行注释说明这个模块做什么，链到对应文档章节和测试文件。
- 不碰硬件的计算单独成文件，写成不依赖 ESP-IDF 的纯 C，在电脑上测。硬件和任务放在另外的文件里调它。

Kotlin（App）：

- 不依赖 Android 的逻辑放 `android/core`（纯 JVM，单测在 `core/src/test`），界面和系统接口放 `android/app`。
- 颜色、尺寸只从 `Theme.kt` 取，规则见 [android/DESIGN.md](android/DESIGN.md)。
- 依赖版本只写在 `android/gradle/libs.versions.toml`。
- API Key 只写在 `android/local.properties`，不进 git。

通用：

- 注释用中文，写为什么，不复述代码。
- 文档用中文，句子短，写事实和数字。
- 提交信息用中文，一行说清改了什么，需要时补一句为什么。
