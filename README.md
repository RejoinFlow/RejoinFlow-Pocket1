# RejoinFlow Pocket1 · 续行

Pocket1 是一台基于 ESP32-S3 的墨水屏设备。你可以读书、录下想法，也可以通过接收端浏览知乎选题，在「看山」里按住 REC 提问，再查看转写和回答。

## 通用板型

**Pocket1 V3.2（焊接式 SD NAND 工程样板）**是后续的通用板型，对应 2026-12-07 的 `SchematicV3_2` 样板。实体按键、ESP32-S3 引脚、屏幕供电、存储、镜像选择和验收统一查阅 [V3.2 板卡手册](hardware/boards/continue-2026-12-07-v3_2.md)。

## 设备上能做什么

| 入口 | 用法 |
| --- | --- |
| 阅读 | 从书架继续读，并在阅读时记录语音批注 |
| Sparks | 查看、继续处理自己的灵感和语音笔记 |
| Action | 打开推送到这台设备的题目和任务 |
| 探索 | 浏览知乎问题，打开一道题后记录自己的观点 |
| 看山 | 按住 REC 提问，用 Action 打开对话，用侧键翻阅回答 |

已缓存的知乎题卡可离线查看。新的在线选题、录音转写和看山回答由已配对的续行接收端提供。

## 连接知乎与其他平台

在手机或电脑登录续行并配对 Pocket1，然后从接收端选择知乎题目，发送到设备的 Action。设备上的「探索」用于浏览问题，「看山」用于语音问答。接收端有相应应用权限时，公开选题和直答即可使用。

`connectors/` 提供知乎连接器、可扩展的平台注册表，以及供接收端挂载的问答、推送和账号授权接口。现有续行网页可用个人 Access Secret 连接知乎；新的 OAuth 流程需要接收端挂载接口、登记回调并在网页上接入授权按钮。[连接器接入指南](docs/connectors.md) · [设备与接收端契约](docs/CONTRACT.md)

## 源码目录

| 目录 | 内容 |
| --- | --- |
| `firmware/continue-board/` | 设备主固件、字库、构建脚本和主机测试 |
| `firmware/bringup/` | 屏幕和按键驱动 |
| `hardware/boards/` | 板型和硬件配置 |
| `connectors/` | 平台注册表、知乎连接器、接收端接入模块和测试 |
| `contracts/` | 设备、接收端和客户端共用的协议定义 |
| `docs/` | 设备协议和连接器接入指南 |

## 构建 V3

准备 Windows PowerShell 7、Node.js 22 和 ESP-IDF 5.5.4 的 Windows 工具链，并把路径设为本机实际目录。

```powershell
$IdfPath = 'D:/esp-idf/.espressif/v5.5.4/esp-idf'
$ToolsPath = 'C:/Espressif/tools'
```

### V3.2 通用板型

V3.2 实机试刷使用 **1.0.321 私有适配候选**。用该候选的 `build-pwa.ps1` 配合 `-Board v3_2` 构建，步骤和镜像核对见 [V3.2 板卡手册](hardware/boards/continue-2026-12-07-v3_2.md#构建与更新)。

### 旧版本维护

本仓库 `main` 的 **1.0.319** 构建用于维护旧版本。可拆卸 TF 卡版选 `v3-non-touch`，早期 SD NAND 配置选 `v3-non-touch-sd-nand`。处理这些镜像时先核对 PCB 和原构建配置。

```powershell
node scripts/generate-contract.mjs --check
./firmware/continue-board/build-pwa.ps1 -Board v3-non-touch -Ota -IdfPath $IdfPath -ToolsPath $ToolsPath
```

上例输出到 `firmware/continue-board/build/idf-ota-v3-non-touch/`，包含 `continue_board.bin`、分区表、阅读字库和内存报告。Windows 路径过长时，传入较短的绝对路径 `-BuildDirectory`。现有已绑定设备的正式升级使用匹配 PCB 的签名包。官方公钥保留在固件中用于验签。

## 验证

安装 MSYS2 UCRT64 GCC 和 zlib 后，可在电脑上运行设备逻辑测试。测试使用 ESP-IDF 源码中的 cJSON。

```powershell
node --test scripts/board-profile.test.mjs scripts/check-board-memory.test.mjs
./firmware/continue-board/tests/run-host.ps1 -Gcc 'C:/msys64/ucrt64/bin/gcc.exe' -Idf $IdfPath
```

连接器测试可单独运行，两条命令都在仓库根目录执行。

```powershell
python -m pip install -e './connectors[web]'
python -m unittest discover -s connectors/tests
```

[固件目录说明](firmware/continue-board/README.md)

## 授权

LittleFS、qrcodegen 和阅读字库保留各自的上游授权。项目许可证，以及看山图样、屏幕供应商波形和部分试读素材的再分发范围，留待公开发布前确认。
