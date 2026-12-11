#!/system/bin/sh
# 在手机上以 root 运行，采集 PGP110 的 GPU / Wi-Fi 固件到 /sdcard，供打包进根镜像。
# 用法（Termux 或 adb shell）：
#   su -c 'sh /sdcard/Download/DSH-Go/collect-firmware.sh'
set -u
OUT=/sdcard/Download/DSH-Go/fw/pgp110/fw
mkdir -p "$OUT"

pick() {  # pick 源目录 目标名 通配符...
  src=$1; shift
  for pat in "$@"; do
    for f in $src/$pat; do
      [ -f "$f" ] || continue
      cp -f "$f" "$OUT/" 2>/dev/null && echo "copy $f"
    done
  done
}

# GPU：Adreno 730 的 SQE / GMU / ZAP 固件
pick /vendor/firmware 'a730_sqe.fw' 'a730_gmu.bin' 'a730_zap.mbn' 'a730_zap.mdt'
pick /vendor/firmware 'a740*' 'a660*'

# Wi-Fi：WCN685x 系列（amss / m3 / bdwlan / bdf）
pick /vendor/firmware_mnt/image 'amss.bin' 'm3.bin' 'bdwlan*' 'bdf*'
pick /vendor/firmware 'wcn6855*' 'wcn685x*' 'bdwlan*'

# 用户态网络配置（可选）：SSID 与密码，换行分隔
echo "== 采集结果 =="
ls -l "$OUT"
