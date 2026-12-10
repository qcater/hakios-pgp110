#!/usr/bin/env bash
# 把 XnupBoot 模块合进 uefi-mondrian 的树：替换 UniXNU 启动项，PCD 指向我们的 GUID。
set -euo pipefail
UEVI=${1:?用法: patch-xnupboot.sh <uefi-mondrian 目录>}
HERE=$(cd "$(dirname "$0")/.." && pwd)

rm -rf "$UEVI/Platforms/Xiaomi/XnupBootPkg"
cp -a "$HERE/uefi-module/XnupBootPkg" "$UEVI/Platforms/Xiaomi/XnupBootPkg"

DSC="$UEVI/Platforms/Xiaomi/mondrianPkg/mondrian.dsc"
FDF="$UEVI/Platforms/Xiaomi/mondrianPkg/mondrian.fdf"
DEC="$UEVI/Platforms/Xiaomi/UniXNUPkg/UniXNUPkg.dec"

sed -i 's|UniXNUPkg/Application/UniXNU/UniXNU.inf|XnupBootPkg/Application/XnupBoot/XnupBoot.inf|' "$DSC" "$FDF"
sed -i 's|9B665204-A133-47A2-9396-9E2B370A4E25|4A7D1C33-8F62-4B0E-A5D9-2C7E6F1B903D|' "$DEC" "$DSC" "$FDF"

grep -n 'XnupBoot' "$DSC" "$FDF" | head -4
grep -n '4A7D1C33' "$DEC" | head -2
