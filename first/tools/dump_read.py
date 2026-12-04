#!/usr/bin/env python3
"""dump_read.py - 解析启动串口里的 [dump] 摘要（K4-T1, serial-only）。"""
import argparse
import re
import sys


def parse(path):
    with open(path, "r", encoding="utf-8", errors="replace") as stream:
        text = stream.read()
    matches = re.findall(r"\[dump\] ([^\r\n]+)", text)
    if not matches:
        print("no [dump] line in %s" % path)
        return 1
    for line in matches:
        print("dump:", line)
        if "corrupt" in line:
            print("state: corrupt (original bytes preserved)")
            continue
        if "none" in line:
            print("state: none (no panic this boot)")
            continue
        fields = dict(re.findall(r"(\w+)=([^\s]+)", line))
        for key in ("magic", "ver", "crc", "path", "reason", "vector",
                    "rip", "rsp", "cr2", "logs"):
            if key in fields:
                print("%-8s %s" % (key, fields[key]))
    return 0


def main():
    ap = argparse.ArgumentParser(description="parse FSOS panic dump summary")
    ap.add_argument("serial_log")
    args = ap.parse_args()
    return parse(args.serial_log)


if __name__ == "__main__":
    raise SystemExit(main())