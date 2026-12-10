#!/usr/bin/env python3
"""从 IPSW 里只取 DeviceTree（HTTP Range，不下载整个固件）。

用法: fetch-devicetree.py --ipsw URL --out DeviceTree.bin [--match DeviceTree.]
"""
import argparse, struct, sys, zlib, urllib.request

UA = {"User-Agent": "Mozilla/5.0"}

def head_size(url):
    req = urllib.request.Request(url, method="HEAD", headers=UA)
    with urllib.request.urlopen(req, timeout=30) as r:
        return int(r.headers["Content-Length"])

def get_range(url, start, end):
    req = urllib.request.Request(url, headers={**UA, "Range": f"bytes={start}-{end}"})
    with urllib.request.urlopen(req, timeout=60) as r:
        return r.read()

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--ipsw", required=True)
    ap.add_argument("--out", default="DeviceTree.im4p")
    ap.add_argument("--match", default="Firmware/all_flash/DeviceTree.")
    a = ap.parse_args()

    size = head_size(a.ipsw)
    tail_len = min(size, 1 << 18)
    tail = get_range(a.ipsw, size - tail_len, size - 1)
    pos = tail.rfind(b"PK\x05\x06")
    if pos < 0:
        sys.exit("找不到 zip 目录结尾")
    eocd = tail[pos:pos + 22]
    cd_size, cd_off = struct.unpack("<II", eocd[12:20])
    if cd_off == 0xFFFFFFFF or cd_size == 0xFFFFFFFF:
        loc = tail.rfind(b"PK\x06\x07")
        if loc < 0:
            sys.exit("zip64 定位器缺失")
        z64_off, = struct.unpack("<Q", tail[loc+8:loc+16])
        z = get_range(a.ipsw, z64_off, z64_off + 55)
        if z[:4] != b"PK\x06\x06":
            sys.exit("zip64 记录无效")
        cd_size, cd_off = struct.unpack("<QQ", z[40:56])
    cd = get_range(a.ipsw, cd_off, cd_off + cd_size - 1)

    i, found = 0, None
    while i + 46 <= len(cd) and cd[i:i+4] == b"PK\x01\x02":
        method, = struct.unpack("<H", cd[i+10:i+12])
        csize, usize = struct.unpack("<II", cd[i+20:i+28])
        nlen, elen, clen = struct.unpack("<HHH", cd[i+28:i+34])
        lho, = struct.unpack("<I", cd[i+42:i+46])
        extra = cd[i+46+nlen:i+46+nlen+elen]
        name = cd[i+46:i+46+nlen].decode("utf-8", "replace")
        if lho == 0xFFFFFFFF:
            e, j = extra, 0
            while j + 4 <= len(e):
                tag, ln = struct.unpack("<HH", e[j:j+4])
                if tag == 0x0001:
                    k2 = j + 4
                    if usize == 0xFFFFFFFF: k2 += 8
                    if csize == 0xFFFFFFFF: k2 += 8
                    lho, = struct.unpack("<Q", e[k2:k2+8])
                    break
                j += 4 + ln
        if a.match in name and name.endswith(".im4p"):
            found = (name, method, csize, lho)
            break
        i += 46 + nlen + elen + clen
    if not found:
        sys.exit(f"IPSW 里没有匹配 {a.match} 的 im4p")

    name, method, csize, lho = found
    print(f"找到 {name} ({csize} bytes, method={method})")
    hdr = get_range(a.ipsw, lho, lho + 29)
    nlen, elen = struct.unpack("<HH", hdr[26:30])
    data = get_range(a.ipsw, lho + 30 + nlen + elen, lho + 30 + nlen + elen + csize - 1)
    raw = zlib.decompress(data, -15) if method == 8 else data

    open(a.out, "wb").write(raw)
    print(f"写出 {a.out}: {len(raw)} bytes（IM4P，含身份所需的设备树）")

if __name__ == "__main__":
    main()
