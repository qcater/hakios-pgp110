# PC 端一键测试

Windows 上双击一个文件，把手机拉进 bootloader、喂镜像、然后告诉你看屏幕上的什么。

## 准备（一次就够）

1. **platform-tools**（adb 和 fastboot）：<https://developer.android.com/studio/releases/platform-tools>
   解压到任意目录，加进 PATH，或者直接放进这个 `pc` 目录（脚本会在同目录找 `adb.exe` / `fastboot.exe`）。
2. 手机：**USB 调试打开**，插线后在手机上点「允许」。
3. 镜像：不用你操心——手机 `/sdcard/Download/DSH-Go/` 里已经有
   `boot-v5.img`、`boot-v5-v2.img`，脚本会用 `adb pull` 自己取。

## 用

| 命令 | 干什么 |
|---|---|
| 双击 `test-boot.bat` | **纯内存启动**（`fastboot boot`），不写盘 |
| `test-boot.bat flash` | 刷到 boot 分区（会写盘，脚本会要你输 YES） |
| `test-boot.bat recover` | 卡住时回 Android |
| `test-boot.bat check` | 只看设备和镜像头，不动手机 |

在 PowerShell 里也可以直接用：

```powershell
.\test-boot.ps1                 # 内存启动
.\test-boot.ps1 -Mode flash     # 刷入
.\test-boot.ps1 -Mode check     # 检查
```

## 它会自动做的事

- 找 `adb` / `fastboot`（PATH、`%LOCALAPPDATA%\Android\Sdk\platform-tools`、`C:\platform-tools`、本目录）
- 从手机 `adb pull` 镜像（电脑上已有就跳过）
- **校验镜像头**（前 8 字节必须是 `ANDROID!`，并打印头版本）
- `adb reboot bootloader` → 等 fastboot 设备出现（最多 120 秒）
- `fastboot boot boot-v5-v2.img`；被拒就自动换 `boot-v5.img`（v4 头）
- 把全过程记进同目录的 `test-boot.log`

## 屏幕上怎么看

| 画面 | 含义 |
|---|---|
| 白条纹 | 固件执行了 |
| 左上角**红**块 | 执行了，但没找到 payload |
| 左上角**绿**块 | 找到 payload 了 |
| 左上角**黄**块 | `loader.efi` 加载失败 |
| 左上角**青**块 | 正在启动 loader |
| 还是 OnePlus logo | 连 BootShim 都没跑 |
| 黑屏 / 自己重启 | 执行了但早崩 |

文字可能出不来（UEFI 控制台没起来），**以颜色为准**。拍张照就行。

## 卡住怎么办

```powershell
.\test-boot.ps1 -Mode recover
```

不行就长按电源键 10 秒；再不行音量下+电源进 fastboot。

## 常见报错

| 报错 | 原因 |
|---|---|
| `fastboot devices` 空 | 数据线/驱动；换成原装线、装 Google USB Driver |
| `no permissions` | Windows 驱动问题；用 `check` 模式先确认能看到设备 |
| `invalid boot image header` | 换另一个头版本（脚本会自动试 v2 → v4） |
| `adb unauthorized` | 手机上点「允许」，或撤销 USB 授权后重插 |
