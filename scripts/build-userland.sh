#!/usr/bin/env bash
# 从 IPSW 构建 iOS 26 的用户态镜像（root/system），用于进 SpringBoard。
# 在 hackios 内核检出目录里运行；需要 ~60 GB 磁盘。
#   IPSW=/path/Restore.ipsw bash build-userland.sh
set -euo pipefail
IPSW=${IPSW:?需要 IPSW=/路径/Restore.ipsw}
HERE=$(pwd)
OUT=${OUT:-$HERE/darwin26}
export DARWIN_SDK=${DARWIN_SDK:-}
export KERNEL_ROOT=$HERE
export IOS="$OUT"

log() { echo "==> $*"; }

log "解包 IPSW（rootfs / cryptex / dyld / DeviceTree）"
darwin/tools/unpack.sh "$IPSW" "$OUT"

log "编译 pacstrip 并处理 dyld 共享缓存"
mkdir -p "$OUT/dyld-strip"
cc -O2 -o arch/arm64/tools/pacstrip arch/arm64/tools/pacstrip.c -lcrypto
arch/arm64/tools/pacstrip cache "$OUT/dyld-strip" "$OUT"/dyld/dyld_shared_cache_arm64e* || true
python3 darwin/tools/fips26.py "$OUT/dyld-strip" || true

log "注入 HakiOS 的用户态库（arm64e）"
( cd darwin/userland && ./inj26.sh )

log "构建 root 镜像与 launchd 作业"
( cd darwin/userland && bash ./root26-darwin.sh )

log "裁掉大字号 emoji 字体（system 镜像要压到 4 GiB 以下）"
rm -f "$OUT"/image-tree-prune/System/Library/Fonts/CoreAddition/AppleColorEmoji-96px.ttc \
      "$OUT"/image-tree-prune/System/Library/Fonts/CoreAddition/AppleColorEmoji-64px.ttc 2>/dev/null || true

log "构建 system 镜像"
LAUNCHDAEMONS="$OUT/jobs26" WORK="$OUT/image-tree-prune" \
  python3 darwin/tools/mkimage26.py --prune "$OUT/system26-prune.apfs"

log "完成："
ls -lh "$OUT"/*.apfs "$OUT/dyld-strip" 2>/dev/null || true
