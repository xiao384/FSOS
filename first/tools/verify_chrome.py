#!/usr/bin/env python3
"""verify_chrome.py - Chrome 降级验证脚本

在目标环境断言: 启动 Chrome -> 检测能力缺失 -> 提示原因 -> 打开原生浏览器,
且不产生伪造 Chrome 界面 (spec 5.4.3, 5.5.1)。

P0 阶段能力位全 0, 预期 chrome_open -> CHROME_DEGRADED + browser_open。
"""
import subprocess
import sys
import os

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def main():
    test_dir = os.path.join(ROOT, "tools", "tests")
    result = subprocess.run(
        [sys.executable, "-m", "unittest", "test_chrome_runtime", "-v"],
        cwd=test_dir, capture_output=True, text=True
    )
    print(result.stdout)
    if result.stderr:
        print(result.stderr, file=sys.stderr)
    if result.returncode != 0:
        print("[verify_chrome] FAIL: test_chrome_runtime 未通过")
        sys.exit(1)

    build = subprocess.run(
        [sys.executable, os.path.join(ROOT, "tools", "fsos.py"), "build"],
        cwd=ROOT, capture_output=True, text=True, encoding="utf-8", errors="replace"
    )
    if build.returncode != 0:
        print(build.stdout)
        print(build.stderr, file=sys.stderr)
        print("[verify_chrome] FAIL: 构建失败")
        sys.exit(1)

    verify = subprocess.run(
        [sys.executable, os.path.join(ROOT, "tools", "fsos.py"),
         "verify", "--timeout", "30", "--no-gdb"],
        cwd=ROOT, capture_output=True, text=True, encoding="utf-8", errors="replace"
    )
    print(verify.stdout)
    if verify.returncode != 0:
        print("[verify_chrome] FAIL: FSOS 启动验证失败")
        sys.exit(1)

    print("[verify_chrome] PASS: Chrome 降级路径正确, 不伪造运行成功")


if __name__ == "__main__":
    main()