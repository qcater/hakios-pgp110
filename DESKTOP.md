# 进桌面还差什么

## 启动链现状

```
boot.img → BootShim → 固件(含 XnupBoot) → loader.efi → XNU → launchd → SpringBoard
```

前四段已经就绪，且都是设备无关或来自真机数据。缺的是**用户态镜像怎么到设备上**。

## 关键约束

| 项 | 数字 |
|---|---|
| payload 上限（`PAYLOAD_MAX_SIZE`） | 64 MiB |
| system 镜像 | 4,291,932,160 字节（4.0 GiB） |
| root 镜像 | 16,023,552 字节（含固件） |

**system 镜像塞不进 payload**，差了 60 多倍。所以「进桌面」必须解决镜像的落盘或搬运：

### 方案 A：UFS 直读（最接近成品）

把 system/root 写进 userdata 分区，由内核的 UFS 驱动挂载。

- 需要：HakiOS 的 `ufs_native` 驱动在 SM8475 上可用
- 参考：redwood（POCO X5 Pro）的状态是 `storage works: ufs_native=1`
- 工作量：UFS 驱动适配 + APFS 挂载点

### 方案 B：USB 暂存（HakiOS 现在的做法）

loader 进 USB recovery，用 `bench` 把镜像推进内存再启动。

- 优点：不用 UFS，能先看到桌面
- 缺点：每次启动都要连电脑推 4 GB（官方在 renoir 上实测 136 秒）
- 需要：真机上把 loader 的 USB 通道跑通

### 方案 C：缩小到 payload 里（只够 launchd）

用 `mkimage26.py --min` 生成最小系统卷，体积小得多，但只有 launchd/dyld/几个命令，
**没有 SpringBoard**，到不了桌面。

## 结论

「进桌面」不是改一个配置能到的，卡在两件事：

1. **UFS 驱动**（方案 A）或 **USB 通道**（方案 B）——都要真机调
2. **显示**——没有画面，SpringBoard 起来了也看不见

在真机验证之前，我能做的是把方案 A/B 的代码与脚本准备好，不能替设备跑起来。
