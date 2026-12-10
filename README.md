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
