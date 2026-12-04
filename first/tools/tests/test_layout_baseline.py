#!/usr/bin/env python3
"""test_layout_baseline.py - 640x480 窗口几何冻结快照探针 (display_ux_overhaul P0.1 / G-D4)

从生产代码 first/user/wm.c 抽取真实 wm_layout_init() 函数体执行 (不复制算法),
并抽取 first/user/theme.c 的 theme_get_metric() 与 first/user/shell.c 的
desktop_topbar_h(), 保证度量与真实运行时一致。

冻结产物: first/build/gates/P0/layout-640x480.baseline.json
后续 P2 布局改造必须用同一探针逐字节比对 640x480 结果 (误差 0 阻断)。

用法:
    python -m unittest test_layout_baseline -v     # 校验
    python test_layout_baseline.py --freeze        # 重新冻结快照
"""
import json
import pathlib
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
GATE_DIR = ROOT / "build" / "gates" / "P0"
FROZEN_PATH = GATE_DIR / "layout-640x480.baseline.json"

WM_SRC = (ROOT / "user" / "wm.c").read_text(encoding="utf-8")
THEME_SRC = (ROOT / "user" / "theme.c").read_text(encoding="utf-8")
SHELL_SRC = (ROOT / "user" / "shell.c").read_text(encoding="utf-8")

RESOLUTIONS = ((640, 480), (1024, 767), (1024, 769), (1920, 1080))
BUILTIN_COUNT = 13  # SYSGUI_FIRST_APP


def extract_function(source, signature):
    """按完整签名定位并抽取函数体 (含花括号), 不重写任何逻辑。"""
    start = source.index(signature)
    opening = source.index("{", start)
    depth, end = 1, opening + 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end]


def probe_source():
    wm_layout_init = extract_function(WM_SRC, "static void wm_layout_init(")
    layout_put_dec = extract_function(WM_SRC, "static void layout_put_dec(")
    theme_get_metric = extract_function(THEME_SRC, "int theme_get_metric(")
    topbar_h = extract_function(SHELL_SRC, "int desktop_topbar_h(void)")

    return r'''
#include <stdio.h>
#include "window.h"
#include "sysgui.h"

static int g_probe_w = 640;
static int g_probe_h = 480;

/* 供抽取的 theme_get_metric() 使用: 与真实 gfx_height() 语义一致 */
int gfx_height(void) { return g_probe_h; }

/* wm.c 顶部: #define SCREEN_W VGA_W; window.h: WM_TASKBAR_Y = SCREEN_H - WM_TASKBAR_H */
#undef WM_TASKBAR_Y
#define SCREEN_W g_probe_w
#define WM_TASKBAR_Y (g_probe_h - theme_get_metric(METRIC_TASKBAR_HEIGHT))

app_t g_app[NAPP];

/* P2.8: [layout] 日志符号桩 (只补符号, 不改被测逻辑) */
#define SYSLOG_INFO 6
static void syslog(int level, const char* fmt, ...) { (void)level; (void)fmt; }
void gfx_ser_putc(char c) { (void)c; }
void gfx_ser_str(const char* s) { (void)s; }

/* P2.1: 使用真实布局实现 (唯一来源), 不复制比例表到测试 */
#include "ui_layout.c"

''' + "\n/* UI 缩放桩: 布局基线固定 1x, 恒等映射 */\nstatic int scale_px(int px){return px;}\n\n" + theme_get_metric + "\n\n" + topbar_h + "\n\n" + layout_put_dec + "\n\n" + wm_layout_init + r'''

int main(void) {
    static const int res[][2] = {
        {640, 480}, {1024, 767}, {1024, 769}, {1920, 1080}
    };
    for (unsigned r = 0; r < sizeof(res) / sizeof(res[0]); r++) {
        g_probe_w = res[r][0];
        g_probe_h = res[r][1];
        for (int i = 0; i < NAPP; i++) g_app[i] = (app_t){0};
        wm_layout_init();
        for (int i = 0; i < SYSGUI_FIRST_APP; i++) {
            printf("%dx%d %d %d %d %d %d\n", g_probe_w, g_probe_h,
                   i, g_app[i].x, g_app[i].y, g_app[i].w, g_app[i].h);
        }
    }
    return 0;
}
'''


