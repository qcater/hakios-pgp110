#!/usr/bin/env bash
# 把 XnupBoot 模块合进固件树，并把平台 DSC/FDF 的启动项换成它。
# 用法: patch-xnupboot.sh <uefi 树目录> <设备仓目录>
set -euo pipefail
UEVI=${1:?用法: patch-xnupboot.sh <uefi 目录> <设备仓>}
DEVICE=${2:?}
HERE=$(cd "$(dirname "$0")/.." && pwd)

# 1. 模块本体放进 uefi 树
rm -rf "$UEVI/Platforms/Xiaomi/XnupBootPkg"
cp -a "$HERE/uefi-module/XnupBootPkg" "$UEVI/Platforms/Xiaomi/XnupBootPkg"

# 2. 平台 DSC/FDF：这里才是实际参与编译的（build-firmware.sh 会把 device 的 pgp110Pkg 原样复制过去）
PKG="$DEVICE/platform-firmware/pgp110Pkg"
[ -d "$PKG" ] || { echo "找不到 $PKG"; exit 1; }
sed -i 's|UniXNUPkg/Application/UniXNU/UniXNU.inf|XnupBootPkg/Application/XnupBoot/XnupBoot.inf|' \
    "$PKG/pgp110.dsc" "$PKG/pgp110.fdf"

# 3. 启动注册用的 PCD 指向我们的 GUID（默认值在 UniXNUPkg.dec）
DEC="$UEVI/Platforms/Xiaomi/UniXNUPkg/UniXNUPkg.dec"
sed -i 's|9B665204-A133-47A2-9396-9E2B370A4E25|4A7D1C33-8F62-4B0E-A5D9-2C7E6F1B903D|' "$DEC"

grep -n 'XnupBoot' "$PKG/pgp110.dsc" "$PKG/pgp110.fdf"
grep -n '4A7D1C33' "$DEC"
