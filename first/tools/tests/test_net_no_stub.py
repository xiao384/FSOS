#!/usr/bin/env python3
"""test_net_no_stub.py - K0-T11 网络回退约束（KRN-NET-01，回归约束非新能力）

只做静态约束：
  - listen 分支不得在真实副作用（port_net_listen / s->listening）之前"无副作用 return 0"
  - accept/accept4 返回 -EAGAIN（-11）属登记现状（owner FR-NET-01）
  - test_network_stack.py 作为链路/ARP/IPv4/ICMP/DHCP/DNS 回归，本批次不改其文件
"""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
SOCKET = ROOT / "kernel/core/linux_socket.c"
NET_STACK = ROOT / "tools/tests/test_network_stack.py"


class NetNoStubTests(unittest.TestCase):

    def setUp(self):
        self.src = SOCKET.read_text(encoding="utf-8")

    def listen_block(self):
        start = self.src.index("case 50: {  // listen")
        end = self.src.index("case 43:", start)
        return self.src[start:end]

    def test_listen_has_real_side_effect(self):
        block = self.listen_block()
        self.assertIn("port_net_listen", block)
        self.assertIn("s->listening = 1", block)
        success = block.index("return 0;")
        self.assertLess(block.index("port_net_listen"), success)
        self.assertLess(block.index("s->listening = 1"), success)
        self.assertEqual(block.count("return 0;"), 1)

    def test_no_placeholder_success_before_port_net_listen(self):
        block = self.listen_block()
        before = block[:block.index("port_net_listen")]
        self.assertNotIn("return 0;", before)

    def test_accept_returns_eagain_registered(self):
        self.assertRegex(self.src,
                         r"case 43:\s*case 288:\s*return \(uint64_t\)-11;")
        self.assertIn("FR-NET-01", self.src)

    def test_network_stack_regression_untouched(self):
        self.assertTrue(NET_STACK.is_file())
        text = NET_STACK.read_text(encoding="utf-8")
        self.assertIn("class ", text)
        self.assertNotIn("K0-T11", text)


if __name__ == "__main__":
    unittest.main()