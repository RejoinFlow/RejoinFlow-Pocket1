# 早期 SD NAND 设计记录

当前的 SD NAND 工程样板和 Pocket1 后续通用板型均指 **V3.2**。接线、供电和镜像选择见 [V3.2 板卡手册](continue-2026-12-07-v3_2.md)。下文存档早期电源与存储方案，供维护旧固件配置时参考。

## 原理图和布板

用带控制器、支持 3.3 V SD/SPI 的工业级 SD NAND 作为板载存储。4 GB（32 Gb）pSLC 可作为首版验证容量。录音为单声道 16 kHz 16 bit PCM，128 个 60 秒槽的原音峰值约 246 MB，余量用于书库、字库和文件系统。BOM 锁定前按拟用料号核对 SPI、供电、掉电行为、控制器磨损管理及交期。[MK STPA 工业 pSLC SD NAND 数据手册](https://www.sd-nand.com/datasheet/MK%C2%A0SD%C2%A0NAND-STPA%20Industrial%C2%A0Grade%C2%A0pSLC%288_16_32_Gb%29%C2%A0Datasheet%C2%A0202305%C2%A0Rev%C2%A01.0.pdf)

沿用 V3 的 SPI2 布线。首版在同一 PCB 上保留可选 TF 卡座焊盘时，将其与 SD NAND 设计为互斥装配，确保只有一个存储器连接到原有 CS。下表为示例 LGA-8 的功能映射，生产封装与焊盘编号以最终料号为准。[MK STPA 引脚表](https://www.sd-nand.com/datasheet/MK%C2%A0SD%C2%A0NAND-STPA%20Industrial%C2%A0Grade%C2%A0pSLC%288_16_32_Gb%29%C2%A0Datasheet%C2%A0202305%C2%A0Rev%C2%A01.0.pdf#page=6)

| SD NAND | V3 接法 |
| --- | --- |
| CMD / DI | GPIO11 · MOSI |
| CLK | GPIO12 · SCLK |
| DAT0 / DO | GPIO13 · MISO |
| DAT3 / CS | GPIO17 · 低有效，外部上拉到同一存储电源 |
| DAT1、DAT2 | 每根独立上拉到同一存储电源 |
| VDD、VSS | 3.3 V 受控电源和地 |

CMD、DAT0、DAT1、DAT2 和 DAT3 使用 10 kΩ 外部上拉，电源去耦靠近封装。预留 SCLK 串联阻尼和 VDD、CS、SCLK、MISO 测试点。核对共享电源在 Wi-Fi、屏幕刷新与 SD NAND 写入叠加时的压降。采用有放电路径的电源开关，实测关断时 VDD 降至器件要求范围，确认 I/O 无反灌。首版保留 4 MHz 上限，依据板级波形、刷屏并发和断电试验再调整时钟。[ESP32-S3 SD 上拉要求](https://docs.espressif.com/projects/esp-idf/en/v5.5.4/esp32s3/api-reference/peripherals/sd_pullup_requirements.html) [ESP32-S3 SPI 共用总线](https://docs.espressif.com/projects/esp-idf/en/v5.5.4/esp32s3/api-reference/peripherals/sdspi_share.html)

## 固件与存储

早期 SD NAND 构建选择 `-Board v3-non-touch-sd-nand`，其串口状态和 OTA 镜像采用模型标识 `continue-v3-non-touch-sd-nand`。TF 卡座设备按 `-Board v3-non-touch` 构建。采用早期共享电源的设计在关电前把存储 CS 切到输入，冷启动先留出放电时间，再等供电稳定后使能片选和 SPI。挂载后，屏幕待机保持共享电源。存储故障走既有互斥恢复和内部录音保底。

产测负责为全新样板预置 FAT32，并核对容量、目录和写入断电恢复。正常启动和故障重试只挂载已有文件系统。既有录音、书籍、书签、批注与原音上传通道使用相同逻辑卷和文件布局。设备接口继续使用 `tf` 标识，串口可用 `tfRemovable=false` 区分安装形式。原音收到持久云端回执后才释放本机占用，书籍按设备下载或 USB 导入。工程样板使用独立镜像，带卡旧机与工程样板分别验收。

## 样件验收

1. 从空白样板进入产测，验证一次受控预置。关闭 Wi-Fi 从预置卷启动并读取中文书。
2. 在录音写入、书籍翻页和屏幕刷新并发时记录电压、SPI 错误率、读写延迟和看门狗。
3. 分别在录音数据、录音索引、书籍清单写入和持久回执前后模拟掉电。验证已确认的数据、书签、待传记录和空间回收。在故障卷上核对系统回退和无格式化行为。
4. 在旧 TF 版重复现有 USB、OTA、录音、读卡故障恢复和书库测试，复核新镜像按型号隔离。所选 NAND 的容量、温度和耐久由板级试验确认。
