# 实验：用同 SoC 的 Mu-Silicium 固件打 boot.img

目的：先验证 **SM8475 的 UEFI 固件能不能在 PGP110 上跑起来**。
这不是 HakiOS 系统镜像——里面的固件是 diting（红米 K50 至尊版）编译的 UniXNU 固件，
只会去启动它自己的 `UniXNU.efi`，不会加载 HakiOS 的 `loader.efi`。

## 它验证什么

- BootShim 能不能把 FD 复制到 `0xA7400000`
- 固件能不能拿到显示、跑起来
- 我们的 `fastboot boot` 流程通不通

## 怎么复现

```sh
# 1. 拉 diting 的固件产物（需要 gh 已登录，且有该仓库读权限）
gh api repos/nagatoquin33/UniXNU-diting/actions/artifacts/14542642407/zip > fd.zip
python3 -c "import zipfile;zipfile.ZipFile('fd.zip').extractall('fd')"

# 2. 修正 BootShim 里的 image_size（diting 写的是 0x300070，实际 FD 是 0x300000）
python3 - <<'PY'
import struct
b=bytearray(open('fd/BootShim.bin','rb').read())
struct.pack_into('<Q', b, 16, 0x300000)
open('fd/BootShim.bin','wb').write(b)
PY

# 3. 打 v4 boot.img（本机 bootloader 用 v4 头）
python3 - <<'PY'
import gzip
blob = open('fd/BootShim.bin','rb').read() + open('fd/SILICIUM_UEFI.fd','rb').read() \
     + open('pgp110-personalized.payload','rb').read()
blob += b'\0' * (-len(blob) % 16)
open('kernel.gz','wb').write(gzip.compress(blob, 6, mtime=0))
PY
python3 fd/mkbootimg.py --kernel kernel.gz --dtb live.dtb \
  --header_version 4 --pagesize 4096 --base 0x10000000 \
  --kernel_offset 0x00008000 --ramdisk_offset 0x01000000 \
  --tags_offset 0x00000100 --dtb_offset 0x01f00000 -o boot-experiment.img
```

## 怎么试

```powershell
fastboot boot boot-experiment.img
```

- 亮屏出现 UniXNU 菜单 → **固件在 PGP110 上可用**，后面可以换 HakiOS 的固件
- 黑屏但 fastboot 返回 OKAY → 固件起了但显示不对，需要调 DSI
- 直接报错/重启 → 固件与这台板子不兼容（内存映射或 BootShim 地址）

无论哪种，`fastboot reboot` 就回 Android，不写盘。
