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

## 触摸参数（从 live.dts 提取，2026-12-11）

SPI 引擎 `spi@990000`（GENI）：

```
reg            = <0x990000 0x4000>
interrupts     = <0 0x25d 4>
clock-names    = "se-clk", "m-ahb", "s-ahb"
clocks         = <&gcc 0x5e>, <&gcc 0x86>, <&gcc 0x87>
spi-max-frequency = 0x2faf080 (50 MHz)
```

Synaptics S3910 节点（`synaptics_tcm@0`，`compatible = "synaptics-s3910"`）：

| 项 | 值 |
|---|---|
| IRQ GPIO | `0x15`（21），flags `0x2008` |
| RESET GPIO | `0x14`（20） |
| enable1v8 GPIO | `0x61`（97） |
| vdd_2v8 供电 | phandle `0x2fd` |
| vcc_1v8 供电 | phandle `0x31a` |
| 显示坐标 | `0x438 × 0x96c`（1080 × 2412） |
| 面板坐标 | `0x21c0 × 0x4b60` |

### board.dts 里将来的 touch { } 草稿

```dts
touch {
    serial-engine = <0x00990000>;
    // clocks / vote-register / votes：需要 tools/qupclocks.py 配合厂商 gcc-sm8450.c 生成
    bus-pins = <MISO MOSI CLK CS>;   // 来自 pinctrl phandle 0x58d/0x58e
    interrupt = <21>;
    reset = <20>;
    coordinates = <1080 2412>;
};
```

### 固件

`/odm/firmware/tp` 已采集到（在 `fw-pgp110` 私有仓库）：

- `FW_S3910_BOE*.img`（BOE 面板，本机用的就是 BOE）
- `LIMIT_S3910_BOE*.img`
- `LIB_S3910_BOE_HBP.so`

### 依赖顺序

触摸要能用，必须先有显示：没有画面就看不到点按位置。所以顺序是
显示（RM692E5 初始化 + 帧缓冲）→ 触摸驱动（TCM2 over SPI）→ 校准。
