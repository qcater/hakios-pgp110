# xnupboot：在固件里启动 HakiOS loader 的小应用

`loader.efi` 默认从固定地址 `0xF0000000` 读 XNUP payload（`arch/arm64/boot/src/conventions.h`）。
这个应用做三件事：

1. 检查 `0xF0000000` 处的 XNUP 头
2. 找到名字为 `loader.efi` 的条目
3. `LoadImage` + `StartImage` 把它跑起来

## 为什么需要它

Mu-Silicium 固件默认启动自己的 `UniXNU.efi`，不会启动 HakiOS 的 loader。
把这个应用编进固件、替换掉 UniXNU 的启动项，就能让 HakiOS 的 loader 接管。

## 编译

需要 **EDK2 的构建系统**（不是 gnu-efi）：Ubuntu 的 binutils 没有
`efi-app-aarch64` 目标，`objcopy` 出来的 PE 没有可选头，固件加载不了。
正确做法是把它作为一个 EDK2 模块加进 `uefi-mondrian` 的 DSC/FDF 一起编。

## 状态

- 源码：完成
- gnu-efi 试编：能出 ELF，转 PE 失败（缺可选头）
- EDK2 模块化：未做
