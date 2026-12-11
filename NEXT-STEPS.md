# 到这里之后要做什么

按依赖顺序，剩下的都是真机或驱动工作。

## 1. 先让镜子起来（必须真机）

```powershell
fastboot boot boot-xnup.img
```

看屏幕输出，四种结果对应四个方向（见 VERIFY.md）。这一步不做，后面全是盲改。

## 2. 采集固件（需 root shell）

`scripts/collect-firmware.sh`，产物放 `firmware/pgp110/fw/`：

| 固件 | 路径 | 文件 |
|---|---|---|
| GPU | `/vendor/firmware` | `a730_sqe.fw`、`a730_gmu.bin`、`a730_zap.mbn` |
| Wi-Fi | `/vendor/firmware_mnt` | `amss.bin`、`m3.bin`、`bdwlan*` |
| 触摸 | `/odm/firmware/tp` | Synaptics TCM 固件 |

## 3. 触摸驱动（Synaptics S3910）

- 硬件：SPI @ `0x990000`，IRQ/reset 在 TLMM，见 `live.dts` 的 `synaptics_tcm@0`
- 主线只有 Goodix / FocalTech / FT5x06，需要新写一个 `touch-synaptics` 驱动
- 参考：Linux 的 `synaptics_tcm` / `synaptics_tcm_spi` 驱动，以及厂商固件协议（TCM2）
- 工作量：约 1–2 周（含真机调试点数、坐标、压力）

## 4. Wi-Fi 驱动（QCA6490 / WCN6855 家族）

- 总线：PCIe，带 BAR 重映射与 MSI
- 固件：`amss.bin`（diting 的驱动里只引用这一个）
- 主线 `drivers/board/wifi.c` 是 **WCN6750 专用**（AHB 窗口、CE 寄存器布局），不能直接套
- 可参考 `UniXNU-diting` 的 `drivers/DitingWifi/`：
  - `DitingWifiPci.cpp`（BAR/MSI）
  - `DitingWifiPlatform.cpp`（平台供电与下载）
- 工作量：约 3–6 周

## 5. GPU（Adreno 730）

- 主线是 A660 系（`gpu-a660`），A730 需要 Adreno 7 系支持
- taro-xnu 分支有 `CONFIG_HAKIOS_ADRENO7`（M2 上电、GMU 时钟、常开计数器），可作起点
- 没有 GPU，SpringBoard 的图标和材质画不出来（日志里 `gpu=0` 时就是这样）

## 6. 显示

- 面板 BOE RM692E5，初始化序列在 `dts/parts/panel-rm692e5.dsi`
- HakiOS 的 `display-scan` 需要 `intf1` 在 SoC 文件的 `display { }` 里
- 先把帧缓冲点亮，再谈刷新率
