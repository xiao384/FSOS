#!/usr/bin/env python3
# fetch_busybox.py - 获取静态链接的 x86-64 busybox (阶段6 用)。
# 优先 Debian pool 的 busybox-static_*_amd64.deb, 回退 Alpine busybox-static apk。
# 输出: tools/vendor/busybox.x86_64 (并校验为静态 ELF64)
import os, re, sys, lzma, tarfile, io, struct, urllib.request, socket

HERE = os.path.dirname(os.path.abspath(__file__))
OUTDIR = os.path.join(HERE, "vendor")
OUT = os.path.join(OUTDIR, "busybox.x86_64")
socket.setdefaulttimeout(30)


def fetch(url, limit=None):
    req = urllib.request.Request(url, headers={"User-Agent": "fetch-busybox/1.0"})
    with urllib.request.urlopen(req) as r:
        data = r.read() if limit is None else r.read(limit)
    return data


def elf_check(data):
    if len(data) < 64 or data[:4] != b"\x7fELF":
        return "not-elf"
    if data[4] != 2:
        return "not-64bit"
    machine = struct.unpack_from("<H", data, 18)[0]
    if machine != 0x3E:
        return "not-x86_64"
    # 静态: 无 PT_INTERP
    e_phoff = struct.unpack_from("<Q", data, 32)[0]
    e_phentsize = struct.unpack_from("<H", data, 54)[0]
    e_phnum = struct.unpack_from("<H", data, 56)[0]
    for i in range(e_phnum):
        off = e_phoff + i * e_phentsize
        if off + 4 > len(data):
            break
        if struct.unpack_from("<I", data, off)[0] == 3:   # PT_INTERP
            return "dynamic(has-INTERP)"
    return None


def from_debian():
    base = "https://deb.debian.org/debian/pool/main/b/busybox/"
    html = fetch(base).decode("utf-8", "ignore")
    cands = sorted(set(re.findall(r'busybox-static_[\w.+~:-]+_amd64\.deb', html)))
    if not cands:
        raise RuntimeError("no busybox-static deb in listing")
    # 选版本号最大的
    cands.sort(key=lambda s: [int(x) for x in re.findall(r'\d+', s)] or [0])
    url = base + cands[-1]
    print("[debian] downloading", url)
    deb = fetch(url)
    print("[debian] .deb", len(deb), "bytes")
    # ar 归档: "!<arch>\n" + 60 字节头
    if deb[:8] != b"!<arch>\n":
        raise RuntimeError("not an ar archive")
    off = 8
    members = {}
    while off + 60 <= len(deb):
        hdr = deb[off:off+60]
        name = hdr[0:16].decode("ascii", "ignore").strip().rstrip("/")
        size = int(hdr[48:58].decode("ascii", "ignore").strip() or "0")
        body = deb[off+60:off+60+size]
        members[name] = body
        off += 60 + size + (size & 1)
    data_name = [n for n in members if n.startswith("data.tar")][0]
    blob = members[data_name]
    print("[debian] payload", data_name, len(blob), "bytes")
    if data_name.endswith(".xz"):
        blob = lzma.decompress(blob)
    elif data_name.endswith(".gz"):
        import gzip
        blob = gzip.decompress(blob)
    elif data_name.endswith(".zst"):
        import zstandard
        blob = zstandard.ZstdDecompressor().decompress(blob)
    tf = tarfile.open(fileobj=io.BytesIO(blob))
    for m in tf.getmembers():
        if m.isfile() and m.name.endswith("bin/busybox"):
            return tf.extractfile(m).read()
    raise RuntimeError("bin/busybox not found in data.tar")


def from_alpine():
    base = "https://dl-cdn.alpinelinux.org/alpine/latest-stable/main/x86_64/"
    html = fetch(base).decode("utf-8", "ignore")
    cands = sorted(set(re.findall(r'busybox-static-[\d.]+-r\d+\.apk', html)))
    if not cands:
        raise RuntimeError("no busybox-static apk in listing")
    cands.sort(key=lambda s: [int(x) for x in re.findall(r'\d+', s)] or [0])
    url = base + cands[-1]
    print("[alpine] downloading", url)
    raw = fetch(url)
    print("[alpine] .apk", len(raw), "bytes")
    # apk v2: 多个 gzip 流拼接 (signature / control.tar.gz / data.tar.gz)
    import zlib
    members = []
    data = raw
    while data:
        d = zlib.decompressobj(16 + zlib.MAX_WBITS)
        out = d.decompress(data)
        if out:
            members.append(out)
        nxt = d.unused_data
        if nxt == data:
            break
        data = nxt
    print("[alpine] decompressed members:", [len(m) for m in members])
    names = []
    for m in members:
        try:
            tf = tarfile.open(fileobj=io.BytesIO(m))
        except Exception:
            continue
        for e in tf.getmembers():
            names.append(e.name)
            if e.isfile() and "busybox" in e.name and ".static" in e.name:
                return tf.extractfile(e).read()
    for m in members:
        try:
            tf = tarfile.open(fileobj=io.BytesIO(m))
        except Exception:
            continue
        for e in tf.getmembers():
            if e.isfile() and e.name.endswith("busybox"):
                return tf.extractfile(e).read()
    raise RuntimeError("busybox payload not found; members=" + ",".join(names[:20]))


def main():
    os.makedirs(OUTDIR, exist_ok=True)
    which = sys.argv[1] if len(sys.argv) > 1 else ""
    srcs = {"debian": [from_debian], "alpine": [from_alpine]}.get(
        which, [from_debian, from_alpine])
    data = None
    for fn in srcs:
        try:
            data = fn()
            break
        except Exception as e:
            print("[warn]", fn.__name__, "failed:", type(e).__name__, str(e)[:120])
    if not data:
        print("[error] 无法获取 busybox (网络/CDN 不可达)")
        return 1
    etype = struct.unpack_from("<H", data, 16)[0]
    print("[info] e_type=%d (2=ET_EXEC 非PIE, 3=ET_DYN PIE), entry=0x%x, %d bytes"
          % (etype, struct.unpack_from("<Q", data, 24)[0], len(data)))
    bad = elf_check(data)
    if bad:
        print("[error] 下载内容不是静态 x86-64 ELF:", bad)
        return 2
    out = OUT if (etype == 3 or which != "alpine") else os.path.join(
        OUTDIR, "busybox_alpine.x86_64")
    with open(out, "wb") as f:
        f.write(data)
    print("[ok] wrote %s (%d bytes, %.2f MB)" % (out, len(data), len(data) / 1048576.0))
    return 0


if __name__ == "__main__":
    sys.exit(main())
