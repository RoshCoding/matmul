"""Tests for bench/compare.py, using made-up numbers. This file is locked: see docs/testing.md."""
import os
import subprocess
import sys
import tempfile
import unittest

SCRIPT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "bench", "compare.py")
COLUMNS = ("version,stage,m,n,k,threads,samples,calls_per_sample,best_s,median_s,worst_s,"
           "gflops_median,gflops_best,spread_pct,reportable")


class CompareTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)

    def csv(self, name, rows, **header):
        """rows: (version, n, median GFLOP/s, spread %)"""
        values = {"cpu": "Example CPU", "core": "1", "governor": "g", "power_preference": "p",
                  "on_ac": "yes", "huge_pages": "always", "compiler": "gcc 1", "flags": "-O3",
                  "commit": "abc1234", "dirty": "no", "reportable": "yes"}
        values.update(header)
        path = os.path.join(self.dir.name, name)
        with open(path, "w") as f:
            f.writelines(f"# {key}: {value}\n" for key, value in values.items())
            f.write(COLUMNS + "\n")
            for version, n, speed, spread in rows:
                f.write(f"{version},0,{n},{n},{n},1,11,1,1,1,1,{speed},{speed},{spread},yes\n")
        return path

    def run_script(self, *args):
        return subprocess.run([sys.executable, SCRIPT, *args], capture_output=True, text=True)

    def line(self, output, version, n):
        for line in output.splitlines():
            fields = line.split()
            if len(fields) > 2 and fields[0] == version and fields[2] == str(n):
                return line
        self.fail(f"no line for {version} at n={n} in:\n{output}")

    def test_speedup_uses_the_median_of_the_runs(self):
        files = [self.csv(f"{i}.csv", [("naive", 64, a, 1), ("fast", 64, b, 1)])
                 for i, (a, b) in enumerate([(2, 9), (2, 10), (2, 40)])]
        result = self.run_script(*files)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("5.00x", self.line(result.stdout, "fast", 64))

    def test_small_difference_is_marked_unclear(self):
        path = self.csv("a.csv", [("naive", 64, 10, 1), ("fast", 64, 10.5, 8)])
        self.assertIn("unclear", self.line(self.run_script(path).stdout, "fast", 64))

    def test_clear_difference_is_not_marked(self):
        path = self.csv("a.csv", [("naive", 64, 10, 1), ("fast", 64, 12, 8)])
        self.assertNotIn("unclear", self.line(self.run_script(path).stdout, "fast", 64))

    def test_slowdown_is_shown(self):
        path = self.csv("a.csv", [("naive", 64, 10, 1), ("slow", 64, 5, 1)])
        self.assertIn("0.50x", self.line(self.run_script(path).stdout, "slow", 64))

    def test_no_speedup_where_the_base_was_not_run(self):
        path = self.csv("a.csv", [("naive", 64, 10, 1), ("fast", 2048, 50, 1)])
        line = self.line(self.run_script(path).stdout, "fast", 2048)
        self.assertIn("not run", line)
        self.assertNotRegex(line, r"\dx")

    def test_run_that_is_not_reportable_is_refused(self):
        path = self.csv("a.csv", [("naive", 64, 10, 1)], reportable="no")
        self.assertNotEqual(self.run_script(path).returncode, 0)

    def test_different_conditions_are_refused(self):
        rows = [("naive", 64, 10, 1)]
        first = self.csv("a.csv", rows)
        for key in ("cpu", "core", "governor", "power_preference", "compiler", "flags", "commit"):
            second = self.csv("b.csv", rows, **{key: "different"})
            result = self.run_script(first, second)
            self.assertNotEqual(result.returncode, 0, key)
            self.assertIn(key, result.stderr)


if __name__ == "__main__":
    unittest.main()
