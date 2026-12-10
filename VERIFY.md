# 启动验证步骤（在有 boot.img 之后）

## 前提

- 手机：PGP110，bootloader 已解锁，`fastboot devices` 能看到
- 电脑：装好 platform-tools
- 镜像：从仓库 Actions 产物里拿 `pgp110-*.payload` 或以后的 `boot.img`

## 一、只有 payload 时：先验完整性

```sh
python3 kernel/tools/image.py show pgp110-personalized.payload
```

期望看到四行：`loader.efi`、`kernel`、`cmdline`、`identity`（7188 字节）。
`identity` 是 Apple 的设备树，说明身份已经写入。

## 二、有 boot.img 时：内存启动

```powershell
adb reboot bootloader
fastboot devices
fastboot boot boot.img
```

**不要** `fastboot flash`。这是纯内存启动，重启就回 Android。

## 三、看什么

| 阶段 | 现象 | 说明 |
|---|---|---|
| 1 | 屏幕出现 loader 打印（`display W x H at ...`） | UEFI 起来了 |
| 2 | 内核日志开始滚动 | XNU 已接管 |
| 3 | 停在某个 `launchd` 或 panic | 继续看日志定位 |
| 4 | 黑屏但 fastboot 返回 OKAY | UEFI 起了但显示没初始化 |

## 四、失败怎么回

```powershell
fastboot reboot
```

长按电源键也行。**任何情况下都不会写坏存储**，因为 `fastboot boot` 不落盘。

## 五、日志

- 屏幕上的打印：拍照或抄下来
- 若后续接了 USB 串口或 `./bench`，日志在 `logs/` 下

## 已知的坑

- 打包器目前只支持 boot header v0–v2，本机原厂是 v4；如果 `fastboot boot` 直接拒绝，就是这个原因
- 没有 UEFI 固件时不会产出 boot.img（见 FIRMWARE.md）
