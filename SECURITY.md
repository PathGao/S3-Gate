# 安全

## 怎么报告

请在 GitHub 仓库的 Security 页点 Report a vulnerability 私下报告，不要开公开 issue。写清楚影响哪部分（固件、App、devlink）、怎么复现、你用的版本。

只维护 `main` 分支的最新代码，旧版本不单独修。

## 已知的设计限制

下面这些是现有设计的取舍，不算漏洞，报告前请先看：

- 仪表的蓝牙不配对、不加密（原因见 [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) 的「蓝牙」一节）。附近的设备都能连上仪表，发 MotoNav 协议和 S3 扩展命令，比如改显示内容、切模式、改设置。
- 汽车模式的 OBD 适配器 Vgate iCar Pro 2S 用 BLE 连接，不需要配对。

## 不要提交的东西

- 高德、和风的 Key 只写在 `android/local.properties`，这个文件不进 git。如果你在仓库或提交历史里发现了 Key，也请私下报告。
- 签名文件（`*.jks`、`*.keystore` 等）和 devlink 的密钥（`~/.s3gate-devlink/`）都不进仓库。
