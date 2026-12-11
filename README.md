# hakios-pgp110

一加 Ace Pro（PGP110 / SM8475 "cape"）的 HakiOS 设备包。

- 内核：https://github.com/oosexgang/hakios-xnu-kernel
- 面板：BOE RM692E5，1080×2412，DSC cmd
- 触控：Synaptics S3910（HakiOS 现有驱动是 Goodix / FocalTech，需要新写）
- 构建：`make phone FROM=<本仓库> DEVICE=pgp110`（CI 已跑通）
- 状态：骨架，board.dts / soc.dtsi 由真机设备树生成，`tools/boards.py check` 通过

## 当前状态（2026-12-10 夜间）

| 项 | 状态 |
|---|---|
| 板级描述 board.dts / soc.dtsi | ✅ 由真机设备树生成，`boards.py check` 通过 |
| 内核 `mach.development.bcm2837` | ✅ CI 编出（18.4 MB） |
| loader.efi（认识 pgp110） | ✅ CI 编出 |
| payload（loader+内核+参数） | ✅ 18.5 MB |
| 身份（iPhone DeviceTree.im4p） | ✅ 从 IPSW 只取 66 KB，不需要整个固件 |
| 个性化 payload | ✅ 18.6 MB，CI 产出 |
| boot.img | ⛔ 缺 `firmware/pgp110/uefi/`，见 FIRMWARE.md |

工具：`tools/fetch-devicetree.py` 用 HTTP Range 从 IPSW 里只取 DeviceTree，避免下载 10 GB。

## 用户态镜像（2026-12-11）

CI `build-userland` 从 iPhone17,1 的 iOS 26.5.2 (23F84) IPSW 构建：

| 文件 | 大小 | sha256 |
|---|---|---|
| `root26-darwin.apfs` | 16,023,552 字节（含 32 个设备固件） | `9903f0e079c62ab05d47b851eb7aa1dc8348f0beed536567561e5e7807e19a02` |
| `system26-prune.apfs` | 4,291,932,160 字节 | `35fc9e14d3c50e578e312c2a63c657f9e4411e7b1c565ae1d1551814030ae247` |
| `flashboot.apfs` | 1024 blocks | `2f2a6457ed645ffad1838c8badeb33d2dc2d902e6bc1c70054f22d1f95edb547` |

`system26-prune.apfs` 含 59,530 个文件、571 个 launchd 作业、31 个 launch angels，
2,928 个 arm64e Mach-O 已经过 pacstrip。

固件：根镜像已包含 32 个设备固件（A730 GPU、QCA6490 Wi-Fi、S3910 触摸），来自私有仓库 `qcater/fw-pgp110`。

## 镜像获取（Release）

`https://github.com/qcater/hakios-pgp110/releases/tag/userland-20261211`

| 资产 | 字节 |
|---|---|
| `root26-darwin.apfs` | 4,194,304 |
| `flashboot.apfs` | 4,194,304 |
| `system26-prune.apfs.part-00` | 1,992,294,400 |
| `system26-prune.apfs.part-01` | 1,992,294,400 |
| `system26-prune.apfs.part-02` | 307,343,360 |

三片拼起来正好 4,291,932,160 字节，与构建日志里的 system 镜像大小一致。
拼接与校验步骤见 USERLAND.md。

## 同机型的并行移植

`Shuaige77791/taro-xnu`（HakiOS fork，分支 `gpu/a730-l1`）也针对 PGP110/SM8475 "Cape"：

- 设备包在 `devices/pgp110/`，只有 `device.conf` + `configs/`，**没有 board.dts**
- 自述状态：GPU `partial`（A730 M2 上电、GMU 时钟、GMU 常开计数器探针），
  display / touch / storage / wifi / audio / battery 全部 `missing`
- 配置里开了 `CONFIG_HAKIOS_ADRENO7`、`CONFIG_HAKIOS_UFS`、`CONFIG_GPU`，其余全关
- 备注提到部分零售机 `getprop` 返回 `PLK110`，实际硬件仍是 PGP110（Adreno 730，chipid 0x07030002）

它的触摸与 Wi-Fi 同样没做，没有可直接复用的驱动代码；价值在于确认了 SoC/GPU 标识。
