# 状态汇总（2026-12-11）

## 已验证的事实

| 项 | 证据 |
|---|---|
| 内核 | `mach.development.bcm2837`，18,473,744 字节，CI 构建 |
| loader | 87,552 字节；反汇编 `movk #0x1030` → payload 基址 `0x10308070` |
| payload | 18,561,544 字节；个性化后 18,568,768 字节，`identity 7188 bytes` |
| 固件 | `SILICIUM_UEFI.fd` 3,145,728 字节；FV 内有 `4A7D1C33…XnupBoot` |
| 固件 DTB | sha256 `aa47143f84e5a0bccd88df628282c7fdbe5195c698802aad67a74de00362c527`，CI 比对 |
| 内存表 | 37 个保留区逐项来自 `/sys/firmware/fdt` |
| boot.img | 7,467,008 字节，v4 头，gzip 内核 + payload |
| system 镜像 | 1,047,835 blocks = 4,291,932,160 字节 |
| root 镜像 | 4,194,304 字节 |
| Release | `userland-20261211`，5 个资产 |

## 未完成（依赖外部条件）

1. **真机启动验证**：`fastboot boot boot-xnup.img`，需要人操作并反馈屏幕现象
2. **固件采集**：`/vendor/firmware`、`/vendor/firmware_mnt`、`/odm/firmware/tp`，需要 root shell（当前 Shizuku 后端连不上）
3. **触摸驱动**（S3910）、**Wi-Fi 驱动**（QCA6490）、**GPU**（A730）：驱动开发，见 NEXT-STEPS.md

## 仓库

- `qcater/hakios-pgp110`：设备包、固件构建、XnupBoot、用户态构建、镜像发布
- `qcater/unixnu-pgp110`：UniXNU 路线的存档（iPadOS 18.7.10 方向，未完成）
