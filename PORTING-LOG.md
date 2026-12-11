# 一加 Ace Pro（PGP110 / SM8475）iOS 26 移植记录

> 整理自 2026-12-05 至 12-12 的工作过程。文件大小一律用 MB。

## 一、目标

给一加 Ace Pro 移植 iOS 26（HakiOS 路线），最终目标是进 SpringBoard。
中途明确过：iOS 26.x 是 arm64e，UniXNU 路线到不了，必须走 HakiOS。

## 二、关键决策与理由

| 决策 | 理由 |
|---|---|
| 放弃 UniXNU 的 iOS 26 | UniXNU 的 arm64e 只支持带 PAC 的 sheng（SM8550），SM8475 不在列 |
| 改用 HakiOS | 红魔 10 Pro / 红米 K90 已在 SM8750 上跑通 iOS 26.6.2，说明可行 |
| 设备包从真机 FDT 生成 | `tools/board.py new` 直接读 `/sys/firmware/fdt`，面板/触控/内存全部真实 |
| 固件用 uefi-mondrian 自建 | 同 SoC 的 Mu-Silicium 端口，替换 UniXNU 启动项为 XnupBoot |
| 用户态镜像在 CI 构建 | 4 GB 镜像不可能从手机网络下载，CI 里构建后发 Release |

## 三、时间线（按证据）

1. **确认硬件**：SoC `qcom,cape-mtp`（SM8475）、面板 BOE RM692E5 1080×2412 DSC、触控 Synaptics S3910（SPI 0x990000）、UFS KLUFG8RHGB、Wi-Fi QCA6490。
2. **内核与 loader 编出**：`mach.development.bcm2837` 17.6 MB，`loader.efi` 85 KB。
3. **payload 与身份**：payload 17.7 MB；从 iPhone17,1 的 iOS 26.5.2 IPSW 里用 HTTP Range 只取 66 KB 的 `DeviceTree.im3p`，写入身份 7 KB。个性化后 17.7 MB。
4. **自建固件**：uefi-mondrian 编译出 `SILICIUM_UEFI.fd` 3 MB，FV 内确认有 `4A7D1C33…XnupBoot`；板级 DTB 哈希与真机一致。
5. **内存表重写**：37 个保留区逐项来自真机 `reserved-memory`；XNU 候选区修正到真实 8 GiB 段（0x980000000）。
6. **用户态镜像**：CI 从 IPSW 解包（rootfs 14305 MB、cryptex 5722 MB），pacstrip 处理 dyld 缓存，注入 15 个 HakiOS arm64e 库，生成 system 4083 MB（59,530 文件、571 个 launchd 作业、31 个 launch angels）与 root 15 MB。
7. **固件进入镜像**：采集到 A730 GPU、QCA6490 Wi-Fi、S3910 触摸共 32 个固件文件，打包进私有仓库，CI 注入根镜像后 root 镜像变为 15 MB。
8. **首次真机尝试**：v4 头镜像被 bootloader 接受但卡一加第一屏；`logfs/logdump/rawdump` 三个分区无内容，KSU 报告里也没有固件痕迹。
9. **下一步实验**：给 XnupBoot 加“最早期盲刷屏”（往 0xB8000000 写条纹），生成了 `boot-paint.img` 7.1 MB，尚未测试。

## 四、踩过的坑

| 问题 | 修复 |
|---|---|
| CI 缺 `feeds.toml` 的 soc 源 | 补 SM8475 种子、驱动、补丁 |
| 组件路径解析成 `{component}` | 改用 diting 的 UniXNU 分支 + 安装脚本 |
| runner 用 arm64 | 换 macos-15-intel（组件只支持 x86_64 Darwin） |
| ipsw 工具资源名错 | `linux_x86_64` 而非 `amd64` |
| payload 地址算错 | 0x13008070 → 0x10308070（0x10008000+0x70+0x300000） |
| 固件改错文件 | 实际编译的是 `pgp110Pkg/pgp110.dsc`，不是 mondrianPkg |
| system 镜像超 fastboot 限制 | 裁 emoji 字号，1,056,374 → 1,047,835 blocks |
| Release 上传 403 | gh 在克隆仓库里推断错仓库，加 `-R` |
| push 静默失败 | 每次 push 后用远端内容校验 |
| v4 头被拒 | 重打 v0 / v2 头 |

## 五、当前能力

| 能力 | 状态 | 原因 |
|---|---|---|
| 进桌面 | 不能 | system 镜像 4083 MB，塞不进 64 MB payload；缺 UFS 直读或 USB 推流 |
| 触摸 | 不能 | 驱动骨架 226 行，未接入 HakiOS、未编译、未上机 |
| Wi-Fi | 不能 | 主线驱动是 WCN6750 专用，QCA6490 未移植 |
| 显示 | 不能 | RM692E5 初始化未接入 HakiOS 显示驱动 |

## 六、还要做的事（优先级从高到低）

1. **确认固件是否执行**：刷 `boot-paint.img`，看条纹还是 logo。这是所有后续工作的前提。
2. **修 boot header**：若 v4 必刷、v0/v2 必失败，需要确定哪种头能让 `fastboot boot` 通过。
3. **显示**：把 RM692E5 的 DSI 初始化接进 HakiOS `display{}` + `display-scan`，先点亮帧缓冲。
4. **用户态落盘**：UFS 驱动适配（参考 redwood `ufs_native=1`），或打通 loader 的 USB 推流（bench）。
5. **触摸驱动**：把 `synaptics.c` 接进 HakiOS（geni_spi、GPIO、输入上报、Kconfig），先验证能读到 0xA5 标记。
6. **GPU**：Adreno 730 属 Adreno 7 系，主线只有 A660；参考 taro-xnu 的 `CONFIG_HAKIOS_ADRENO7`。
7. **Wi-Fi**：移植 QCA6490，参考 diting 的 `DitingWifiPci.cpp` / `DitingWifiPlatform.cpp`。
8. **音频/电源/相机**：最后阶段。

## 七、资产位置

- 设备包与 CI：`github.com/qcater/hakios-pgp110`
- 固件平台：`github.com/qcater/unixnu-pgp110`
- 厂商固件（私有）：`github.com/qcater/fw-pgp110`
- 用户态镜像 Release：`userland-20261211`
- 手机存储：`/sdcard/Download/DSH-Go/`（boot 镜像、固件、日志、脚本）

## 八、风险

- 刷机有变砖风险；软砖可用「切槽」或 MSM 工具恢复，硬砖需要售后。
- 目前所有镜像**都没有启动成功过**，任何结论都待真机验证。
