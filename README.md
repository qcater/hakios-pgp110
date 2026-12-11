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
| `root26-darwin.apfs` | 1024 blocks（4 MB 引导卷） | `3899c93646a81a29d24327a2de18e6be19a65496a62c05882430fdce7f357f46` |
| `system26-prune.apfs` | 1,047,835 blocks（4.0 GiB） | `e24ca5c12617f581f7c3eb15d772e1dfc216576760fe0c3695dade7d404804ac` |
| `flashboot.apfs` | 1024 blocks | `2f2a6457ed645ffad1838c8badeb33d2dc2d902e6bc1c70054f22d1f95edb547` |

`system26-prune.apfs` 含 59,530 个文件、571 个 launchd 作业、31 个 launch angels，
2,928 个 arm64e Mach-O 已经过 pacstrip。

已知缺口：镜像里没有 GPU/Wi-Fi 固件（构建日志：`NO FIRMWARE in this image (board: pgp110)`）。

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
