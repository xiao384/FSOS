"""P1.3 bind/listen 完整治理静态守护。"""
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "kernel" / "core" / "linux_socket.c"


class TestPortBindGovernance(unittest.TestCase):

    def _text(self):
        return SRC.read_text(encoding="utf-8", errors="replace")

    def test_no_stub_bind_listen(self):
        text = self._text()
        self.assertNotIn("case 49: return 0", text, "bind 不得保留桩")
        self.assertNotIn("case 50: return 0", text, "listen 不得保留桩")

    def test_bind_calls_governance(self):
        text = self._text()
        self.assertIn("port_net_bind_check(", text, "bind 必须走 port_net_bind_check")
        self.assertIn("port_net_bind_commit(", text, "bind 必须走 port_net_bind_commit")
        self.assertIn("port_net_listen(", text, "listen 必须走 port_net_listen")

    def test_accept_still_eagain(self):
        text = self._text()
        self.assertIn("case 43: case 288: return (uint64_t)-11", text,
                      "accept/accept4 必须保持 -EAGAIN（数据面留 S7.1）")

    def test_bind_reuses_connect_byte_order(self):
        text = self._text()
        # 与 connect 同一解析规则：addr[2]<<8 | addr[3]
        self.assertIn("(int)addr[2] << 8", text)
        self.assertIn("addr[4], addr[5], addr[6], addr[7]", text)


if __name__ == "__main__":
    unittest.main()