# Pocket1 固件

| 目录 | 用途 |
| --- | --- |
| `main/` | V3 应用、显示、录音、网络和阅读 |
| `components/` | LittleFS 与 qrcodegen，授权随源码保留 |
| `assets/` | 阅读字库、试读素材和离线探索问题 |
| `tests/` | Windows 主机测试及设备接口替身 |
| `tools/` | 界面生成、字库打包及 USB 传书工具 |

主固件同时复用 [UC8279 屏幕和按键驱动](../bringup/main/) 与 [板型定义](../hardware-test/main/)。仓库内的 `web/public/` 存放 V3 构建和字库打包所需的 OFL 字库文件。

Pocket1 的通用板型和 SD NAND 工程样板均为 **V3.2**。[V3.2 板卡手册](../../hardware/boards/continue-2026-12-07-v3_2.md)给出引脚、屏幕电源、专用候选的构建和镜像选择。

[根目录的旧版本构建命令](../../README.md#旧版本维护)使用预生成界面。需要重新生成该版本的界面时，在安装 Pillow 的 Python 环境中运行 `build-local.ps1` 并指定 `-UiPython`。界面生成器使用 Windows 自带字体，阅读字库使用 Noto Sans SC。相关许可证随阅读字库附带。

`partitions-ota.csv` 定义双应用分区及试启动回滚。USB 调试可以用 115200 波特发送 `CB1 status` 查询板型、版本和存储状态。已绑定设备升级时使用与当前分区布局相符的更新渠道，保留 NVS、录音区和 TF 内容。

设备配对和知乎服务使用续行接收端的配置。构建所需的公钥位于 `main/ota-public.pem`。本地编译无需设备、账号密钥或签名私钥。
