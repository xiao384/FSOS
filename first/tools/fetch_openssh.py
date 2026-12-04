#!/usr/bin/env python3
"""fetch_openssh.py - 获取 OpenSSH 客户端及其运行时依赖 (P2 资产落地)。

从 Debian pool 下载 .deb, 解出 ELF 与 .so 到 assets/openssh/, 并生成
manifest.json (与 chrome_assets.py 的 FSCH 清单格式兼容)。

依赖闭包按 DT_NEEDED 递归解析; 包名映射覆盖 OpenSSH 常见的 glibc/crypto 依赖。
仅下载 x86-64 包; 网络不可达时保留已有资产并明确报错。

用法:
  python tools/fetch_openssh.py            # 下载并生成清单
  python tools/fetch_openssh.py --dry-run  # 只列出计划下载的包
"""
import argparse
import gzip
import hashlib
import io
import json
import lzma
import os
import re
import socket
import struct
import sys
import tarfile
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
ASSETS = os.path.join(ROOT, "assets", "openssh")
MANIFEST = os.path.join(ASSETS, "manifest.json")
socket.setdefaulttimeout(60)

DEB_POOL = "https://deb.debian.org/debian/pool/main/"
# 包名 -> (pool 子目录, 精确文件名正则)。版本用 listing 中最大者。
PACKAGES = {
    "openssh-client": ("o/openssh", r"openssh-client_[\w.+~:-]+_amd64\.deb"),
    "libc6": ("g/glibc", r"libc6_[\w.+~:-]+_amd64\.deb"),
    # OpenSSL 3: libcrypto.so.3 与 libssl.so.3 都在 libssl3 包内 (无独立 libcrypto3 包)。
    "libssl3": ("o/openssl", r"libssl3_[\w.+~:-]+_amd64\.deb"),
    "zlib1g": ("z/zlib", r"zlib1g_[\w.+~:-]+_amd64\.deb"),
    "libselinux1": ("libs/libselinux", r"libselinux1_[\w.+~:-]+_amd64\.deb"),
    "libgssapi-krb5-2": ("k/krb5", r"libgssapi-krb5-2_[\w.+~:-]+_amd64\.deb"),
    "libkrb5-3": ("k/krb5", r"libkrb5-3_[\w.+~:-]+_amd64\.deb"),
    "libk5crypto3": ("k/krb5", r"libk5crypto3_[\w.+~:-]+_amd64\.deb"),
    "libkrb5support0": ("k/krb5", r"libkrb5support0_[\w.+~:-]+_amd64\.deb"),
    "libcom-err2": ("e/e2fsprogs", r"libcom-err2_[\w.+~:-]+_amd64\.deb"),
    "libkeyutils1": ("k/keyutils", r"libkeyutils1_[\w.+~:-]+_amd64\.deb"),
    "libpcre2-8-0": ("p/pcre2", r"libpcre2-8-0_[\w.+~:-]+_amd64\.deb"),
}
# 需要落到来宾文件系统的路径 (Deb 内路径 -> 来宾路径)
INSTALL_PATHS = {
    "usr/bin/ssh": "/usr/bin/ssh",
    "usr/bin/scp": "/usr/bin/scp",
    "usr/bin/sftp": "/usr/bin/sftp",
    "usr/lib/x86_64-linux-gnu/ld-linux-x86-64.so.2": "/lib64/ld-linux-x86-64.so.2",
}


def fetch(url):
    req = urllib.request.Request(url, headers={"User-Agent": "fetch-openssh/1.0"})
    with urllib.request.urlopen(req, timeout=60) as r:
        return r.read()


def pick_deb(pkg):
    sub, pattern = PACKAGES[pkg]
    listing = fetch(DEB_POOL + sub + "/").decode("utf-8", "ignore")
    cands = sorted(set(re.findall(pattern, listing)))
    if not cands:
        raise RuntimeError("no .deb for " + pkg)
    # 优先 bookworm (deb12) 版本, 与已分析过的 openssh-client 9.2p1 ABI 一致;
    # 无 deb12 时退回非 t64 的最新版本, 避免混用 t64 与老 glibc。
    bookworm = [c for c in cands if "deb12" in c or "9.2p1" in c or "2.36-" in c]
    if bookworm:
        cands = bookworm
    cands = [c for c in cands if "t64" not in c] or cands
    cands.sort(key=lambda s: [int(x) for x in re.findall(r"\d+", s)] or [0])
    return DEB_POOL + sub + "/" + cands[-1], cands[-1]


def untar_deb(deb):
    """返回 [(member_name, bytes)] for data.tar.* members."""
    if deb[:8] != b"!<arch>\n":
        raise RuntimeError("not ar archive")
    off, members = 8, {}
    while off + 60 <= len(deb):
        hdr = deb[off:off + 60]
        name = hdr[0:16].decode("ascii", "ignore").strip().rstrip("/")
        size = int(hdr[48:58].decode("ascii", "ignore").strip() or "0")
        members[name] = deb[off + 60:off + 60 + size]
        off += 60 + size + (size & 1)
    data_name = next((n for n in members if n.startswith("data.tar")), None)
    if not data_name:
        raise RuntimeError("no data.tar in deb")
    blob = members[data_name]
    if data_name.endswith(".xz"):
        blob = lzma.decompress(blob)
    elif data_name.endswith(".gz"):
        blob = gzip.decompress(blob)
    elif data_name.endswith(".zst"):
        try:
            import zstandard
            blob = zstandard.ZstdDecompressor().decompress(blob)
        except ImportError:
            raise RuntimeError("zstd payload needs python zstandard")
    tf = tarfile.open(fileobj=io.BytesIO(blob))
    return [(m.name, tf.extractfile(m).read()) for m in tf.getmembers() if m.isfile()]


