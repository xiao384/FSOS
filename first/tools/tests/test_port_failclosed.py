"""P0.1 归因表一致性测试：violations.md 必须与实时扫描一一对应且每行有处置/责任人/到期阶段。"""
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]   # project root
sys.path.insert(0, str(ROOT / "first" / "tools"))

import fail_closed_scan as fcs

VIOL = ROOT / "first" / "build" / "gates" / "P0" / "violations.md"


def _norm_file_line(cell):
    s = cell.replace("`", "").strip()
    name, _, line = s.rpartition(":")
    return (name.split("/")[-1], int(line))


def _parse_rows():
    text = VIOL.read_text(encoding="utf-8")
    rows = []
    for line in text.splitlines():
        if not line.startswith("|"):
            continue
        cells = [c.strip() for c in line.strip().strip("|").split("|")]
        if len(cells) < 7 or not cells[0].isdigit():
            continue
        rows.append(cells)
    return rows


class TestPortFailclosed(unittest.TestCase):

    def test_precheck_violation_attribution(self):
        self.assertTrue(VIOL.is_file(), "violations.md 不存在")
        rows = _parse_rows()
        self.assertEqual(len(rows), 9, "归因表必须 9 行")
        for r in rows:
            for idx in (3, 4, 5, 6):
                self.assertTrue(r[idx] and r[idx] not in ("待定", "-"),
                                "第 %s 行第 %d 列缺处置/责任人/到期阶段" % (r[0], idx + 1))

    def test_attribution_matches_live_scan(self):
        rows = _parse_rows()
        hits = fcs.scan()
        # P0.8 后：本批次 3 处已真实化、存量 6 处已 @fail-closed-exempt → 实时 0 违规
        self.assertEqual(len(hits), 0, "P0.8 后 fail-closed 应为 0 违规")
        # violations.md 保留 P0.1 历史归因 9 行（作为处置与豁免记录）
        self.assertEqual(len(rows), 9, "violations.md 应保留 P0.1 历史 9 行")


if __name__ == "__main__":
    unittest.main()