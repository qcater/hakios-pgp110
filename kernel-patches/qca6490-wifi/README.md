# QCA6490（PCIe）Wi-Fi：进度与缺口

> 2026-12-12。驱动已写进 HakiOS，**尚未上机**。这一份记录的是“为什么和触摸完全不同”以及接下来按什么顺序做。

## 一、这颗芯片和 wifi.c 里那颗不是一回事

HakiOS 现有的 `drivers/board/wifi.c` 是给 **WCN6750** 写的（红米 POCO X5 Pro / SM7325）：那是一个挂在
SoC 自己的 WPSS 六边形 DSP 上的模块，驱动要做的是**把固件灌进 DSP、让 TrustZone 认证、拉起 GLINK/QRTR**。

PGP110 的 Wi-Fi 是 **QCA6490**，设备树里是 `qcom,cnss-qca6490@b0000000`：

- 它是**独立芯片**，挂在 SoC 的 **PCIe0** 上（`qcom,pcie@1c00000` → `pcie0_rp` → `cnss_pci`）
- 固件（`amss.bin`）由主机**通过 PCIe 下载进芯片**（Linux 的 `cnss2`），不是 TrustZone 认证 DSP 镜像
- 之后主机和芯片之间是 **ath11k** 的 CE 环 / HTC（HakiOS 的 `kernel/lx` 里有 ath11k，但只有 WCN6750 那条 AHB 路径）
- IPA 卸载用的是 `smmu_iova_ipa = 0xb0000000`

所以：**没有任何一段可以照搬 `wifi.c`**。要写的是 PCIe 主机控制器 + CNSS 下载 + ath11k 的 PCIe 路径。

## 二、从真机设备树拿到的、已经确定的

`qcom,pcie@1c00000`（`live.dts`）：

| 项 | 值 |
|---|---|
| parf | `0x01c00000`（0x3000） |
| phy | `0x01c06000`（0x2000） |
| dm_core | `0x60000000`（0xf1d）—— 核心寄存器 / RC 配置空间 |
| elbi | `0x60000f20`（0xa8）—— 链路状态 |
| iatu | `0x60001000`（0x1000） |
| conf | `0x60100000`（0x100000）—— 根端口配置空间 |
| ranges | `0x60200000`（64 KB，IO）、`0x60300000`（0x3d00000，内存） |
| perst / wake | GPIO 94 / 96 |
| PHY 初始化序列 | **82 条** `(offset, value, delay)`，就写在设备树 `qcom,phy-sequence` 里 |

电源：`vreg-1p8 = pm8350c_l10`（1.2 V）、`vreg-0p9 = pm8350_l5`（0.88 V）、`gdsc-vdd = gcc_pcie_0_gdsc`。

时钟（`gcc-sm8450.c`，`tools/qupclocks.py` 同法）：

| 时钟 | halt_reg | 投票位（都在 `0x62008`） |
|---|---|---|
| slv_axi | `0x7b020` | 0 |
| mstr_axi | `0x7b028` | 1 |
| cfg_ahb | `0x7b030` | 2 |
| aux | `0x7b034` | 3 |
| slv_q2a | `0x7b01c` | 5 |
| pipe | `0x7b03c` | 4 |

电源域：`pcie_0_gdsc` 的 gdscr = `0x7b004`（bit0 关，bit31 表示已上电）。

**没确定的**：核心和 PHY 的复位寄存器（设备树只给了 `<&gcc 4>`、`<&gcc 7>` 两个索引，厂商
`gcc-sm8450.c` 的复位表才有偏移）；两个稳压器在 RPMh cmd-db 里的名字。这两项目前**故意没有写死**，
驱动会说“没找到 / 没给”，然后继续或跳过，而不是猜一个数往寄存器里写。

## 三、写进去的东西

`drivers/board/qca6490.c`（约 620 行），按 `wifi.c` 的“阶梯”风格，`pcie_step=N` 走到第 N 步：

1. **读**——PARF 状态、ELBI 链路状态、核心头，看固件留下了什么
2. **写**——按板级 `wifi { }` 给的名字打开 1.8 V / 0.9 V
3. **写**——六个时钟投票 + 电源域
4. **写**——PHY 退出低功耗，然后按设备树那 82 条序列初始化
5. **写**——PARF：DBI/ATU 基址、设备类型 = RC、时钟复位控制、系统控制、屏蔽中断；
   然后开 LTSSM，等链路到 L0（`pcie_wait=MS`，默认 500）
6. **读**——根端口和下游设备的配置空间：vendor/device/class/BAR
7. **写**——iATU 的一个出站窗口：把根端口的 `0x60300000` 窗口翻译到芯片的 BAR
8. **读**——通过窗口读芯片的 `TCSR_SOC_HW_VERSION`（0x0224），确认窗口真的通

`wifi=1` 走完 6 步并保持链路。收尾时（`hakios_qca6490_quiesce()`）把时钟投票和电源还回去。

板级：`soc.dtsi` 新增 `pcie { }`（上表的值）、`board.dts` 新增 `wifi { radio-model = <1>; ... }`
并列出特性 `wifi-qca6490`；`boards.py` 认识这两段；文档（features.md / drivers.md / boot-args.md /
模板）已按工具重新生成。

## 四、还差什么（按顺序）

| # | 事 | 说明 |
|---|---|---|
| 1 | 复位寄存器 | 厂商 `gcc-sm8450.c` 的 reset 表，补进 `soc.dtsi` 的 `resets` |
| 2 | 稳压器名称 | 真机 cmd-db 的资源名，补进 `board.dts` 的 `wifi { supplies }` |
| 3 | **CNSS 固件下载** | 把 `amss.bin` 经 PCIe 灌进芯片并让它跑起来（Linux `cnss2`：BAR、host-cap、QMI over mbox） |
| 4 | SMMU | 给这颗芯片的 stream 建上下文（`smmu { wifi_stream }`），它才能拿到主机的环地址 |
| 5 | ath11k 的 PCIe 路径 | `kernel/lx` 里的 ath11k 目前只走 WCN6750 的 AHB 窗口；CE 环、HTC 都要改成 PCIe |
| 6 | ~~主机测试~~ | 已补：`workbench/qca6490_test.c`，5 个场景（BAR 尺寸、识别、窗口、版本、收尾） |

## 五、老实说

这一颗的工程量比触摸大一个数量级：触摸是“一个 SPI 设备 + 一个协议”，Wi-Fi 是“**主机控制器 + 枚举 +
固件下载协议 + 一个 Linux 驱动栈的移植**”。而且和触摸一样，**在启动链没有任何证据之前，这些都只能算
“写好了，没见过电”**。

最短路径仍然没变：先让 `boot-paint.img` 的条纹出现在屏幕上，证明固件会执行；再谈 PCIe、显示、UFS。