def run_probe():
    """编译并执行探针, 返回 {(w, h): [ {x, y, w, h}, ... ]}。"""
    gcc = shutil.which("gcc")
    if not gcc:
        raise unittest.SkipTest("native GCC required")
    with tempfile.TemporaryDirectory(prefix="fsos-layout-") as directory:
        path = pathlib.Path(directory)
        source = path / "probe.c"
        source.write_text(probe_source(), encoding="utf-8")
        binary = path / ("probe.exe" if shutil.which("cmd") else "probe")
        command = [gcc, "-std=c11", "-O1",
                   "-I", str(ROOT / "user"),
                   "-I", str(ROOT),
                   "-I", str(ROOT / "kernel" / "drivers"),
                   "-I", str(ROOT / "kernel" / "core"),
                   str(source), "-o", str(binary)]
        built = subprocess.run(command, capture_output=True, encoding="utf-8",
                               errors="replace")
        if built.returncode:
            raise AssertionError("probe build failed:\n" + built.stderr)
        run = subprocess.run([str(binary)], capture_output=True, encoding="utf-8",
                             errors="replace", timeout=20)
        if run.returncode:
            raise AssertionError("probe failed:\n" + run.stdout + run.stderr)

    table = {}
    for line in run.stdout.splitlines():
        parts = line.split()
        if len(parts) != 6:
            continue
        width, height = (int(v) for v in parts[0].split("x"))
        index, x, y, w, h = (int(v) for v in parts[1:])
        table.setdefault((width, height), []).append(
            {"index": index, "x": x, "y": y, "w": w, "h": h})
    return table


RING3_SOURCE = r'''
#include <stdio.h>
#include "ui_layout.h"
int main(void) {
    static const int res[][4] = {
        {640, 480, 414, 24}, {1024, 767, 701, 24},
        {1024, 769, 703, 24}, {1920, 1080, 1004, 28}
    };
    for (unsigned r = 0; r < sizeof(res) / sizeof(res[0]); r++) {
        ui_metrics_t m;
        ui_metrics_compute(res[r][0], res[r][2], res[r][3], &m);
        for (int slot = 0; slot < 4; slot++) {
            int x, y, cw, ch;
            wm_layout_ring3(&m, slot, 0, 0, 24 + 16, &x, &y, &cw, &ch);
            printf("%dx%d 0 %d %d %d %d %d\n", res[r][0], res[r][1],
                   slot, x, y, cw, ch);
        }
        int x, y, cw, ch;
        wm_layout_ring3(&m, 0, 320, 210, 24 + 16, &x, &y, &cw, &ch);
        printf("%dx%d 1 0 %d %d %d %d\n", res[r][0], res[r][1], x, y, cw, ch);
    }
    return 0;
}
'''


def run_ring3():
    """执行 ring3 默认/显式几何探针。"""
    gcc = shutil.which("gcc")
    if not gcc:
        raise unittest.SkipTest("native GCC required")
    with tempfile.TemporaryDirectory(prefix="fsos-ring3-") as directory:
        path = pathlib.Path(directory)
        source = path / "ring3.c"
        source.write_text(RING3_SOURCE, encoding="utf-8")
        binary = path / ("ring3.exe" if shutil.which("cmd") else "ring3")
        built = subprocess.run([gcc, "-std=c11", "-O1", "-I", str(ROOT / "user"),
                                str(source), str(ROOT / "user" / "ui_layout.c"),
                                "-o", str(binary)],
                               capture_output=True, encoding="utf-8",
                               errors="replace")
        if built.returncode:
            raise AssertionError("ring3 probe build failed:\n" + built.stderr)
        run = subprocess.run([str(binary)], capture_output=True, encoding="utf-8",
                             errors="replace", timeout=20)
        if run.returncode:
            raise AssertionError("ring3 probe failed:\n" + run.stdout + run.stderr)

    table = {}
    for line in run.stdout.splitlines():
        parts = line.split()
        if len(parts) != 7:
            continue
        width, height = (int(v) for v in parts[0].split("x"))
        kind, slot, x, y, cw, ch = (int(v) for v in parts[1:])
        table.setdefault((width, height), []).append(
            {"kind": kind, "slot": slot, "x": x, "y": y, "w": cw, "h": ch})
    return table


def git_commit():
    try:
        result = subprocess.run(["git", "rev-parse", "HEAD"], cwd=ROOT,
                                capture_output=True, encoding="utf-8",
                                errors="replace")
        return result.stdout.strip()
    except OSError:
        return "unknown"


def build_snapshot():
    probe = run_probe()
    windows = probe[(640, 480)]
    return {
        "schema": 1,
        "resolution": {"w": 640, "h": 480},
        "source": {
            "geometry": "user/wm.c::wm_layout_init (extracted)",
            "metrics": "user/theme.c::theme_get_metric (extracted)",
            "topbar": "user/shell.c::desktop_topbar_h (extracted)",
        },
        "generated_by": "python test_layout_baseline.py --freeze",
        "commit": git_commit(),
        "windows": windows,
    }


def freeze():
    GATE_DIR.mkdir(parents=True, exist_ok=True)
    snapshot = build_snapshot()
    FROZEN_PATH.write_text(
        json.dumps(snapshot, indent=2, ensure_ascii=False) + "\n",
        encoding="utf-8")
    return snapshot


