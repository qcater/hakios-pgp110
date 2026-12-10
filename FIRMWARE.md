# 固件（UEFI）这块怎么补

镜像已经能产出 `pgp110.payload`（loader + 内核 + 启动参数），并且可以用 iPhone 的
`DeviceTree.im4p` 写身份。**还缺一个 boot.img**，它要求仓库里有 `firmware/pgp110/uefi/`。

## 两条路

### A. U-Boot 板级移植（HakiOS 官方方式）

`hakios-uefi` 用的是 **U-Boot**：U-Boot 起 EFI loader，提供控制台、USB 抓取和映像加载。

需要：

1. `uefi-profiles/qualcomm/pgp110/profile.env`（板级参数，见 `platform/profile.env.example`）
2. U-Boot 的 SM8475/cape defconfig + 板级 overlay（`u-boot/files/`）
3. 厂商固件放到 `local-firmware/pgp110/`（不入库）

难点：U-Boot 对 SM8475 手机板没有现成支持，DRAM 初始化、USB、显示都要自己填。

### B. 复用 SM8475 的 Mu-Silicium（EDK2）

同 SoC 的 diting（红米 K50 至尊版）已经有能跑的 `uefi-mondrian`（Mu-Silicium 的 SM8475 端口）。
HakiOS 的 `loader.efi` 是标准 EFI 应用，任何能启动 EFI 应用的固件都能加载它。

做法：

1. 用 `uefi-mondrian` 编译出 `SILICIUM_UEFI.fd`
2. 把 `loader.efi` 放进 FAT 卷的 `EFI/BOOT/BOOTAA64.EFI`
3. `mkboot.py` 打成 boot.img，`fastboot boot`

风险：uefi-mondrian 的板级配置是 K50 至尊版的，面板/触控/内存映射未必对得上 PGP110；
但它是目前最接近“能看到画面”的路径。

## 不管走哪条，下一步都一样

1. 先把 `boot.img` 做出来，哪怕黑屏，只要能 `fastboot boot` 后回到 Android
2. 用 `./bench` 或 loader 日志确认内核有没有起来
3. 再逐个修显示 / 触控 / 存储
