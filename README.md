# hakios-pgp110

一加 Ace Pro（PGP110 / SM8475 "cape"）的 HakiOS 设备包。

- 内核：https://github.com/oosexgang/hakios-xnu-kernel
- 面板：BOE RM692E5，1080×2412，DSC cmd
- 触控：Synaptics S3910（HakiOS 现有驱动是 Goodix / FocalTech，需要新写）
- 构建：`make phone FROM=<本仓库> DEVICE=pgp110`
- 状态：骨架，board.dts / soc.dtsi 由真机设备树生成，`tools/boards.py check` 通过