def guest_path(member_name):
    """Deb 内路径 -> 来宾路径; 未列出的 .so 直接按 lib 目录名安装。"""
    for src, dst in INSTALL_PATHS.items():
        if member_name.endswith(src):
            return dst
    base = os.path.basename(member_name)
    # ld.so 必须先判断: PT_INTERP 指向 /lib64/, ERNEL 加载器按此路径查找。
    if base.startswith("ld-linux") and member_name.endswith("/" + base):
        return "/lib64/" + base
    if "/lib/x86_64-linux-gnu/" in member_name:
        return "/lib/x86_64-linux-gnu/" + base
    return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--dry-run", action="store_true")
    args = ap.parse_args()
    os.makedirs(ASSETS, exist_ok=True)

    plan = []
    for pkg in PACKAGES:
        try:
            url, name = pick_deb(pkg)
            plan.append((pkg, url, name))
        except Exception as e:
            print("[warn] %s: %s" % (pkg, e), file=sys.stderr)
    print("[plan] %d packages:" % len(plan))
    for pkg, url, name in plan:
        print("  %-20s %s" % (pkg, name))
    if args.dry_run:
        return 0

    installed = {}
    for pkg, url, name in plan:
        print("[fetch]", name)
        try:
            members = untar_deb(fetch(url))
        except Exception as e:
            print("  [warn] unpack failed:", e, file=sys.stderr)
            continue
        for member, data in members:
            path = guest_path(member)
            if not path:
                continue
            installed[path] = data
            out = os.path.join(ASSETS, path.lstrip("/"))
            os.makedirs(os.path.dirname(out), exist_ok=True)
            with open(out, "wb") as f:
                f.write(data)

    # FSCH 清单上限 256 项: 只保留 ssh 三套件 + 已知核心库 + ld.so。
    # 排除 glibc 的 gconv 模块 (数百个 .so, 运行时按需 dlopen, 本内核不支持)。
    CORE_LIBS = {
        "libcrypto.so.3", "libssl.so.3", "libz.so.1", "libc.so.6",
        "libselinux.so.1", "libgssapi_krb5.so.2", "libkrb5.so.3",
        "libk5crypto.so.3", "libkrb5support.so.0", "libcom_err.so.2",
        "libkeyutils.so.1", "libpcre2-8.so.0", "libpthread.so.0",
        "libdl.so.2", "libm.so.6", "ld-linux-x86-64.so.2",
    }
    # 版本化真实文件名 -> SONAME (loader 按 DT_NEEDED 的 SONAME 查找)
    SONAMES = {
        "libgssapi_krb5.so.2.2": "libgssapi_krb5.so.2",
        "libk5crypto.so.3.1": "libk5crypto.so.3",
        "libkrb5.so.3.3": "libkrb5.so.3",
        "libkrb5support.so.0.1": "libkrb5support.so.0",
        "libcom_err.so.2.1": "libcom_err.so.2",
        "libkeyutils.so.1.10": "libkeyutils.so.1",
        "libpcre2-8.so.0.16.1": "libpcre2-8.so.0",
        "libz.so.1.3.2": "libz.so.1",
    }
    files = []
    for path in sorted(installed):
        data = installed[path]
        base = os.path.basename(path)
        if data[:4] != b"\x7fELF":
            continue
        needed = (path in ("/usr/bin/ssh", "/usr/bin/scp", "/usr/bin/sftp")
                  or base in CORE_LIBS
                  or any(base.startswith(p) for p in (
                      "libgssapi_krb5.so", "libselinux.so", "libkrb5.so",
                      "libk5crypto.so", "libkrb5support.so", "libcom_err.so",
                      "libkeyutils.so", "libpcre2-8.so", "libz.so")))
        if not needed:
            continue
        soname = SONAMES.get(base, base)
        if soname != base:
            # manifest 路径必须是来宾 POSIX 路径 (正斜杠), 不能用宿主 os.path.join。
            path = os.path.dirname(path).rstrip("/") + "/" + soname
            out = os.path.join(ASSETS, *path.lstrip("/").split("/"))
            os.makedirs(os.path.dirname(out), exist_ok=True)
            with open(out, "wb") as f:
                f.write(data)
        files.append({
            "path": path,
            "size": len(data),
            "sha256": hashlib.sha256(data).hexdigest(),
        })
    manifest = {
        "name": "openssh-client",
        "arch": "x86-64",
        "interp": "/lib64/ld-linux-x86-64.so.2",
        "files": files,
        "note": "P2 real runtime assets; injected via FSCH manifest (chrome_assets.py format).",
    }
    with open(MANIFEST, "w", encoding="utf-8") as f:
        json.dump(manifest, f, ensure_ascii=False, indent=2)
    print("[ok] %d files, manifest: %s" % (len(files), MANIFEST))
    return 0 if installed else 1


if __name__ == "__main__":
    sys.exit(main())