class LayoutBaselineTests(unittest.TestCase):

    def test_snapshot_schema(self):
        self.assertTrue(FROZEN_PATH.exists(),
                        f"missing frozen snapshot: {FROZEN_PATH}")
        data = json.loads(FROZEN_PATH.read_text(encoding="utf-8"))
        self.assertEqual(data["schema"], 1)
        self.assertEqual(data["resolution"], {"w": 640, "h": 480})
        self.assertTrue(data["commit"])
        self.assertTrue(data["generated_by"])
        self.assertTrue(data["source"]["geometry"].startswith("user/wm.c"))
        windows = data["windows"]
        self.assertEqual(len(windows), BUILTIN_COUNT)
        self.assertEqual([w["index"] for w in windows], list(range(BUILTIN_COUNT)))
        for win in windows:
            self.assertEqual(set(win), {"index", "x", "y", "w", "h"})
            for key in ("index", "x", "y", "w", "h"):
                self.assertIsInstance(win[key], int)

    def test_640_baseline_matches_frozen(self):
        data = json.loads(FROZEN_PATH.read_text(encoding="utf-8"))
        actual = run_probe()[(640, 480)]
        self.assertEqual(actual, data["windows"],
                         "640x480 geometry drifted from frozen baseline")

    def test_snapshot_is_deterministic(self):
        first = run_probe()
        second = run_probe()
        self.assertEqual(first, second, "probe output is not deterministic")
        for resolution in RESOLUTIONS:
            self.assertIn(resolution, first)
            self.assertEqual(len(first[resolution]), BUILTIN_COUNT)

    def test_640_identity_zero_error(self):
        data = json.loads(FROZEN_PATH.read_text(encoding="utf-8"))
        self.assertEqual(run_probe()[(640, 480)], data["windows"])

    def test_1024x767_and_769_within_2px(self):
        probe = run_probe()
        a, b = probe[(1024, 767)], probe[(1024, 769)]
        for wa, wb in zip(a, b):
            self.assertLessEqual(abs(wa["w"] - wb["w"]), 2, f"slot {wa['index']} w")
            self.assertLessEqual(abs(wa["h"] - wb["h"]), 2, f"slot {wa['index']} h")

    def test_1920_within_workarea(self):
        windows = run_probe()[(1920, 1080)]
        for win in windows:
            self.assertGreaterEqual(win["x"], 16, f"slot {win['index']} left")
            self.assertGreaterEqual(win["y"], 28 + 8, f"slot {win['index']} top")
            self.assertLessEqual(win["x"] + win["w"], 1920 - 16,
                                 f"slot {win['index']} right")
            self.assertLessEqual(win["y"] + win["h"], 1004 - 10,
                                 f"slot {win['index']} bottom")

    def test_repeat_layout_idempotent(self):
        body = extract_function(WM_SRC, "static void wm_layout_init(")
        self.assertNotRegex(body, r"=\s*g_app\[i\]\.(x|y|w|h)\b",
                            "layout must not read previous geometry")
        self.assertIn("wm_layout_window", body)
        self.assertIn("ui_metrics_compute", body)

    def test_no_threshold_branches(self):
        texts = (WM_SRC, (ROOT / "user/ui_layout.c").read_text(encoding="utf-8"))
        for text in texts:
            self.assertNotRegex(text, r">=\s*1200")
            self.assertNotRegex(text, r">=\s*800\b")
            self.assertNotRegex(text, r"<\s*600\b")
            self.assertNotRegex(text, r"<\s*380\b")
            self.assertNotRegex(text, r">\s*880\b")
            self.assertNotRegex(text, r">\s*640\b")

    def test_ring3_default_at_1920_ge_third(self):
        rows = run_ring3()[(1920, 1080)]
        default = [r for r in rows if r["kind"] == 0 and r["slot"] == 0][0]
        self.assertGreaterEqual(default["w"], 1920 // 3)

    def test_ring3_explicit_320x210_preserved(self):
        table = run_ring3()
        for resolution in RESOLUTIONS:
            explicit = [r for r in table[resolution] if r["kind"] == 1][0]
            self.assertEqual((explicit["w"], explicit["h"]), (320, 210))

    def test_ring3_640_within_workarea(self):
        rows = [r for r in run_ring3()[(640, 480)] if r["kind"] == 0]
        for row in rows:
            self.assertGreaterEqual(row["x"], 0)
            self.assertGreaterEqual(row["y"], 0)
            self.assertLessEqual(row["x"] + row["w"] + 20, 640)
            self.assertLessEqual(row["y"] + row["h"] + 24 + 16, 414)

    def test_ring3_cascade_scaled(self):
        small = {r["slot"]: r for r in run_ring3()[(640, 480)] if r["kind"] == 0}
        large = {r["slot"]: r for r in run_ring3()[(1920, 1080)] if r["kind"] == 0}
        self.assertEqual(small[0]["x"], 60)
        self.assertEqual(small[3]["x"], 162)
        self.assertGreater(large[3]["x"], small[3]["x"])


if __name__ == "__main__":
    import sys
    if "--freeze" in sys.argv:
        written = freeze()
        print(f"frozen {len(written['windows'])} windows -> {FROZEN_PATH}")
    else:
        unittest.main()