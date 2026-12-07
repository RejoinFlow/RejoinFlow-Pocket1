# RejoinFlow Pocket1

续行 Pocket1 是一台基于 ESP32-S3 的墨水屏设备，支持阅读、语音记录和看山对话。这份源码快照包含 V3 固件、屏幕与按键驱动、板型配置、协议、阅读字库和主机测试。查看知乎问题、转写和直答需要配对兼容的续行接收端。

## 构建 V3

准备 Windows PowerShell 7、Node.js 22 和 ESP-IDF 5.5.4 的 Windows 工具链。将下列两个工具链路径替换为本机实际目录。日常使用可拆卸 TF 卡的 V3 选 `v3-non-touch`。焊接 SD NAND 的工程板使用独立的 `v3-non-touch-sd-nand` 配置。具体板型见 [硬件说明](hardware/boards/continue-v3-non-touch-sd-nand.md)。

```powershell
$IdfPath = 'D:/esp-idf/.espressif/v5.5.4/esp-idf'
$ToolsPath = 'C:/Espressif/tools'
node scripts/generate-contract.mjs --check
./firmware/continue-board/build-pwa.ps1 -Board v3-non-touch -Ota -IdfPath $IdfPath -ToolsPath $ToolsPath
```

默认构建目录为 `firmware/continue-board/build/idf-ota-v3-non-touch/`。Windows 路径过长时，给脚本传入较短的绝对路径 `-BuildDirectory`。输出包括 `continue_board.bin`、分区表、阅读字库和内存报告。现有已绑定设备的正式升级使用匹配板型的签名包。官方公钥保留在固件中用于验签，构建命令只生成本地文件。

## 验证

安装 MSYS2 UCRT64 GCC 和 zlib 后，可在电脑上运行设备逻辑测试。测试使用 ESP-IDF 源码中的 cJSON。

```powershell
node --test scripts/board-profile.test.mjs scripts/check-board-memory.test.mjs
./firmware/continue-board/tests/run-host.ps1 -Gcc 'C:/msys64/ucrt64/bin/gcc.exe' -Idf $IdfPath
```

[固件目录说明](firmware/continue-board/README.md) · [设备与接收端契约](docs/CONTRACT.md)

## 授权

LittleFS、qrcodegen 和阅读字库保留各自的上游授权。项目许可证，以及看山图样、屏幕供应商波形和部分试读素材的再分发范围，留待公开发布前确认。
