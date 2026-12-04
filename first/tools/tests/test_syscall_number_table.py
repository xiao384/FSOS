"""A06 编号一致性守护：解析 linux_socket_handled 的 case 表，验证编号合法且无重复。

背景：审计确认 epoll 曾用 293（双编号），已改为 232/233。本测试防止编号表回归。
"""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


class TestSyscallNumberTable(unittest.TestCase):

    def _handled_block(self):
        text = (ROOT / "kernel/core/linux_socket.c").read_text(encoding="utf-8")
        start = text.index("int linux_socket_handled")
        end = text.index("\n}", start)
        return text[start:end]

    def test_handled_case_numbers_valid_and_unique(self):
        block = self._handled_block()
        nums = [int(n) for n in re.findall(r"case\s+(\d+)", block)]
        self.assertGreater(len(nums), 0, "未解析到任何 handled 编号")
        self.assertEqual(len(nums), len(set(nums)), "handled case 编号不得重复")
        for n in nums:
            self.assertTrue(1 <= n <= 512, f"编号 {n} 越界")

    def test_epoll_uses_232_233_not_293(self):
        block = self._handled_block()
        nums = [int(n) for n in re.findall(r"case\s+(\d+)", block)]
        self.assertIn(232, nums, "epoll_wait 编号应为 232")
        self.assertIn(233, nums, "epoll_ctl 编号应为 233")
        self.assertNotIn(293, nums, "不得恢复 293 旧编号")

    def test_socketpair_and_basic_groups_present(self):
        block = self._handled_block()
        nums = [int(n) for n in re.findall(r"case\s+(\d+)", block)]
        for required in (41, 42, 53, 288, 291):
            self.assertIn(required, nums, f"缺少必要编号 {required}")


if __name__ == "__main__":
    unittest.main()