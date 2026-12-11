# PGP110 硬件与驱动缺口

## 已确认的芯片

| 部件 | 型号 | 来源 |
|---|---|---|
| SoC | SM8475 "Cape" | DT `qcom,cape-mtp` |
| GPU | Adreno 730（chipid 0x07030002） | taro-xnu 设备确认 + DT |
| 面板 | BOE RM692E5，1080×2412，DSC cmd | 内核 cmdline `msm_drm.dsi_display0=` |
| 触摸 | Synaptics S3910（SPI @0x990000） | DT `synaptics_tcm@0` |
| Wi-Fi | **QCA6490**（WCN6855 家族，CNSS） | DT `qcom,cnss-qca6490@b0000000` |
| 存储 | UFS KLUFG8RHGB | `/sys/block` |

Wi-Fi 节点关键信息（来自 `live.dts`）：

```
compatible = "qcom,cnss-qca6490"
reg        = <0xb0000000 0x10000>        // smmu_iova_ipa
wlan-en-gpio  = <&tlmm 0x50 0>
bt-en-gpio    = <&tlmm 0x51 0>
sw-ctrl-gpio  = <&tlmm 0x52 0>
xo-clk-gpio   = <&tlmm 0xcc 0>
```

## 驱动现状（HakiOS 主线）

| 部件 | 主线驱动 | 差距 |
|---|---|---|
| 触摸 | `touch-goodix` / `touch-ft3658u` / `touch-ft5x06` | 没有 Synaptics TCM 驱动，S3910 要新写 |
| Wi-Fi | `wifi-wcn6750` | 我们是 QCA6490（WCN6855 家族），协议相近但驱动不通用 |
| GPU | `gpu-a660` 系列 + `hakios-metal` | A730 属 Adreno 7 系，taro-xnu 有 `CONFIG_HAKIOS_ADRENO7` 的部分实现 |

## 可复用的线索

- UniXNU 的 diting 组件（`DitingPlatform24`）描述里明确包含 **QCA6490**，说明同 SoC 的 K50 至尊版已经有 QCA6490 的驱动代码，可作为移植 HakiOS Wi-Fi 的参考
- taro-xnu 的 `devices/pgp110/configs` 里有 `CONFIG_HAKIOS_ADRENO7=y`，说明 Adreno 7 系驱动已在推进

## 固件（需从本机提取）

| 固件 | 目录 | 文件 |
|---|---|---|
| GPU | `/vendor/firmware` | `a730_sqe.fw`、`a730_gmu.bin`、`a730_zap.mbn` |
| Wi-Fi | `/vendor/firmware_mnt` | `amss.bin`、`m3.bin`、`bdwlan*`、`bdf*` |
| 触摸 | `/odm/firmware/tp` | Synaptics TCM 固件 |

采集脚本：`scripts/collect-firmware.sh`（在手机上以 root 运行）。
打包进根镜像的路径：`firmware/pgp110/fw/`（HakiOS `root26-darwin.sh` 约定）。
