# 用户态镜像：从 Release 取回

`build-userland` 每次构建会把镜像发布到 **Releases**（tag 形如 `userland-20261211`）。

## 下载

在仓库 Releases 页面下载：

```
root26-darwin.apfs              4 MB     引导卷
flashboot.apfs                  4 MB
system26-prune.apfs.part-00     1.9 GB
system26-prune.apfs.part-01     1.9 GB
system26-prune.apfs.part-02    余下
```

## 拼接

Linux / WSL / Git Bash：

```sh
cat system26-prune.apfs.part-* > system26-prune.apfs
```

macOS：

```sh
cat system26-prune.apfs.part-* > system26-prune.apfs
```

## 校验

```sh
sha256sum root26-darwin.apfs system26-prune.apfs flashboot.apfs
```

对照 README 里记录的哈希（随构建变化，以当次构建日志“产物清单”为准）：

```
root26-darwin.apfs      3899c93646a81a29d24327a2de18e6be19a65496a62c05882430fdce7f357f46
system26-prune.apfs     e24ca5c12617f581f7c3eb15d772e1dfc216576760fe0c3695dade7d404804ac
flashboot.apfs          2f2a6457ed645ffad1838c8badeb33d2dc2d902e6bc1c70054f22d1f95edb547
```

## 注意

- 镜像里**不含** Apple 的 IPSW 原始文件，也不含厂商固件；生成过程在 CI 里完成，仓库不保存
- 镜像里**缺 GPU / Wi-Fi 固件**（构建日志 `NO FIRMWARE in this image`），会影响 SpringBoard 的图标和材质
- 这些镜像与 `boot-xnup.img` 配套使用：固件 + loader 负责启动，镜像提供用户态
