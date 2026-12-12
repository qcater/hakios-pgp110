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
| 触摸 | 不能（未上机） | 驱动已写完并接入 HakiOS，主机测试通过；协议从官方源码确认；待真机 |
| Wi-Fi | 不能（未上机） | QCA6490 在 PCIe0 上，与主线的 WCN6750 完全不同路；PCIe 链路驱动已写（6 步阶梯），固件下载/ath11k 未做 |
| 显示 | 不能 | RM692E5 初始化未接入 HakiOS 显示驱动 |

## 六、还要做的事（优先级从高到低）

1. **确认固件是否执行**：刷 `boot-paint.img`，看条纹还是 logo。这是所有后续工作的前提。
2. **修 boot header**：若 v4 必刷、v0/v2 必失败，需要确定哪种头能让 `fastboot boot` 通过。
3. **显示**：把 RM692E5 的 DSI 初始化接进 HakiOS `display{}` + `display-scan`，先点亮帧缓冲。
4. **用户态落盘**：UFS 驱动适配（参考 redwood `ufs_native=1`），或打通 loader 的 USB 推流（bench）。
5. ~~**触摸驱动**~~：已完成代码部分（2026-12-12）。`drivers/board/synaptics.c` 接入
   geni_spi / GPIO / RPMh / 输入上报 / Kconfig / drivers.c / boards.py，`workbench/touch_synaptics_test.c`
   主机 6 个场景通过。**剩下的只有上机**：`touchscreen=-1` 看引脚，`touchscreen=1` 看 identify 是否
   打印 `part "S3910"`；供电稳压器的 RPMh 名（`ldo4` / `ldoc3`）和时钟偏移仍需真机核对，
   见 `kernel-patches/synaptics-touch/README.md`。
6. **GPU**：Adreno 730 属 Adreno 7 系，主线只有 A660；参考 taro-xnu 的 `CONFIG_HAKIOS_ADRENO7`。
7. **Wi-Fi**：QCA6490 走 PCIe0，不是 WPSS DSP。第一段（PCIe 主机控制器 + 链路训练 + 端点识别）
   已写进 `drivers/board/qca6490.c`（2026-12-12，`wifi-qca6490`），`pcie_step=N` 逐步走；还缺 CNSS
   固件下载、SMMU 流、ath11k 的 PCIe 路径，见 `kernel-patches/qca6490-wifi/README.md`。
8. **音频/电源/相机**：最后阶段。

### 触摸驱动这一项的具体交代

协议（TCM2 的两种帧、SPI 模式 3、报告布局字节码）此前是猜的，这次从 Synaptics 官方
Linux 驱动源码确认了：写 `{命令, 长度, 载荷}`，读 `{0xA5, 代码, 长度, 载荷, 0x5A}`，
布局由 `0x25` 命令返回的字节码决定。驱动按这套实现，主机测试覆盖了成帧、校验、
布局解析、上报与收尾。**没有在真机上跑过一次**，这是当前唯一的缺口。

## 七、资产位置

- 设备包与 CI：`github.com/qcater/hakios-pgp110`
- 固件平台：`github.com/qcater/unixnu-pgp110`
- 厂商固件（私有）：`github.com/qcater/fw-pgp110`
- 用户态镜像 Release：`userland-20261211`
- 手机存储：`/sdcard/Download/DSH-Go/`（boot 镜像、固件、日志、脚本）

## 七点五、2026-12-12：找到“卡第一屏”的一个硬错误

`XnupBoot` 原来按固定地址找 XNUP payload，候选里有一个 `0x10308070`。这个地址是按
“kernel 加载在 0x10008000”推出来的——但**本机 DRAM 从 0x80000000 开始**（真机设备树 `memory` 节点：
`0x80000000+0x6a000000`、`0xf1400000+0xec00000`、`0x0800000000` 起的三段），`0x10008000` 和
`0x10308070` **都不在 DRAM 里**。

在 UEFI 阶段读一个不存在的物理地址，ARM 上就是外部中止——没有任何输出，屏幕停在 logo。这和实际现象
完全一致。

payload 真实位置应当是 `0x80308070`（DRAM 基址 0x80000000 + kernel 偏移 0x8000 + shim 0x70 + 固件 0x300000）。

修复：`XnupBoot` 不再猜地址。先试 `0x80308070`，找不到就**用固件自己的内存描述表**扫一遍
（16 字节步进，每个常规内存区前 64 MiB），按 XNUP 魔数找。同时把扫描结果打到屏幕和调试日志上。

## 七点六、进桌面这条路：不需要 UFS

HakiOS 自己的记录（`Documentation/darwin26-boot.md`：renoix 的 "RAM-only builds"）写得很清楚：
4.27 GB 的系统镜像是**通过 USB 推进内存**的（loader 的 `oem ramdisk` / `append` / `patch` 命令，
"No storage commands were used"）。所以：

- 我们的固件里**没有 UFS 驱动**（uefi-mondrian 的 pgp110Pkg / mondrianPkg 的 DSC 里都没有，只有三星的 UfsDxe）
  这件事，对第一次进桌面**不是拦路虎**
- 需要的是：固件跑起来 → loader 起来 → 主机用 fastboot 的 oem 命令把 4.27 GB 推进内存

这也意味着我先前"UFS 是进桌面前提"的判断是错的，写在这里免得再走回头路。

## 八、风险

- 刷机有变砖风险；软砖可用「切槽」或 MSM 工具恢复，硬砖需要售后。
- 目前所有镜像**都没有启动成功过**，任何结论都待真机验证。
