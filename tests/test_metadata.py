"""Validate the published coverage snapshot and the small CUDA reference file."""
from collections import Counter
import csv
import json
import math
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[1]


def rows(name):
    with (ROOT / "docs" / name).open(encoding="utf-8", newline="") as source:
        return list(csv.DictReader(source))


class SnapshotTests(unittest.TestCase):
    def test_scenarios(self):
        scenarios = rows("coverage.csv")
        self.assertEqual([int(r["序号"]) for r in scenarios], list(range(1, 65)))
        self.assertTrue(all(r["下一轮通过条件"] and r["截至12月21日的证据与缺口"] for r in scenarios))
        self.assertEqual(Counter(r["归类"] for r in scenarios),
                         {"待测": 29, "部分验证": 21, "组件验证": 7,
                          "旧版记录": 4, "未通过": 2, "未执行": 1})
        high = [r for r in scenarios if r["优先级"] == "高"]
        self.assertEqual(len(high), 24)
        self.assertEqual(sum(r["归类"] == "待测" for r in high), 11)
        self.assertEqual([int(r["序号"]) for r in scenarios if r["归类"] == "未通过"], [35, 44])

    def test_kernel_results(self):
        kernels = rows("kernels.csv")
        self.assertEqual([int(r["编号"]) for r in kernels], list(range(411)))
        self.assertEqual(Counter(r["对照"] for r in kernels),
                         {"完全一致": 380, "容差内": 5, "仅返回": 26})
        self.assertEqual(sum(r["依据"] == "hash-cold" for r in kernels), 57)
        self.assertEqual([int(r["编号"]) for r in kernels if r["对照"] == "容差内"],
                         [11, 180, 181, 202, 392])
        for row in kernels:
            self.assertEqual(row["依据"] == "return-only", row["对照"] == "仅返回")
            self.assertEqual(float(row["最大绝对误差"]) > 0, row["对照"] == "容差内")

    def test_native_references(self):
        symbols = re.findall(r'\{"([^"]+)"', (ROOT / "src/native-table.inc").read_text())
        self.assertEqual(len(set(symbols)), 22)
        reference = json.loads((ROOT / "tests/reference.json").read_text())
        self.assertEqual(set(reference), {"default", "random"})
        for group in reference.values():
            self.assertEqual(len(group), 23)
            self.assertEqual({key.split(":")[0] for key in group}, set(symbols))
            self.assertEqual(sum(math.prod(shape) for _, shape, _ in group.values()), 622592)
            for dtype, shape, digest in group.values():
                self.assertTrue(dtype and shape)
                self.assertRegex(digest, "^[a-f0-9]{64}$")

    def test_mgx_manifest(self):
        cache = json.loads((ROOT / "src/mgx/cache.json").read_text())
        self.assertEqual(set(cache), {f"G{g}-{s}" for g in (1, 2) for s in (32, 128, 512)})
        for digest in cache.values():
            self.assertRegex(digest, "^[A-F0-9]{64}$")
